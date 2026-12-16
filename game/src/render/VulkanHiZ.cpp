#include "render/VulkanRenderer.h"
#include "render/VulkanSupport.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <stdexcept>
#include <vector>
#include <cstddef>
#include <cstdint>

namespace fits {

using render_detail::check;
using render_detail::ShaderModule;
using render_detail::imageBarrier;

void VulkanRenderer::createHiZ() {
    destroyHiZ();
    const std::uint32_t maxDim = std::max(extent_.width, extent_.height);
    std::uint32_t mipLevels = 1;
    while ((1u << mipLevels) <= maxDim) ++mipLevels;
    if (mipLevels > 10) mipLevels = 10;

    VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    info.imageType = VK_IMAGE_TYPE_2D;
    info.format = VK_FORMAT_R32_SFLOAT;
    info.extent = {extent_.width, extent_.height, 1};
    info.mipLevels = mipLevels;
    info.arrayLayers = 1;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    VmaAllocationCreateInfo allocation{};
    allocation.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    check(vmaCreateImage(allocator_, &info, &allocation, &hizDepth_.handle, &hizDepth_.allocation, nullptr), "Create HiZ depth");

    VkSamplerCreateInfo sampler{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sampler.magFilter = VK_FILTER_NEAREST;
    sampler.minFilter = VK_FILTER_NEAREST;
    sampler.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sampler.addressModeU = sampler.addressModeV = sampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sampler.maxLod = float(mipLevels - 1);
    check(vkCreateSampler(device_, &sampler, nullptr, &hizSampler_), "Create HiZ sampler");

    std::vector<VkDescriptorSetLayoutBinding> bindings;
    for (std::uint32_t i = 0; i < mipLevels; ++i) {
        bindings.push_back({i, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr});
    }
    bindings.push_back({mipLevels, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr});
    VkDescriptorSetLayoutCreateInfo setInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    setInfo.bindingCount = static_cast<std::uint32_t>(bindings.size());
    setInfo.pBindings = bindings.data();
    check(vkCreateDescriptorSetLayout(device_, &setInfo, nullptr, &hizSetLayout_), "Create HiZ set layout");

    std::vector<VkDescriptorPoolSize> poolSizes;
    poolSizes.push_back({VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, static_cast<std::uint32_t>(mipLevels)});
    poolSizes.push_back({VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1});
    VkDescriptorPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    poolInfo.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    poolInfo.maxSets = 1;
    poolInfo.poolSizeCount = static_cast<std::uint32_t>(poolSizes.size());
    poolInfo.pPoolSizes = poolSizes.data();
    check(vkCreateDescriptorPool(device_, &poolInfo, nullptr, &hizPool_), "Create HiZ pool");

    VkDescriptorSetAllocateInfo alloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    alloc.descriptorPool = hizPool_;
    alloc.descriptorSetCount = 1;
    alloc.pSetLayouts = &hizSetLayout_;
    check(vkAllocateDescriptorSets(device_, &alloc, &hizSet_), "Allocate HiZ set");

    for (std::uint32_t i = 0; i < mipLevels; ++i) {
        VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        view.image = hizDepth_.handle;
        view.viewType = VK_IMAGE_VIEW_TYPE_2D;
        view.format = VK_FORMAT_R32_SFLOAT;
        view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, i, 1, 0, 1};
        check(vkCreateImageView(device_, &view, nullptr, &hizLevelViews_[i]), "Create HiZ level view");
    }

    // Update foliage and cloud descriptor sets with Hi-Z
    VkDescriptorImageInfo hizInfo{hizSampler_, hizLevelViews_[0], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet foliageHizWrite{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    foliageHizWrite.dstSet = foliageSet_;
    foliageHizWrite.dstBinding = 6;
    foliageHizWrite.descriptorCount = 1;
    foliageHizWrite.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    foliageHizWrite.pImageInfo = &hizInfo;
    vkUpdateDescriptorSets(device_, 1, &foliageHizWrite, 0, nullptr);

    VkWriteDescriptorSet cloudHizWrite{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    cloudHizWrite.dstSet = cloudSet_;
    cloudHizWrite.dstBinding = 9;
    cloudHizWrite.descriptorCount = 1;
    cloudHizWrite.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    cloudHizWrite.pImageInfo = &hizInfo;
    vkUpdateDescriptorSets(device_, 1, &cloudHizWrite, 0, nullptr);

    std::vector<VkDescriptorImageInfo> imageInfos(mipLevels);
    for (std::uint32_t i = 0; i < mipLevels; ++i) {
        imageInfos[i] = {VK_NULL_HANDLE, hizLevelViews_[i], VK_IMAGE_LAYOUT_GENERAL};
    }
    imageInfos.push_back({hizSampler_, depthView_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});

    std::vector<VkWriteDescriptorSet> writes(bindings.size());
    for (std::size_t i = 0; i < bindings.size(); ++i) {
        writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[i].dstSet = hizSet_;
        writes[i].dstBinding = static_cast<std::uint32_t>(i);
        writes[i].descriptorCount = 1;
        writes[i].descriptorType = bindings[i].descriptorType;
        writes[i].pImageInfo = &imageInfos[i];
    }
    vkUpdateDescriptorSets(device_, static_cast<std::uint32_t>(writes.size()), writes.data(), 0, nullptr);

    const char* base = SDL_GetBasePath();
    if (!base) throw std::runtime_error(SDL_GetError());
    const auto shaderPath = std::filesystem::path(base) / "shaders";
    const ShaderModule compute(device_, shaderPath / "hiz.comp.spv");

    VkPushConstantRange pushRange{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(std::int32_t)};
    VkPipelineLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    layoutInfo.setLayoutCount = 1;
    layoutInfo.pSetLayouts = &hizSetLayout_;
    layoutInfo.pushConstantRangeCount = 1;
    layoutInfo.pPushConstantRanges = &pushRange;
    check(vkCreatePipelineLayout(device_, &layoutInfo, nullptr, &hizPipelineLayout_), "Create HiZ pipeline layout");

    VkComputePipelineCreateInfo computeInfo{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    computeInfo.layout = hizPipelineLayout_;
    computeInfo.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    computeInfo.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    computeInfo.stage.module = compute.handle;
    computeInfo.stage.pName = "main";
    check(vkCreateComputePipelines(device_, VK_NULL_HANDLE, 1, &computeInfo, nullptr, &hizPipeline_), "Create HiZ pipeline");
}

void VulkanRenderer::destroyHiZ() {
    if (!device_) return;
    if (hizPipeline_) vkDestroyPipeline(device_, hizPipeline_, nullptr);
    hizPipeline_ = VK_NULL_HANDLE;
    if (hizPipelineLayout_) vkDestroyPipelineLayout(device_, hizPipelineLayout_, nullptr);
    hizPipelineLayout_ = VK_NULL_HANDLE;
    if (hizSet_) vkFreeDescriptorSets(device_, hizPool_, 1, &hizSet_);
    hizSet_ = VK_NULL_HANDLE;
    if (hizPool_) vkDestroyDescriptorPool(device_, hizPool_, nullptr);
    hizPool_ = VK_NULL_HANDLE;
    if (hizSetLayout_) vkDestroyDescriptorSetLayout(device_, hizSetLayout_, nullptr);
    hizSetLayout_ = VK_NULL_HANDLE;
    if (hizSampler_) vkDestroySampler(device_, hizSampler_, nullptr);
    hizSampler_ = VK_NULL_HANDLE;
    for (auto& view : hizLevelViews_) {
        if (view) vkDestroyImageView(device_, view, nullptr);
        view = VK_NULL_HANDLE;
    }
    if (hizDepth_.handle) vmaDestroyImage(allocator_, hizDepth_.handle, hizDepth_.allocation);
    hizDepth_ = {};
}

void VulkanRenderer::generateHiZ() {
    if (!device_) return;
    const std::uint32_t maxDim = std::max(extent_.width, extent_.height);
    std::uint32_t mipLevels = 1;
    while ((1u << mipLevels) <= maxDim) ++mipLevels;
    if (mipLevels > 10) mipLevels = 10;

    imageBarrier(commandBuffer_, depth_, VK_IMAGE_ASPECT_DEPTH_BIT,
        VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
        VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
        VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);

    {
        VkImageMemoryBarrier2 barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
        barrier.srcStageMask = VK_PIPELINE_STAGE_2_NONE;
        barrier.srcAccessMask = 0;
        barrier.dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
        barrier.dstAccessMask = VK_ACCESS_2_SHADER_WRITE_BIT;
        barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        barrier.newLayout = VK_IMAGE_LAYOUT_GENERAL;
        barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.image = hizDepth_.handle;
        barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, mipLevels, 0, 1};
        VkDependencyInfo dependency{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
        dependency.imageMemoryBarrierCount = 1;
        dependency.pImageMemoryBarriers = &barrier;
        vkCmdPipelineBarrier2(commandBuffer_, &dependency);
    }

    vkCmdBindPipeline(commandBuffer_, VK_PIPELINE_BIND_POINT_COMPUTE, hizPipeline_);
    vkCmdBindDescriptorSets(commandBuffer_, VK_PIPELINE_BIND_POINT_COMPUTE, hizPipelineLayout_, 0, 1, &hizSet_, 0, nullptr);

    for (std::uint32_t lvl = 0; lvl < mipLevels; ++lvl) {
        std::int32_t level = static_cast<std::int32_t>(lvl);
        vkCmdPushConstants(commandBuffer_, hizPipelineLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(level), &level);
        std::uint32_t dim = extent_.width >> lvl;
        std::uint32_t curW = std::max(1u, dim);
        std::uint32_t curH = std::max(1u, extent_.height >> lvl);
        std::uint32_t groupX = (curW + 15) / 16;
        std::uint32_t groupY = (curH + 15) / 16;
        vkCmdDispatch(commandBuffer_, groupX, groupY, 1);

        if (lvl + 1 < mipLevels) {
            imageBarrier(commandBuffer_, hizDepth_.handle, VK_IMAGE_ASPECT_COLOR_BIT,
                VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL,
                VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_WRITE_BIT,
                VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT);
        }
    }

    imageBarrier(commandBuffer_, depth_, VK_IMAGE_ASPECT_DEPTH_BIT,
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
        VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
        VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
        VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT);

    // Transition Hi-Z from GENERAL to SHADER_READ_ONLY_OPTIMAL for sampling
    imageBarrier(commandBuffer_, hizDepth_.handle, VK_IMAGE_ASPECT_COLOR_BIT,
        VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_WRITE_BIT,
        VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
}

}
