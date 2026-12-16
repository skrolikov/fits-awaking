#define NOMINMAX
#include "render/VulkanRenderer.h"
#include "render/ShaderTypes.h"
#include "render/VulkanSupport.h"
#include <objbase.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <SDL3/SDL.h>
#include <spdlog/spdlog.h>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/ext/matrix_clip_space.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <vector>
#include <cstddef>
#include <cstdint>

namespace fits {

using render_detail::PropPush;
using render_detail::PropVertex;
using render_detail::FlameVertex;
using render_detail::kLocalShadowSize;
using render_detail::kLocalFaces;
using render_detail::kLocalLayers;
using render_detail::check;
using render_detail::ShaderModule;
using render_detail::imageBarrier;

namespace {

using Microsoft::WRL::ComPtr;

void comInit() {
    const HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(hr) && hr != RPC_E_CHANGED_MODE) throw std::runtime_error("COM init failed");
}

std::vector<std::uint8_t> loadJpegScaled(const std::filesystem::path& path, std::uint32_t size) {
    comInit();
    ComPtr<IWICImagingFactory> factory;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(factory.GetAddressOf()))))
        throw std::runtime_error("WIC factory failed");
    ComPtr<IWICBitmapDecoder> decoder;
    if (FAILED(factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnLoad, decoder.GetAddressOf())))
        throw std::runtime_error("Campfire texture missing: " + path.string());
    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(0, frame.GetAddressOf()))) throw std::runtime_error("Campfire texture frame failed");
    ComPtr<IWICFormatConverter> converter;
    if (FAILED(factory->CreateFormatConverter(converter.GetAddressOf()))) throw std::runtime_error("WIC converter failed");
    if (FAILED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)))
        throw std::runtime_error("WIC convert failed");
    ComPtr<IWICBitmapScaler> scaler;
    if (FAILED(factory->CreateBitmapScaler(scaler.GetAddressOf()))) throw std::runtime_error("WIC scaler failed");
    if (FAILED(scaler->Initialize(converter.Get(), size, size, WICBitmapInterpolationModeHighQualityCubic)))
        throw std::runtime_error("WIC scale failed");
    std::vector<std::uint8_t> pixels(std::size_t(size) * size * 4);
    if (FAILED(scaler->CopyPixels(nullptr, size * 4, UINT(pixels.size()), pixels.data())))
        throw std::runtime_error("WIC copy failed");
    return pixels;
}

}

void VulkanRenderer::loadCampfire() {
    const glm::vec3 faceDir[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    const glm::vec3 faceUp[6] = {{0, 1, 0}, {0, 1, 0}, {0, 0, -1}, {0, 0, 1}, {0, 1, 0}, {0, 1, 0}};
    for (int face = 0; face < kLocalFaces; ++face) {
        glm::mat4 proj = glm::perspectiveRH_ZO(glm::radians(90.0f), 1.0f, 0.08f, 16.0f);
        proj[1][1] *= -1.0f;
        localFaceVP_[face] = proj * glm::lookAtRH(glm::vec3(0.0f), faceDir[face], faceUp[face]);
    }

    auto makeDepth = [&](Image& image, std::array<VkImageView, 12>& faces, VkImageUsageFlags usage) {
        VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        info.imageType = VK_IMAGE_TYPE_2D;
        info.format = VK_FORMAT_D32_SFLOAT;
        info.extent = {kLocalShadowSize, kLocalShadowSize, 1};
        info.mipLevels = 1;
        info.arrayLayers = kLocalLayers;
        info.samples = VK_SAMPLE_COUNT_1_BIT;
        info.tiling = VK_IMAGE_TILING_OPTIMAL;
        info.usage = usage;
        VmaAllocationCreateInfo allocation{};
        allocation.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
        check(vmaCreateImage(allocator_, &info, &allocation, &image.handle, &image.allocation, nullptr), "Create local shadow image");
        VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        view.image = image.handle;
        view.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
        view.format = info.format;
        view.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, kLocalLayers};
        check(vkCreateImageView(device_, &view, nullptr, &image.view), "Create local shadow array view");
        for (std::uint32_t layer = 0; layer < kLocalLayers; ++layer) {
            VkImageViewCreateInfo faceView = view;
            faceView.viewType = VK_IMAGE_VIEW_TYPE_2D;
            faceView.subresourceRange.baseArrayLayer = layer;
            faceView.subresourceRange.layerCount = 1;
            check(vkCreateImageView(device_, &faceView, nullptr, &faces[layer]), "Create local shadow face");
        }
    };
    makeDepth(localShadow_, localFaces_, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
    makeDepth(localShadowBake_, localBakeFaces_, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);

    auto clearFar = [&](VkImage image) {
        VkCommandBufferAllocateInfo commandAlloc{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        commandAlloc.commandPool = commandPool_;
        commandAlloc.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        commandAlloc.commandBufferCount = 1;
        VkCommandBuffer command = VK_NULL_HANDLE;
        check(vkAllocateCommandBuffers(device_, &commandAlloc, &command), "Allocate local shadow clear");
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        check(vkBeginCommandBuffer(command, &begin), "Begin local shadow clear");
        imageBarrier(command, image, VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_PIPELINE_STAGE_2_NONE, 0, VK_PIPELINE_STAGE_2_CLEAR_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, kLocalLayers);
        VkClearDepthStencilValue value{1.0f, 0};
        VkImageSubresourceRange range{VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, kLocalLayers};
        vkCmdClearDepthStencilImage(command, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &value, 1, &range);
        imageBarrier(command, image, VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_PIPELINE_STAGE_2_CLEAR_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, kLocalLayers);
        check(vkEndCommandBuffer(command), "End local shadow clear");
        VkCommandBufferSubmitInfo submitCommand{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO};
        submitCommand.commandBuffer = command;
        VkSubmitInfo2 submit{VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
        submit.commandBufferInfoCount = 1;
        submit.pCommandBufferInfos = &submitCommand;
        check(vkQueueSubmit2(queue_, 1, &submit, VK_NULL_HANDLE), "Submit local shadow clear");
        check(vkQueueWaitIdle(queue_), "Wait local shadow clear");
        vkFreeCommandBuffers(device_, commandPool_, 1, &command);
    };
    clearFar(localShadow_.handle);
    clearFar(localShadowBake_.handle);
    localLiveLayout_ = localBakeLayout_ = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

    VkSamplerCreateInfo shadowSampler{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    shadowSampler.magFilter = VK_FILTER_NEAREST;
    shadowSampler.minFilter = VK_FILTER_NEAREST;
    shadowSampler.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    shadowSampler.addressModeU = shadowSampler.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    shadowSampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    shadowSampler.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
    check(vkCreateSampler(device_, &shadowSampler, nullptr, &localShadowSampler_), "Create local shadow sampler");

    const char* base = SDL_GetBasePath();
    if (!base) throw std::runtime_error(SDL_GetError());
    const auto root = std::filesystem::path(base) / "assets/models/beach_campfire_gltf";
    constexpr std::uint32_t albedoSize = 1024;
    auto albedo0 = loadJpegScaled(root / "textures/beach-fire_u1_v1_baseColor.jpeg", albedoSize);
    auto albedo1 = loadJpegScaled(root / "textures/beach-fire_u2_v1_baseColor.jpeg", albedoSize);
    std::vector<std::uint8_t> payload(albedo0.size() * 2);
    std::memcpy(payload.data(), albedo0.data(), albedo0.size());
    std::memcpy(payload.data() + albedo0.size(), albedo1.data(), albedo1.size());
    campAlbedo_ = createMipTextureArray(payload, albedoSize, 1, 2, albedoSize * albedoSize * 4, true);
    VkSamplerCreateInfo campSampler{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    campSampler.magFilter = VK_FILTER_LINEAR;
    campSampler.minFilter = VK_FILTER_LINEAR;
    campSampler.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    campSampler.addressModeU = campSampler.addressModeV = campSampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    campSampler.maxLod = 1.0f;
    check(vkCreateSampler(device_, &campSampler, nullptr, &campSampler_), "Create campfire sampler");

    VkDescriptorImageInfo localInfo{localShadowSampler_, localShadow_.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo campInfo{campSampler_, campAlbedo_.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet writes[3]{};
    for (auto& write : writes) {
        write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        write.descriptorCount = 1;
        write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    }
    writes[0].dstSet = cloudSet_;
    writes[0].dstBinding = 6;
    writes[0].pImageInfo = &localInfo;
    writes[1].dstSet = cloudSet_;
    writes[1].dstBinding = 7;
    writes[1].pImageInfo = &campInfo;
    writes[2].dstSet = foliageSet_;
    writes[2].dstBinding = 5;
    writes[2].pImageInfo = &localInfo;
    vkUpdateDescriptorSets(device_, 3, writes, 0, nullptr);

    VkImageCreateInfo waterInfo{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    waterInfo.imageType = VK_IMAGE_TYPE_2D;
    waterInfo.format = VK_FORMAT_R32_SFLOAT;
    waterInfo.extent = {std::uint32_t(hydrology_.size()), std::uint32_t(hydrology_.size()), 1};
    waterInfo.mipLevels = 1;
    waterInfo.arrayLayers = 1;
    waterInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    waterInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    waterInfo.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    VmaAllocationCreateInfo waterAlloc{};
    waterAlloc.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    check(vmaCreateImage(allocator_, &waterInfo, &waterAlloc, &waterMap_.handle, &waterMap_.allocation, nullptr), "Create water map");
    VkImageViewCreateInfo waterView{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    waterView.image = waterMap_.handle;
    waterView.viewType = VK_IMAGE_VIEW_TYPE_2D;
    waterView.format = VK_FORMAT_R32_SFLOAT;
    waterView.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    check(vkCreateImageView(device_, &waterView, nullptr, &waterMap_.view), "Create water map view");
    waterStaging_ = createBuffer(VkDeviceSize(hydrology_.depths().size() * sizeof(float)), VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
    std::memset(waterStaging_.mapped, 0, hydrology_.depths().size() * sizeof(float));
    VkSamplerCreateInfo waterSampler{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    waterSampler.magFilter = VK_FILTER_LINEAR;
    waterSampler.minFilter = VK_FILTER_LINEAR;
    waterSampler.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    waterSampler.addressModeU = waterSampler.addressModeV = waterSampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    check(vkCreateSampler(device_, &waterSampler, nullptr, &waterSampler_), "Create water sampler");
    VkDescriptorImageInfo waterDesc{waterSampler_, waterMap_.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet waterWrite{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    waterWrite.dstSet = cloudSet_;
    waterWrite.dstBinding = 8;
    waterWrite.descriptorCount = 1;
    waterWrite.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    waterWrite.pImageInfo = &waterDesc;
    vkUpdateDescriptorSets(device_, 1, &waterWrite, 0, nullptr);

    if (!character_) return;
    std::ifstream bin(root / "scene.bin", std::ios::binary);
    if (!bin) throw std::runtime_error("Campfire mesh missing");
    bin.seekg(0, std::ios::end);
    const auto fileSize = bin.tellg();
    bin.seekg(0);
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(fileSize));
    if (!bin.read(reinterpret_cast<char*>(bytes.data()), fileSize)) throw std::runtime_error("Campfire mesh read failed");
    const std::uint32_t viewBase[3] = {0u, 3847428u, 7682404u};
    const std::uint32_t viewStride[3] = {4u, 8u, 12u};
    struct Acc { int view; std::uint32_t offset; std::uint32_t count; };
    const Acc acc[] = {
        {2, 0, 65533}, {2, 786396, 65533}, {1, 0, 65533}, {1, 524264, 65533}, {0, 0, 296481},
        {2, 1572792, 65532}, {2, 2359176, 65532}, {1, 1048528, 65532}, {1, 1572784, 65532}, {0, 1185924, 271635},
        {2, 3145560, 11344}, {2, 3281688, 11344}, {1, 2097040, 11344}, {1, 2187792, 11344}, {0, 2272464, 36249},
        {2, 3417816, 65532}, {2, 4204200, 65532}, {1, 2278544, 65532}, {1, 2802800, 65532}, {0, 2417460, 257226},
        {2, 4990584, 31745}, {2, 5371524, 31745}, {1, 3327056, 31745}, {1, 3581016, 31745}, {0, 3446364, 100266},
    };
    auto pointer = [&](const Acc& a, std::uint32_t index, std::uint32_t bytesNeeded) {
        const std::size_t at = std::size_t(viewBase[a.view]) + a.offset + std::size_t(index) * viewStride[a.view];
        if (index >= a.count || at + bytesNeeded > bytes.size()) throw std::runtime_error("Campfire accessor is out of range");
        return bytes.data() + at;
    };
    auto gltfMatrix = [](const float m[16]) {
        return glm::mat4(glm::vec4(m[0], m[1], m[2], m[3]), glm::vec4(m[4], m[5], m[6], m[7]), glm::vec4(m[8], m[9], m[10], m[11]), glm::vec4(m[12], m[13], m[14], m[15]));
    };
    const float m0[] = {1, 0, 0, 0, 0, 2.22044605e-16f, -1, 0, 0, 1, 2.22044605e-16f, 0, 0, 0, 0, 1};
    const float m1[] = {0.01f, 0, 0, 0, 0, 0, 0.01f, 0, 0, -0.01f, 0, 0, 0, 0, 0, 1};
    const float m3[] = {7.54979e-6f, 1.110223e-14f, 100.0f, 0, 100.0f, -4.371139e-6f, -7.54979e-6f, 0, 4.371139e-6f, 100.0f, -3.5527137e-13f, 0, 0, 0, 0, 1};
    const glm::mat4 world = gltfMatrix(m0) * gltfMatrix(m1) * gltfMatrix(m3);
    const glm::mat3 normalMatrix = glm::transpose(glm::inverse(glm::mat3(world)));
    struct Raw { glm::vec3 position; glm::vec3 normal; glm::vec2 uv; float material; };
    std::vector<Raw> raw;
    std::vector<std::uint32_t> indices;
    const int prims[][5] = {{0, 1, 2, 4, 0}, {5, 6, 7, 9, 0}, {10, 11, 12, 14, 0}, {15, 16, 17, 19, 1}, {20, 21, 22, 24, 1}};
    for (const auto& prim : prims) {
        const auto& pos = acc[prim[0]];
        const auto& nrm = acc[prim[1]];
        const auto& uv = acc[prim[2]];
        const auto& idx = acc[prim[3]];
        const auto baseVertex = std::uint32_t(raw.size());
        raw.reserve(raw.size() + pos.count);
        for (std::uint32_t i = 0; i < pos.count; ++i) {
            glm::vec3 p, n;
            glm::vec2 t;
            std::memcpy(&p, pointer(pos, i, 12), 12);
            std::memcpy(&n, pointer(nrm, i, 12), 12);
            std::memcpy(&t, pointer(uv, i, 8), 8);
            raw.push_back({glm::vec3(world * glm::vec4(p, 1.0f)), glm::normalize(normalMatrix * n), t, float(prim[4])});
        }
        for (std::uint32_t i = 0; i < idx.count; ++i) {
            std::uint32_t index = 0;
            std::memcpy(&index, pointer(idx, i, 4), 4);
            indices.push_back(baseVertex + index);
        }
    }
    glm::vec3 bmin(1.0e9f), bmax(-1.0e9f);
    for (const auto& v : raw) {
        bmin = glm::min(bmin, v.position);
        bmax = glm::max(bmax, v.position);
    }
    int up = 0;
    for (int axis = 1; axis < 3; ++axis)
        if (bmax[axis] - bmin[axis] < bmax[up] - bmin[up]) up = axis;
    const int ax = (up + 1) % 3;
    const int az = (up + 2) % 3;
    double sum = 0.0;
    for (const auto& v : raw) sum += v.position[up];
    const float centroid = float(sum / double(raw.size()));
    const bool groundAtMin = centroid <= (bmin[up] + bmax[up]) * 0.5f;
    const float ground = groundAtMin ? bmin[up] : bmax[up];
    const float sign = groundAtMin ? 1.0f : -1.0f;
    float hx0 = 1.0e9f, hx1 = -1.0e9f, hz0 = 1.0e9f, hz1 = -1.0e9f, hy = 0.0f;
    for (const auto& v : raw) {
        hx0 = std::min(hx0, v.position[ax]);
        hx1 = std::max(hx1, v.position[ax]);
        hz0 = std::min(hz0, v.position[az]);
        hz1 = std::max(hz1, v.position[az]);
        hy = std::max(hy, (v.position[up] - ground) * sign);
    }
    const float scale = 3.8f / std::max(hx1 - hx0, hz1 - hz0);
    const float cx = (hx0 + hx1) * 0.5f;
    const float cz = (hz0 + hz1) * 0.5f;
    const float meshHeight = hy * scale;
    const glm::dvec3 spawnUp = glm::normalize(character_->worldOrigin());
    const glm::dvec3 reference = std::abs(spawnUp.y) > 0.95 ? glm::dvec3(1, 0, 0) : glm::dvec3(0, 1, 0);
    const glm::dvec3 east = glm::normalize(glm::cross(reference, spawnUp));
    const glm::dvec3 north = glm::normalize(glm::cross(east, spawnUp));
    const glm::mat3 basis{glm::vec3(east), glm::vec3(spawnUp), glm::vec3(north)};
    std::vector<PropVertex> vertices(raw.size());
    for (std::size_t i = 0; i < raw.size(); ++i) {
        const glm::vec3 local((raw[i].position[ax] - cx) * scale, (raw[i].position[up] - ground) * sign * scale, (raw[i].position[az] - cz) * scale);
        glm::vec3 n(raw[i].normal[ax], raw[i].normal[up] * sign, raw[i].normal[az]);
        if (glm::dot(n, n) > 1.0e-8f) n = glm::normalize(n);
        vertices[i] = {basis * local, glm::normalize(basis * n), raw[i].uv, raw[i].material};
    }
    campVertices_ = createBuffer(vertices.size() * sizeof(PropVertex), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
    campIndices_ = createBuffer(indices.size() * sizeof(std::uint32_t), VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
    std::memcpy(campVertices_.mapped, vertices.data(), vertices.size() * sizeof(PropVertex));
    std::memcpy(campIndices_.mapped, indices.data(), indices.size() * sizeof(std::uint32_t));
    check(vmaFlushAllocation(allocator_, campVertices_.allocation, 0, VK_WHOLE_SIZE), "Flush campfire vertices");
    check(vmaFlushAllocation(allocator_, campIndices_.allocation, 0, VK_WHOLE_SIZE), "Flush campfire indices");
    campIndexCount_ = std::uint32_t(indices.size());

    std::vector<FlameVertex> flames;
    std::vector<std::uint32_t> flameIndices;
    constexpr int cards = 7;
    for (int card = 0; card < cards; ++card) {
        const float angle = card * 3.14159265f / float(cards);
        const glm::vec3 right = basis * glm::vec3(std::cos(angle), 0.0f, std::sin(angle));
        const std::uint32_t first = std::uint32_t(flames.size());
        const glm::vec3 flameBase = basis * glm::vec3(0.0f, 0.28f, 0.0f);
        const glm::vec3 tip = basis * glm::vec3(0.0f, 1.45f, 0.0f);
        const float half = 0.24f;
        flames.push_back({flameBase - right * half, {0, 0}, right});
        flames.push_back({flameBase + right * half, {1, 0}, right});
        flames.push_back({tip + right * half * 0.42f, {1, 1}, right});
        flames.push_back({tip - right * half * 0.42f, {0, 1}, right});
        const std::uint32_t quad[] = {0, 1, 2, 0, 2, 3};
        for (const auto corner : quad) flameIndices.push_back(first + corner);
    }
    flameVertices_ = createBuffer(flames.size() * sizeof(FlameVertex), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
    flameIndices_ = createBuffer(flameIndices.size() * sizeof(std::uint32_t), VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
    std::memcpy(flameVertices_.mapped, flames.data(), flames.size() * sizeof(FlameVertex));
    std::memcpy(flameIndices_.mapped, flameIndices.data(), flameIndices.size() * sizeof(std::uint32_t));
    check(vmaFlushAllocation(allocator_, flameVertices_.allocation, 0, VK_WHOLE_SIZE), "Flush flame vertices");
    check(vmaFlushAllocation(allocator_, flameIndices_.allocation, 0, VK_WHOLE_SIZE), "Flush flame indices");
    flameIndexCount_ = std::uint32_t(flameIndices.size());

    const float lightHeight = std::clamp(meshHeight * 0.82f, 0.62f, 1.15f);
    const glm::dvec2 spots[2] = {{-2.2, -1.4}, {-0.4, -3.6}};
    PlanetConfig planet{};
    for (int i = 0; i < 2; ++i) {
        const glm::dvec3 dir = glm::normalize(character_->worldOrigin() + east * double(spots[i].x) + north * double(spots[i].y));
        camps_[i].base = surfacePosition(dir, planet);
        camps_[i].light = camps_[i].base + glm::normalize(camps_[i].base) * double(lightHeight);
    }
    spdlog::info("Campfires {:.2f} m across, {:.2f} m tall, {} triangles", scale * std::max(hx1 - hx0, hz1 - hz0), meshHeight, campIndexCount_ / 3);

    const auto shaderPath = std::filesystem::path(base) / "shaders";
    const ShaderModule campVert(device_, shaderPath / "campfire.vert.spv");
    const ShaderModule campFrag(device_, shaderPath / "campfire.frag.spv");
    const ShaderModule flameVert(device_, shaderPath / "flame.vert.spv");
    const ShaderModule flameFrag(device_, shaderPath / "flame.frag.spv");
    VkPushConstantRange range{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(PropPush)};
    VkPipelineLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    layoutInfo.setLayoutCount = 1;
    layoutInfo.pSetLayouts = &cloudSetLayout_;
    layoutInfo.pushConstantRangeCount = 1;
    layoutInfo.pPushConstantRanges = &range;
    check(vkCreatePipelineLayout(device_, &layoutInfo, nullptr, &campLayout_), "Create campfire layout");
    layoutInfo.setLayoutCount = 0;
    layoutInfo.pSetLayouts = nullptr;
    check(vkCreatePipelineLayout(device_, &layoutInfo, nullptr, &flameLayout_), "Create flame layout");

    const VkVertexInputBindingDescription binding{0, sizeof(PropVertex), VK_VERTEX_INPUT_RATE_VERTEX};
    const std::array<VkVertexInputAttributeDescription, 4> attributes{{
        {0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(PropVertex, position)},
        {1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(PropVertex, normal)},
        {2, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(PropVertex, uv)},
        {3, 0, VK_FORMAT_R32_SFLOAT, offsetof(PropVertex, material)}}};
    VkPipelineVertexInputStateCreateInfo input{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    input.vertexBindingDescriptionCount = 1;
    input.pVertexBindingDescriptions = &binding;
    input.vertexAttributeDescriptionCount = std::uint32_t(attributes.size());
    input.pVertexAttributeDescriptions = attributes.data();
    VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    viewport.viewportCount = 1;
    viewport.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    raster.polygonMode = VK_POLYGON_MODE_FILL;
    raster.cullMode = VK_CULL_MODE_NONE;
    raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    raster.lineWidth = 1;
    VkPipelineMultisampleStateCreateInfo samples{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    samples.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineDepthStencilStateCreateInfo depth{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    depth.depthTestEnable = VK_TRUE;
    depth.depthWriteEnable = VK_TRUE;
    depth.depthCompareOp = VK_COMPARE_OP_GREATER_OR_EQUAL;
    VkPipelineColorBlendAttachmentState blendAttachment{};
    blendAttachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    blend.attachmentCount = 1;
    blend.pAttachments = &blendAttachment;
    const VkDynamicState dynamicStates[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dynamic.dynamicStateCount = 2;
    dynamic.pDynamicStates = dynamicStates;
    std::array<VkPipelineShaderStageCreateInfo, 2> stages{};
    for (auto& stage : stages) { stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO; stage.pName = "main"; }
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = campVert.handle;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = campFrag.handle;
    VkPipelineRenderingCreateInfo rendering{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    rendering.colorAttachmentCount = 1;
    rendering.pColorAttachmentFormats = &sceneFormat_;
    rendering.depthAttachmentFormat = VK_FORMAT_D32_SFLOAT;
    VkGraphicsPipelineCreateInfo pipeline{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    pipeline.pNext = &rendering;
    pipeline.stageCount = 2;
    pipeline.pStages = stages.data();
    pipeline.pVertexInputState = &input;
    pipeline.pInputAssemblyState = &assembly;
    pipeline.pViewportState = &viewport;
    pipeline.pRasterizationState = &raster;
    pipeline.pMultisampleState = &samples;
    pipeline.pDepthStencilState = &depth;
    pipeline.pColorBlendState = &blend;
    pipeline.pDynamicState = &dynamic;
    pipeline.layout = campLayout_;
    check(vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &pipeline, nullptr, &campPipeline_), "Create campfire pipeline");

    raster.depthBiasEnable = VK_TRUE;
    raster.depthBiasConstantFactor = 1.25f;
    raster.depthBiasSlopeFactor = 1.6f;
    depth.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
    rendering.colorAttachmentCount = 0;
    rendering.pColorAttachmentFormats = nullptr;
    pipeline.stageCount = 1;
    check(vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &pipeline, nullptr, &shadowCampPipeline_), "Create campfire shadow pipeline");

    const VkVertexInputBindingDescription flameBinding{0, sizeof(FlameVertex), VK_VERTEX_INPUT_RATE_VERTEX};
    const std::array<VkVertexInputAttributeDescription, 3> flameAttributes{{
        {0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(FlameVertex, position)},
        {1, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(FlameVertex, uv)},
        {2, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(FlameVertex, right)}}};
    input.pVertexBindingDescriptions = &flameBinding;
    input.vertexAttributeDescriptionCount = std::uint32_t(flameAttributes.size());
    input.pVertexAttributeDescriptions = flameAttributes.data();
    stages[0].module = flameVert.handle;
    stages[1].module = flameFrag.handle;
    raster.depthBiasEnable = VK_FALSE;
    depth.depthWriteEnable = VK_FALSE;
    depth.depthCompareOp = VK_COMPARE_OP_GREATER_OR_EQUAL;
    blendAttachment.blendEnable = VK_TRUE;
    blendAttachment.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
    blendAttachment.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
    blendAttachment.colorBlendOp = VK_BLEND_OP_ADD;
    blendAttachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    blendAttachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    rendering.colorAttachmentCount = 1;
    rendering.pColorAttachmentFormats = &sceneFormat_;
    pipeline.stageCount = 2;
    pipeline.layout = flameLayout_;
    check(vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &pipeline, nullptr, &flamePipeline_), "Create flame pipeline");
}

void VulkanRenderer::drawCampMeshes(const glm::mat4& viewProjection, const glm::dvec3& spaceOrigin, bool flames) {
    if (!campIndexCount_ || !campVertices_.handle) return;
    const float limit = flames ? 380.0f : 90.0f;
    const ViewFrustum frustum(viewProjection);
    bool visible = false;
    for (const auto& camp : camps_) {
        if (glm::length(camp.base) < 1.0) continue;
        if (glm::length(cameraRelative(camp.base, spaceOrigin)) < limit) visible = true;
    }
    if (!visible) return;
    const VkPipeline meshPipe = flames ? campPipeline_ : shadowCampPipeline_;
    if (!meshPipe) return;
    const float time = float(double(SDL_GetTicks()) / 1000.0);
    vkCmdBindPipeline(commandBuffer_, VK_PIPELINE_BIND_POINT_GRAPHICS, meshPipe);
    vkCmdBindDescriptorSets(commandBuffer_, VK_PIPELINE_BIND_POINT_GRAPHICS, campLayout_, 0, 1, &cloudSet_, 0, nullptr);
    const VkDeviceSize offset = 0;
    vkCmdBindVertexBuffers(commandBuffer_, 0, 1, &campVertices_.handle, &offset);
    vkCmdBindIndexBuffer(commandBuffer_, campIndices_.handle, 0, VK_INDEX_TYPE_UINT32);
    for (const auto& camp : camps_) {
        if (glm::length(camp.base) < 1.0) continue;
        const glm::vec3 origin = cameraRelative(camp.base, spaceOrigin);
        if (glm::length(origin) >= limit || !frustum.containsSphere(origin, 4.0f)) continue;
        PropPush push{viewProjection, glm::vec4(origin, time)};
        vkCmdPushConstants(commandBuffer_, campLayout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(push), &push);
        vkCmdDrawIndexed(commandBuffer_, campIndexCount_, 1, 0, 0, 0);
    }
    if (!flames || !flamePipeline_ || !flameIndexCount_) return;
    vkCmdBindPipeline(commandBuffer_, VK_PIPELINE_BIND_POINT_GRAPHICS, flamePipeline_);
    vkCmdBindVertexBuffers(commandBuffer_, 0, 1, &flameVertices_.handle, &offset);
    vkCmdBindIndexBuffer(commandBuffer_, flameIndices_.handle, 0, VK_INDEX_TYPE_UINT32);
    for (const auto& camp : camps_) {
        if (glm::length(camp.base) < 1.0) continue;
        const glm::vec3 origin = cameraRelative(camp.base, spaceOrigin);
        if (glm::length(origin) >= limit || !frustum.containsSphere(origin, 4.0f)) continue;
        PropPush push{viewProjection, glm::vec4(origin, time + (camp.base.x > camps_[0].base.x ? 1.7f : 0.0f))};
        vkCmdPushConstants(commandBuffer_, flameLayout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(push), &push);
        vkCmdDrawIndexed(commandBuffer_, flameIndexCount_, 1, 0, 0, 0);
    }
}

}
