#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include "render/VisorOverlay.h"
#include <spdlog/spdlog.h>
#include <windows.h>
#include <algorithm>
#include <cstddef>
#include <cstring>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <utility>
#include <vector>

namespace fits {
namespace {

void check(VkResult result, const char* operation) {
    if (result != VK_SUCCESS) throw std::runtime_error(std::string(operation) + " failed: VkResult " + std::to_string(result));
}

VkShaderModule loadShader(VkDevice device, const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) throw std::runtime_error("Shader not found: " + path.string());
    const auto size = file.tellg();
    if (size <= 0 || size % 4 != 0) throw std::runtime_error("Invalid SPIR-V: " + path.string());
    std::vector<std::uint32_t> code(std::size_t(size) / 4);
    file.seekg(0);
    if (!file.read(reinterpret_cast<char*>(code.data()), size)) throw std::runtime_error("Could not read shader");
    VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    info.codeSize = std::size_t(size);
    info.pCode = code.data();
    VkShaderModule module = VK_NULL_HANDLE;
    check(vkCreateShaderModule(device, &info, nullptr, &module), "Create visor shader");
    return module;
}

void decodeUtf8(std::string_view text, const auto& visit) {
    for (std::size_t i = 0; i < text.size();) {
        const auto lead = static_cast<unsigned char>(text[i]);
        char32_t codepoint = 0;
        std::size_t length = 1;
        if (lead < 0x80) codepoint = lead;
        else if ((lead & 0xE0) == 0xC0 && i + 1 < text.size()) {
            codepoint = (lead & 0x1F) << 6 | (static_cast<unsigned char>(text[i + 1]) & 0x3F);
            length = 2;
        } else if ((lead & 0xF0) == 0xE0 && i + 2 < text.size()) {
            codepoint = (lead & 0x0F) << 12 | (static_cast<unsigned char>(text[i + 1]) & 0x3F) << 6 | (static_cast<unsigned char>(text[i + 2]) & 0x3F);
            length = 3;
        } else if ((lead & 0xF8) == 0xF0 && i + 3 < text.size()) {
            codepoint = (lead & 0x07) << 18 | (static_cast<unsigned char>(text[i + 1]) & 0x3F) << 12 |
                (static_cast<unsigned char>(text[i + 2]) & 0x3F) << 6 | (static_cast<unsigned char>(text[i + 3]) & 0x3F);
            length = 4;
        } else {
            ++i;
            continue;
        }
        visit(codepoint);
        i += length;
    }
}

}

VisorOverlay::VisorOverlay(VkDevice device, VmaAllocator allocator, VkQueue queue, VkCommandPool pool, const std::filesystem::path& shaders)
    : device_(device), allocator_(allocator) {
    bakeFont();
    uploadFont(queue, pool);
    vertexShader_ = loadShader(device_, shaders / "ui.vert.spv");
    fragmentShader_ = loadShader(device_, shaders / "ui.frag.spv");

    VkBufferCreateInfo buffer{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    buffer.size = VkDeviceSize(kMaxVertices) * sizeof(Vertex);
    buffer.usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
    VmaAllocationCreateInfo allocation{};
    allocation.usage = VMA_MEMORY_USAGE_AUTO;
    allocation.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
    VmaAllocationInfo mapped{};
    check(vmaCreateBuffer(allocator_, &buffer, &allocation, &vertices_, &vertexMemory_, &mapped), "Allocate visor vertices");
    vertexMapped_ = mapped.pMappedData;

    VkSamplerCreateInfo sampler{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sampler.magFilter = VK_FILTER_LINEAR;
    sampler.minFilter = VK_FILTER_LINEAR;
    sampler.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sampler.addressModeU = sampler.addressModeV = sampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    check(vkCreateSampler(device_, &sampler, nullptr, &sampler_), "Create visor sampler");

    const VkDescriptorSetLayoutBinding binding{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo setInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    setInfo.bindingCount = 1;
    setInfo.pBindings = &binding;
    check(vkCreateDescriptorSetLayout(device_, &setInfo, nullptr, &setLayout_), "Create visor set layout");
    const VkDescriptorPoolSize poolSize{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1};
    VkDescriptorPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    poolInfo.maxSets = 1;
    poolInfo.poolSizeCount = 1;
    poolInfo.pPoolSizes = &poolSize;
    check(vkCreateDescriptorPool(device_, &poolInfo, nullptr, &pool_), "Create visor descriptor pool");
    VkDescriptorSetAllocateInfo alloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    alloc.descriptorPool = pool_;
    alloc.descriptorSetCount = 1;
    alloc.pSetLayouts = &setLayout_;
    check(vkAllocateDescriptorSets(device_, &alloc, &set_), "Allocate visor descriptor set");
    const VkDescriptorImageInfo image{sampler_, fontView_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    write.dstSet = set_;
    write.dstBinding = 0;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write.pImageInfo = &image;
    vkUpdateDescriptorSets(device_, 1, &write, 0, nullptr);

    VkPushConstantRange range{VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(float) * 4};
    VkPipelineLayoutCreateInfo layout{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    layout.setLayoutCount = 1;
    layout.pSetLayouts = &setLayout_;
    layout.pushConstantRangeCount = 1;
    layout.pPushConstantRanges = &range;
    check(vkCreatePipelineLayout(device_, &layout, nullptr, &layout_), "Create visor pipeline layout");
}

VisorOverlay::~VisorOverlay() {
    if (!device_) return;
    unbind();
    if (vertexShader_) vkDestroyShaderModule(device_, vertexShader_, nullptr);
    if (fragmentShader_) vkDestroyShaderModule(device_, fragmentShader_, nullptr);
    if (layout_) vkDestroyPipelineLayout(device_, layout_, nullptr);
    if (pool_) vkDestroyDescriptorPool(device_, pool_, nullptr);
    if (setLayout_) vkDestroyDescriptorSetLayout(device_, setLayout_, nullptr);
    if (sampler_) vkDestroySampler(device_, sampler_, nullptr);
    if (vertices_) vmaDestroyBuffer(allocator_, vertices_, vertexMemory_);
    destroyFont();
}

void VisorOverlay::bind(VkFormat format) {
    if (pipeline_ && format_ == format) return;
    unbind();
    format_ = format;
    createPipeline();
}

void VisorOverlay::unbind() noexcept {
    if (pipeline_) vkDestroyPipeline(device_, pipeline_, nullptr);
    pipeline_ = VK_NULL_HANDLE;
}

void VisorOverlay::bakeFont() {
    HDC dc = CreateCompatibleDC(nullptr);
    if (!dc) throw std::runtime_error("Visor font device context failed");
    HFONT font = CreateFontW(-20, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
        OUT_TT_ONLY_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, FF_DONTCARE, L"Segoe UI");
    if (!font) font = CreateFontW(-20, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
        OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, FF_DONTCARE, L"Arial");
    if (!font) {
        DeleteDC(dc);
        throw std::runtime_error("Visor font was not found");
    }
    constexpr int cell = 128;
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = cell;
    info.bmiHeader.biHeight = -cell;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP dib = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!dib || !bits) {
        DeleteObject(font);
        DeleteDC(dc);
        throw std::runtime_error("Visor font bitmap failed");
    }
    const HGDIOBJ oldBitmap = SelectObject(dc, dib);
    const HGDIOBJ oldFont = SelectObject(dc, font);
    SetMapMode(dc, MM_TEXT);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(255, 255, 255));
    SetTextAlign(dc, TA_LEFT | TA_TOP);
    TEXTMETRICW metrics{};
    GetTextMetricsW(dc, &metrics);
    em_ = std::max(1.0f, float(metrics.tmHeight));

    std::vector<char32_t> points;
    points.reserve(256);
    for (char32_t code = 32; code < 127; ++code) points.push_back(code);
    for (char32_t code = 0x0400; code <= 0x045F; ++code) points.push_back(code);
    for (char32_t code : {U'\u00B0', U'\u00B7', U'\u2014', U'\u2190', U'\u2191', U'\u2192', U'\u2193'}) points.push_back(code);

    std::vector<std::uint8_t> atlas(std::size_t(kAtlas) * kAtlas, 0);
    for (int y = 0; y < 16; ++y) {
        for (int x = 0; x < 16; ++x) atlas[std::size_t(y) * kAtlas + std::size_t(x)] = 255;
    }
    whiteU_ = 8.0f / float(kAtlas);
    whiteV_ = 8.0f / float(kAtlas);
    int penX = 20;
    int penY = 20;
    int rowH = 0;
    const auto coverage = [&](int x, int y) {
        const auto* pixel = static_cast<const std::uint8_t*>(bits) + (std::size_t(y) * cell + std::size_t(x)) * 4;
        return std::max(pixel[0], std::max(pixel[1], pixel[2]));
    };
    for (const char32_t codepoint : points) {
        std::memset(bits, 0, std::size_t(cell) * cell * 4);
        if (codepoint > 0xFFFF) continue;
        const wchar_t character = static_cast<wchar_t>(codepoint);
        TextOutW(dc, 16, 16, &character, 1);
        GdiFlush();
        SIZE size{};
        GetTextExtentPoint32W(dc, &character, 1, &size);
        Glyph glyph;
        glyph.advance = float(std::max(int(size.cx), 1));
        int minX = cell;
        int minY = cell;
        int maxX = -1;
        int maxY = -1;
        for (int y = 0; y < cell; ++y) {
            for (int x = 0; x < cell; ++x) {
                if (!coverage(x, y)) continue;
                minX = std::min(minX, x);
                minY = std::min(minY, y);
                maxX = std::max(maxX, x);
                maxY = std::max(maxY, y);
            }
        }
        if (maxX >= minX && maxY >= minY) {
            const int gw = maxX - minX + 1;
            const int gh = maxY - minY + 1;
            if (gw < 110 && gh < 110) {
                if (penX + gw + 2 > int(kAtlas)) {
                    penX = 20;
                    penY += rowH + 2;
                    rowH = 0;
                }
                if (penY + gh + 2 > int(kAtlas)) {
                    SelectObject(dc, oldFont);
                    SelectObject(dc, oldBitmap);
                    DeleteObject(dib);
                    DeleteObject(font);
                    DeleteDC(dc);
                    throw std::runtime_error("Visor font atlas is full");
                }
                for (int y = 0; y < gh; ++y) {
                    for (int x = 0; x < gw; ++x) {
                        atlas[std::size_t(penY + y) * kAtlas + std::size_t(penX + x)] = coverage(minX + x, minY + y);
                    }
                }
                glyph.x = float(minX - 16);
                glyph.y = float(minY - 16);
                glyph.w = float(gw);
                glyph.h = float(gh);
                glyph.u0 = float(penX) / float(kAtlas);
                glyph.v0 = float(penY) / float(kAtlas);
                glyph.u1 = float(penX + gw) / float(kAtlas);
                glyph.v1 = float(penY + gh) / float(kAtlas);
                glyph.drawn = true;
                penX += gw + 2;
                rowH = std::max(rowH, gh);
            }
        }
        glyphs_.emplace(codepoint, glyph);
    }
    SelectObject(dc, oldFont);
    SelectObject(dc, oldBitmap);
    DeleteObject(dib);
    DeleteObject(font);
    DeleteDC(dc);
    spdlog::info("Visor typeface: {} glyphs, em {:.0f}", glyphs_.size(), em_);
    fontPixels_ = std::move(atlas);
}

void VisorOverlay::uploadFont(VkQueue queue, VkCommandPool pool) {
    VkImageCreateInfo image{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    image.imageType = VK_IMAGE_TYPE_2D;
    image.format = VK_FORMAT_R8_UNORM;
    image.extent = {kAtlas, kAtlas, 1};
    image.mipLevels = 1;
    image.arrayLayers = 1;
    image.samples = VK_SAMPLE_COUNT_1_BIT;
    image.tiling = VK_IMAGE_TILING_OPTIMAL;
    image.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    image.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VmaAllocationCreateInfo imageAllocation{};
    imageAllocation.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    check(vmaCreateImage(allocator_, &image, &imageAllocation, &font_, &fontMemory_, nullptr), "Create visor font");

    VkBufferCreateInfo stagingInfo{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    stagingInfo.size = VkDeviceSize(fontPixels_.size());
    stagingInfo.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    VmaAllocationCreateInfo stagingAllocation{};
    stagingAllocation.usage = VMA_MEMORY_USAGE_AUTO;
    stagingAllocation.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
    VkBuffer staging = VK_NULL_HANDLE;
    VmaAllocation stagingMemory = nullptr;
    VmaAllocationInfo mapped{};
    check(vmaCreateBuffer(allocator_, &stagingInfo, &stagingAllocation, &staging, &stagingMemory, &mapped), "Allocate visor font staging");
    struct StagingGuard {
        VmaAllocator allocator = nullptr;
        VkBuffer buffer = VK_NULL_HANDLE;
        VmaAllocation memory = nullptr;
        ~StagingGuard() { if (buffer) vmaDestroyBuffer(allocator, buffer, memory); }
    } stagingGuard{allocator_, staging, stagingMemory};
    std::memcpy(mapped.pMappedData, fontPixels_.data(), fontPixels_.size());
    check(vmaFlushAllocation(allocator_, stagingMemory, 0, VK_WHOLE_SIZE), "Flush visor font");
    fontPixels_.clear();
    fontPixels_.shrink_to_fit();

    VkCommandBufferAllocateInfo commandInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    commandInfo.commandPool = pool;
    commandInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    commandInfo.commandBufferCount = 1;
    VkCommandBuffer command = VK_NULL_HANDLE;
    check(vkAllocateCommandBuffers(device_, &commandInfo, &command), "Allocate visor font command");
    struct CommandGuard {
        VkDevice device = VK_NULL_HANDLE;
        VkCommandPool pool = VK_NULL_HANDLE;
        VkCommandBuffer buffer = VK_NULL_HANDLE;
        ~CommandGuard() { if (buffer) vkFreeCommandBuffers(device, pool, 1, &buffer); }
    } commandGuard{device_, pool, command};
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    check(vkBeginCommandBuffer(command, &begin), "Begin visor font upload");
    VkImageMemoryBarrier2 toCopy{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
    toCopy.srcStageMask = VK_PIPELINE_STAGE_2_NONE;
    toCopy.dstStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
    toCopy.dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    toCopy.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    toCopy.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    toCopy.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toCopy.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toCopy.image = font_;
    toCopy.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    VkMemoryBarrier2 host{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
    host.srcStageMask = VK_PIPELINE_STAGE_2_HOST_BIT;
    host.srcAccessMask = VK_ACCESS_2_HOST_WRITE_BIT;
    host.dstStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
    host.dstAccessMask = VK_ACCESS_2_TRANSFER_READ_BIT;
    VkDependencyInfo before{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    before.memoryBarrierCount = 1;
    before.pMemoryBarriers = &host;
    before.imageMemoryBarrierCount = 1;
    before.pImageMemoryBarriers = &toCopy;
    vkCmdPipelineBarrier2(command, &before);
    VkBufferImageCopy copy{};
    copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    copy.imageExtent = {kAtlas, kAtlas, 1};
    vkCmdCopyBufferToImage(command, staging, font_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
    VkImageMemoryBarrier2 toSample{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
    toSample.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
    toSample.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    toSample.dstStageMask = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
    toSample.dstAccessMask = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
    toSample.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    toSample.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    toSample.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toSample.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toSample.image = font_;
    toSample.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    VkDependencyInfo after{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    after.imageMemoryBarrierCount = 1;
    after.pImageMemoryBarriers = &toSample;
    vkCmdPipelineBarrier2(command, &after);
    check(vkEndCommandBuffer(command), "End visor font upload");
    VkCommandBufferSubmitInfo submitted{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO};
    submitted.commandBuffer = command;
    VkSubmitInfo2 submit{VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
    submit.commandBufferInfoCount = 1;
    submit.pCommandBufferInfos = &submitted;
    check(vkQueueSubmit2(queue, 1, &submit, VK_NULL_HANDLE), "Submit visor font");
    check(vkQueueWaitIdle(queue), "Wait visor font");
    commandGuard.buffer = VK_NULL_HANDLE;
    vkFreeCommandBuffers(device_, pool, 1, &command);

    VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    view.image = font_;
    view.viewType = VK_IMAGE_VIEW_TYPE_2D;
    view.format = VK_FORMAT_R8_UNORM;
    view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    check(vkCreateImageView(device_, &view, nullptr, &fontView_), "Create visor font view");
}

void VisorOverlay::destroyFont() noexcept {
    if (fontView_) vkDestroyImageView(device_, fontView_, nullptr);
    fontView_ = VK_NULL_HANDLE;
    if (font_) vmaDestroyImage(allocator_, font_, fontMemory_);
    font_ = VK_NULL_HANDLE;
    fontMemory_ = nullptr;
}

void VisorOverlay::createPipeline() {
    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].sType = stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vertexShader_;
    stages[0].pName = "main";
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fragmentShader_;
    stages[1].pName = "main";
    const VkVertexInputBindingDescription binding{0, sizeof(Vertex), VK_VERTEX_INPUT_RATE_VERTEX};
    const VkVertexInputAttributeDescription attributes[]{
        {0, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(Vertex, x)},
        {1, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(Vertex, u)},
        {2, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(Vertex, r)},
    };
    VkPipelineVertexInputStateCreateInfo input{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    input.vertexBindingDescriptionCount = 1;
    input.pVertexBindingDescriptions = &binding;
    input.vertexAttributeDescriptionCount = 3;
    input.pVertexAttributeDescriptions = attributes;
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
    VkPipelineColorBlendAttachmentState blend{};
    blend.blendEnable = VK_TRUE;
    blend.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
    blend.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    blend.colorBlendOp = VK_BLEND_OP_ADD;
    blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    blend.alphaBlendOp = VK_BLEND_OP_ADD;
    blend.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    VkPipelineColorBlendStateCreateInfo blending{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    blending.attachmentCount = 1;
    blending.pAttachments = &blend;
    const VkDynamicState dynamics[]{VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dynamic.dynamicStateCount = 2;
    dynamic.pDynamicStates = dynamics;
    VkPipelineRenderingCreateInfo rendering{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    rendering.colorAttachmentCount = 1;
    rendering.pColorAttachmentFormats = &format_;
    VkGraphicsPipelineCreateInfo pipeline{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    pipeline.pNext = &rendering;
    pipeline.stageCount = 2;
    pipeline.pStages = stages;
    pipeline.pVertexInputState = &input;
    pipeline.pInputAssemblyState = &assembly;
    pipeline.pViewportState = &viewport;
    pipeline.pRasterizationState = &raster;
    pipeline.pMultisampleState = &samples;
    pipeline.pColorBlendState = &blending;
    pipeline.pDynamicState = &dynamic;
    pipeline.layout = layout_;
    check(vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &pipeline, nullptr, &pipeline_), "Create visor pipeline");
}

const VisorOverlay::Glyph* VisorOverlay::findGlyph(char32_t codepoint) const {
    const auto found = glyphs_.find(codepoint);
    if (found != glyphs_.end()) return &found->second;
    const auto fallback = glyphs_.find(U'?');
    return fallback == glyphs_.end() ? nullptr : &fallback->second;
}

float VisorOverlay::measureText(std::string_view text, float scale, float tracking) const {
    float width = 0;
    bool any = false;
    decodeUtf8(text, [&](char32_t codepoint) {
        const Glyph* glyph = findGlyph(codepoint);
        if (!glyph) return;
        if (any) width += tracking;
        any = true;
        width += glyph->advance * scale;
    });
    return width;
}

void VisorOverlay::pushQuad(std::vector<Vertex>& vertices, float x, float y, float w, float h, float u0, float v0, float u1, float v1, float r, float g, float b, float a) const {
    if (w <= 0 || h <= 0 || vertices.size() + 6 > kMaxVertices) return;
    const Vertex corners[]{
        {x, y, u0, v0, r, g, b, a},
        {x + w, y, u1, v0, r, g, b, a},
        {x + w, y + h, u1, v1, r, g, b, a},
        {x, y, u0, v0, r, g, b, a},
        {x + w, y + h, u1, v1, r, g, b, a},
        {x, y + h, u0, v1, r, g, b, a},
    };
    vertices.insert(vertices.end(), std::begin(corners), std::end(corners));
}

void VisorOverlay::appendText(std::vector<Vertex>& vertices, const VisorDraw& draw) const {
    const float scale = em_ > 0 ? draw.h / em_ : 1;
    const float width = measureText(draw.text, scale, draw.tracking);
    float pen = draw.x;
    if (draw.align == 1) pen = draw.x + (draw.w - width) * 0.5f;
    else if (draw.align == 2) pen = draw.x + draw.w - width;
    pen = std::round(pen);
    bool any = false;
    decodeUtf8(draw.text, [&](char32_t codepoint) {
        const Glyph* glyph = findGlyph(codepoint);
        if (!glyph) return;
        if (any) pen += draw.tracking;
        any = true;
        if (glyph->drawn) {
            pushQuad(vertices, pen + glyph->x * scale, draw.y + glyph->y * scale, glyph->w * scale, glyph->h * scale,
                glyph->u0, glyph->v0, glyph->u1, glyph->v1, draw.r, draw.g, draw.b, draw.a);
        }
        pen += glyph->advance * scale;
    });
}

void VisorOverlay::record(VkCommandBuffer command, VkImageView target, VkExtent2D extent, const VisorFrame& frame) {
    if (!pipeline_ || !vertexMapped_ || !target || frame.draws.empty() || extent.width == 0 || extent.height == 0) return;
    std::vector<Vertex> vertices;
    vertices.reserve(std::min<std::size_t>(frame.draws.size() * 24, kMaxVertices));
    for (const auto& draw : frame.draws) {
        if (draw.a <= 0.0f) continue;
        if (draw.kind == VisorDrawKind::Rect) {
            pushQuad(vertices, draw.x, draw.y, draw.w, draw.h, whiteU_, whiteV_, whiteU_, whiteV_, draw.r, draw.g, draw.b, draw.a);
        } else appendText(vertices, draw);
    }
    if (vertices.empty()) return;
    const VkDeviceSize bytes = VkDeviceSize(vertices.size()) * sizeof(Vertex);
    std::memcpy(vertexMapped_, vertices.data(), std::size_t(bytes));
    check(vmaFlushAllocation(allocator_, vertexMemory_, 0, bytes), "Flush visor vertices");
    VkMemoryBarrier2 host{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
    host.srcStageMask = VK_PIPELINE_STAGE_2_HOST_BIT;
    host.srcAccessMask = VK_ACCESS_2_HOST_WRITE_BIT;
    host.dstStageMask = VK_PIPELINE_STAGE_2_VERTEX_ATTRIBUTE_INPUT_BIT;
    host.dstAccessMask = VK_ACCESS_2_VERTEX_ATTRIBUTE_READ_BIT;
    VkDependencyInfo dependency{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    dependency.memoryBarrierCount = 1;
    dependency.pMemoryBarriers = &host;
    vkCmdPipelineBarrier2(command, &dependency);

    VkRenderingAttachmentInfo color{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    color.imageView = target;
    color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    color.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingInfo rendering{VK_STRUCTURE_TYPE_RENDERING_INFO};
    rendering.renderArea = {{0, 0}, extent};
    rendering.layerCount = 1;
    rendering.colorAttachmentCount = 1;
    rendering.pColorAttachments = &color;
    vkCmdBeginRendering(command, &rendering);
    VkViewport viewport{0, 0, float(extent.width), float(extent.height), 0, 1};
    VkRect2D scissor{{0, 0}, extent};
    vkCmdSetViewport(command, 0, 1, &viewport);
    vkCmdSetScissor(command, 0, 1, &scissor);
    vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_);
    vkCmdBindDescriptorSets(command, VK_PIPELINE_BIND_POINT_GRAPHICS, layout_, 0, 1, &set_, 0, nullptr);
    const VkBuffer buffers[]{vertices_};
    const VkDeviceSize offsets[]{0};
    vkCmdBindVertexBuffers(command, 0, 1, buffers, offsets);
    const float push[]{float(extent.width), float(extent.height), 0, 0};
    vkCmdPushConstants(command, layout_, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(push), push);
    vkCmdDraw(command, std::uint32_t(vertices.size()), 1, 0, 0);
    vkCmdEndRendering(command);
}

}
