#include "render/VulkanRenderer.h"
#include "render/VulkanSupport.h"
#include <algorithm>
#include <array>
#include <cstring>
#include <stdexcept>
#include <vector>
#include <cstddef>
#include <cstdint>

namespace fits {

using render_detail::check;

VulkanRenderer::Image VulkanRenderer::createMipTextureArray(
    const std::vector<std::uint8_t>& payload,
    std::uint32_t baseSize,
    std::uint32_t mipLevels,
    std::uint32_t layers,
    std::uint32_t layerMipBytes,
    bool srgb) {
    VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    info.imageType = VK_IMAGE_TYPE_2D;
    info.format = srgb ? VK_FORMAT_R8G8B8A8_SRGB : VK_FORMAT_R8G8B8A8_UNORM;
    info.extent = {baseSize, baseSize, 1};
    info.mipLevels = mipLevels;
    info.arrayLayers = layers;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    VmaAllocationCreateInfo allocation{};
    allocation.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    Image image;
    check(vmaCreateImage(allocator_, &info, &allocation, &image.handle, &image.allocation, nullptr), "Create mip texture array");
    auto staging = createBuffer(payload.size(), VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
    std::memcpy(staging.mapped, payload.data(), payload.size());
    check(vmaFlushAllocation(allocator_, staging.allocation, 0, VK_WHOLE_SIZE), "Flush mip texture staging");
    VkCommandBufferAllocateInfo commandAlloc{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    commandAlloc.commandPool = commandPool_;
    commandAlloc.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    commandAlloc.commandBufferCount = 1;
    VkCommandBuffer command = VK_NULL_HANDLE;
    check(vkAllocateCommandBuffers(device_, &commandAlloc, &command), "Allocate mip texture upload command");
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    check(vkBeginCommandBuffer(command, &begin), "Begin mip texture upload");
    VkImageMemoryBarrier2 barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
    barrier.srcStageMask = VK_PIPELINE_STAGE_2_NONE;
    barrier.dstStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
    barrier.dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image.handle;
    barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, mipLevels, 0, layers};
    VkDependencyInfo dependency{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    dependency.imageMemoryBarrierCount = 1;
    dependency.pImageMemoryBarriers = &barrier;
    vkCmdPipelineBarrier2(command, &dependency);
    std::vector<VkBufferImageCopy> copies;
    copies.reserve(std::size_t(layers) * mipLevels);
    for (std::uint32_t layer = 0; layer < layers; ++layer) {
        VkDeviceSize mipOffset = VkDeviceSize(layer) * layerMipBytes;
        std::uint32_t w = baseSize;
        for (std::uint32_t mip = 0; mip < mipLevels; ++mip) {
            VkBufferImageCopy copy{};
            copy.bufferOffset = mipOffset;
            copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, mip, layer, 1};
            copy.imageExtent = {w, w, 1};
            copies.push_back(copy);
            mipOffset += VkDeviceSize(w) * w * 4;
            w = std::max(1u, w >> 1);
        }
    }
    vkCmdCopyBufferToImage(command, staging.handle, image.handle, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, std::uint32_t(copies.size()), copies.data());
    barrier.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
    barrier.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    barrier.dstStageMask = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
    barrier.dstAccessMask = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
    barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    vkCmdPipelineBarrier2(command, &dependency);
    check(vkEndCommandBuffer(command), "End mip texture upload");
    VkCommandBufferSubmitInfo submitCommand{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO};
    submitCommand.commandBuffer = command;
    VkSubmitInfo2 submit{VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
    submit.commandBufferInfoCount = 1;
    submit.pCommandBufferInfos = &submitCommand;
    check(vkQueueSubmit2(queue_, 1, &submit, VK_NULL_HANDLE), "Submit mip texture upload");
    check(vkQueueWaitIdle(queue_), "Wait mip texture upload");
    vkFreeCommandBuffers(device_, commandPool_, 1, &command);
    destroyBuffer(staging);
    VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    view.image = image.handle;
    view.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
    view.format = info.format;
    view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, mipLevels, 0, layers};
    check(vkCreateImageView(device_, &view, nullptr, &image.view), "Create mip texture array view");
    return image;
}

VulkanRenderer::Image VulkanRenderer::createTextureArray(const TreeTextureLayer layers[TreeLibrary::kSpecies]) {
    const std::uint32_t width = layers[0].width, height = layers[0].height;
    for (int i = 0; i < TreeLibrary::kSpecies; ++i)
        if (layers[i].width != width || layers[i].height != height || layers[i].rgba.size() != width * height * 4)
            throw std::runtime_error("Tree texture layers must share dimensions");
    VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    info.imageType = VK_IMAGE_TYPE_2D;
    info.format = VK_FORMAT_R8G8B8A8_SRGB;
    info.extent = {width, height, 1};
    info.mipLevels = 1;
    info.arrayLayers = TreeLibrary::kSpecies;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    VmaAllocationCreateInfo allocation{};
    allocation.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    Image image;
    check(vmaCreateImage(allocator_, &info, &allocation, &image.handle, &image.allocation, nullptr), "Create texture array");
    const VkDeviceSize layerBytes = VkDeviceSize(width) * height * 4;
    auto staging = createBuffer(layerBytes * TreeLibrary::kSpecies, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
    for (int i = 0; i < TreeLibrary::kSpecies; ++i)
        std::memcpy(static_cast<std::uint8_t*>(staging.mapped) + layerBytes * i, layers[i].rgba.data(), layerBytes);
    check(vmaFlushAllocation(allocator_, staging.allocation, 0, VK_WHOLE_SIZE), "Flush texture staging");
    VkCommandBufferAllocateInfo commandAlloc{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    commandAlloc.commandPool = commandPool_;
    commandAlloc.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    commandAlloc.commandBufferCount = 1;
    VkCommandBuffer command = VK_NULL_HANDLE;
    check(vkAllocateCommandBuffers(device_, &commandAlloc, &command), "Allocate texture upload command");
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    check(vkBeginCommandBuffer(command, &begin), "Begin texture upload");
    VkImageMemoryBarrier2 barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
    barrier.srcStageMask = VK_PIPELINE_STAGE_2_NONE;
    barrier.dstStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
    barrier.dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image.handle;
    barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, TreeLibrary::kSpecies};
    VkDependencyInfo dependency{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    dependency.imageMemoryBarrierCount = 1;
    dependency.pImageMemoryBarriers = &barrier;
    vkCmdPipelineBarrier2(command, &dependency);
    std::array<VkBufferImageCopy, TreeLibrary::kSpecies> copies{};
    for (int i = 0; i < TreeLibrary::kSpecies; ++i) {
        copies[i].bufferOffset = layerBytes * i;
        copies[i].imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, std::uint32_t(i), 1};
        copies[i].imageExtent = {width, height, 1};
    }
    vkCmdCopyBufferToImage(command, staging.handle, image.handle, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, TreeLibrary::kSpecies, copies.data());
    barrier.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
    barrier.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    barrier.dstStageMask = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
    barrier.dstAccessMask = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
    barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    vkCmdPipelineBarrier2(command, &dependency);
    check(vkEndCommandBuffer(command), "End texture upload");
    VkCommandBufferSubmitInfo submitCommand{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO};
    submitCommand.commandBuffer = command;
    VkSubmitInfo2 submit{VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
    submit.commandBufferInfoCount = 1;
    submit.pCommandBufferInfos = &submitCommand;
    check(vkQueueSubmit2(queue_, 1, &submit, VK_NULL_HANDLE), "Submit texture upload");
    check(vkQueueWaitIdle(queue_), "Wait texture upload");
    vkFreeCommandBuffers(device_, commandPool_, 1, &command);
    destroyBuffer(staging);
    VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    view.image = image.handle;
    view.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
    view.format = info.format;
    view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, TreeLibrary::kSpecies};
    check(vkCreateImageView(device_, &view, nullptr, &image.view), "Create texture array view");
    return image;
}

void VulkanRenderer::destroyImage(Image& image) {
    if (image.view) vkDestroyImageView(device_, image.view, nullptr);
    if (image.handle) vmaDestroyImage(allocator_, image.handle, image.allocation);
    image = {};
}

VulkanRenderer::Buffer VulkanRenderer::createBuffer(VkDeviceSize size, VkBufferUsageFlags usage, bool readback) {
    VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    info.size = size;
    info.usage = usage;
    VmaAllocationCreateInfo allocation{};
    allocation.usage = VMA_MEMORY_USAGE_AUTO;
    allocation.flags = VMA_ALLOCATION_CREATE_MAPPED_BIT | (readback ? VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT : VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT);
    Buffer buffer;
    VmaAllocationInfo mapped{};
    check(vmaCreateBuffer(allocator_, &info, &allocation, &buffer.handle, &buffer.allocation, &mapped), "Allocate GPU buffer");
    buffer.mapped = mapped.pMappedData;
    return buffer;
}

void VulkanRenderer::destroyBuffer(Buffer& buffer) {
    if (buffer.handle) vmaDestroyBuffer(allocator_, buffer.handle, buffer.allocation);
    buffer = {};
}

void VulkanRenderer::recreateMaterialSamplers() {
    VkPhysicalDeviceFeatures supported{};
    vkGetPhysicalDeviceFeatures(physicalDevice_, &supported);
    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(physicalDevice_, &properties);
    const float anisotropy = supported.samplerAnisotropy
        ? std::min(graphics_.anisotropy(), properties.limits.maxSamplerAnisotropy) : 1.0f;
    if (terrainSampler_) vkDestroySampler(device_, terrainSampler_, nullptr);
    terrainSampler_ = VK_NULL_HANDLE;
    if (grassSampler_) vkDestroySampler(device_, grassSampler_, nullptr);
    grassSampler_ = VK_NULL_HANDLE;
    VkSamplerCreateInfo terrainSampler{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    terrainSampler.magFilter = VK_FILTER_LINEAR;
    terrainSampler.minFilter = VK_FILTER_LINEAR;
    terrainSampler.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    terrainSampler.addressModeU = terrainSampler.addressModeV = terrainSampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    terrainSampler.mipLodBias = graphics_.terrainMipBias();
    terrainSampler.maxLod = float(TerrainMaterialLibrary::kMipLevels);
    if (supported.samplerAnisotropy && anisotropy > 1.0f) {
        terrainSampler.anisotropyEnable = VK_TRUE;
        terrainSampler.maxAnisotropy = anisotropy;
    }
    check(vkCreateSampler(device_, &terrainSampler, nullptr, &terrainSampler_), "Create terrain sampler");
    VkSamplerCreateInfo grassSampler{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    grassSampler.magFilter = VK_FILTER_LINEAR;
    grassSampler.minFilter = VK_FILTER_LINEAR;
    grassSampler.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    grassSampler.addressModeU = grassSampler.addressModeV = grassSampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    grassSampler.mipLodBias = graphics_.grassMipBias();
    grassSampler.maxLod = float(GrassLibrary::kMipLevels);
    if (supported.samplerAnisotropy && anisotropy > 1.0f) {
        grassSampler.anisotropyEnable = VK_TRUE;
        grassSampler.maxAnisotropy = anisotropy;
    }
    check(vkCreateSampler(device_, &grassSampler, nullptr, &grassSampler_), "Create grass sampler");
    VkDescriptorImageInfo albInfo{terrainSampler_, terrainAlbedoRough_.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo nrmInfo{terrainSampler_, terrainNormalHeightAo_.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo grassInfo{grassSampler_, grassAlbedo_.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet writes[3]{};
    writes[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[0].dstSet = cloudSet_;
    writes[0].dstBinding = 3;
    writes[0].descriptorCount = 1;
    writes[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    writes[0].pImageInfo = &albInfo;
    writes[1] = writes[0];
    writes[1].dstBinding = 4;
    writes[1].pImageInfo = &nrmInfo;
    writes[2] = writes[0];
    writes[2].dstBinding = 5;
    writes[2].pImageInfo = &grassInfo;
    vkUpdateDescriptorSets(device_, 3, writes, 0, nullptr);
    appliedAnisotropy_ = graphics_.anisotropy();
    appliedTerrainBias_ = graphics_.terrainMipBias();
    appliedGrassBias_ = graphics_.grassMipBias();
}

}
