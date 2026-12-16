#include "render/VulkanRenderer.h"
#include "render/ShaderTypes.h"
#include "render/VulkanSupport.h"
#include <SDL3/SDL.h>
#include <array>
#include <chrono>
#include <utility>
#include <cstring>
#include <stdexcept>
#include <cstddef>
#include <cstdint>

namespace fits {

using render_detail::SceneLightingUBO;
using render_detail::check;
using render_detail::ShaderModule;
using render_detail::imageBarrier;

void VulkanRenderer::createCloudCover() {
    VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    info.imageType = VK_IMAGE_TYPE_2D;
    info.format = VK_FORMAT_R8_UNORM;
    info.extent = {std::uint32_t(kCloudCoverWidth), std::uint32_t(kCloudCoverHeight), 1};
    info.mipLevels = 1;
    info.arrayLayers = 1;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    VmaAllocationCreateInfo allocation{};
    allocation.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    check(vmaCreateImage(allocator_, &info, &allocation, &cloudCover_.handle, &cloudCover_.allocation, nullptr), "Create cloud cover");
    VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    view.image = cloudCover_.handle;
    view.viewType = VK_IMAGE_VIEW_TYPE_2D;
    view.format = info.format;
    view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    check(vkCreateImageView(device_, &view, nullptr, &cloudCover_.view), "Create cloud cover view");
    VkSamplerCreateInfo sampler{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sampler.magFilter = VK_FILTER_LINEAR;
    sampler.minFilter = VK_FILTER_LINEAR;
    sampler.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sampler.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    sampler.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    check(vkCreateSampler(device_, &sampler, nullptr, &cloudSampler_), "Create cloud sampler");
    cloudStaging_ = createBuffer(VkDeviceSize(kCloudCoverWidth) * kCloudCoverHeight, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
    cloudCoverPixels_.assign(std::size_t(kCloudCoverWidth) * kCloudCoverHeight, 0);

    VkImageCreateInfo shadowInfo{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    shadowInfo.imageType = VK_IMAGE_TYPE_2D;
    shadowInfo.format = VK_FORMAT_D32_SFLOAT;
    shadowInfo.extent = {shadowMapSize_, shadowMapSize_, 1};
    shadowInfo.mipLevels = 1;
    shadowInfo.arrayLayers = 3;
    shadowInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    shadowInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    shadowInfo.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    check(vmaCreateImage(allocator_, &shadowInfo, &allocation, &shadowMap_.handle, &shadowMap_.allocation, nullptr), "Create shadow map");
    VkImageViewCreateInfo shadowView{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    shadowView.image = shadowMap_.handle;
    shadowView.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
    shadowView.format = shadowInfo.format;
    shadowView.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 3};
    check(vkCreateImageView(device_, &shadowView, nullptr, &shadowMap_.view), "Create shadow map view");
    for (std::uint32_t layer = 0; layer < 3; ++layer) {
        VkImageViewCreateInfo layerView = shadowView;
        layerView.viewType = VK_IMAGE_VIEW_TYPE_2D;
        layerView.subresourceRange.baseArrayLayer = layer;
        layerView.subresourceRange.layerCount = 1;
        check(vkCreateImageView(device_, &layerView, nullptr, &shadowLayerViews_[layer]), "Create shadow cascade view");
    }
    VkSamplerCreateInfo shadowSampler{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    shadowSampler.magFilter = VK_FILTER_LINEAR;
    shadowSampler.minFilter = VK_FILTER_LINEAR;
    shadowSampler.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    shadowSampler.addressModeU = shadowSampler.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    shadowSampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    shadowSampler.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
    check(vkCreateSampler(device_, &shadowSampler, nullptr, &shadowSampler_), "Create shadow sampler");
    sceneUniforms_ = createBuffer(sizeof(SceneLightingUBO), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
    std::memset(sceneUniforms_.mapped, 0, sizeof(SceneLightingUBO));
    check(vmaFlushAllocation(allocator_, sceneUniforms_.allocation, 0, sizeof(SceneLightingUBO)), "Flush scene uniforms");

    const VkDescriptorPoolSize poolSizes[] = {
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 12},
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 2},
    };
    VkDescriptorPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    poolInfo.maxSets = 1;
    poolInfo.poolSizeCount = 2;
    poolInfo.pPoolSizes = poolSizes;
    check(vkCreateDescriptorPool(device_, &poolInfo, nullptr, &cloudPool_), "Create cloud descriptor pool");
    VkDescriptorSetAllocateInfo alloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    alloc.descriptorPool = cloudPool_;
    alloc.descriptorSetCount = 1;
    alloc.pSetLayouts = &cloudSetLayout_;
    check(vkAllocateDescriptorSets(device_, &alloc, &cloudSet_), "Allocate cloud descriptors");
    VkDescriptorImageInfo cloudImage{cloudSampler_, cloudCover_.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo shadowImage{shadowSampler_, shadowMap_.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    // Dummy 1x1 image for Hi-Z initial write (replaced later in createHiZ)
    VkImageCreateInfo dummyInfo{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    dummyInfo.imageType = VK_IMAGE_TYPE_2D;
    dummyInfo.format = VK_FORMAT_R32_SFLOAT;
    dummyInfo.extent = {1, 1, 1};
    dummyInfo.mipLevels = 1;
    dummyInfo.arrayLayers = 1;
    dummyInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    dummyInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    dummyInfo.usage = VK_IMAGE_USAGE_SAMPLED_BIT;
    VkImage dummyImage;
    VmaAllocation dummyAlloc;
    VmaAllocationCreateInfo dummyAllocation{};
    dummyAllocation.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    check(vmaCreateImage(allocator_, &dummyInfo, &dummyAllocation, &dummyImage, &dummyAlloc, nullptr), "Create dummy HiZ");
    VkImageViewCreateInfo dummyViewInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    dummyViewInfo.image = dummyImage;
    dummyViewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
    dummyViewInfo.format = VK_FORMAT_R32_SFLOAT;
    dummyViewInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    VkImageView dummyView;
    check(vkCreateImageView(device_, &dummyViewInfo, nullptr, &dummyView), "Create dummy HiZ view");
    VkDescriptorImageInfo hizInfo{cloudSampler_, dummyView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorBufferInfo uboInfo{sceneUniforms_.handle, 0, sizeof(SceneLightingUBO)};
    VkWriteDescriptorSet writes[4]{};
    writes[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[0].dstSet = cloudSet_;
    writes[0].dstBinding = 0;
    writes[0].descriptorCount = 1;
    writes[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    writes[0].pImageInfo = &cloudImage;
    writes[1] = writes[0];
    writes[1].dstBinding = 1;
    writes[1].pImageInfo = &shadowImage;
    writes[2].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[2].dstSet = cloudSet_;
    writes[2].dstBinding = 2;
    writes[2].descriptorCount = 1;
    writes[2].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    writes[2].pBufferInfo = &uboInfo;
    writes[3] = writes[0];
    writes[3].dstBinding = 9;
    writes[3].pImageInfo = &hizInfo;
    vkUpdateDescriptorSets(device_, 4, writes, 0, nullptr);
    vkDestroyImageView(device_, dummyView, nullptr);
    vmaDestroyImage(allocator_, dummyImage, dummyAlloc);
}

void VulkanRenderer::updateCloudCover(VkCommandBuffer command, const PlanetConfig& config, double timeSeconds) {
    double sampledTime = timeSeconds;
    if (!cloudShaderReady_) {
        writeCloudCover(config, timeSeconds, cloudCoverPixels_.data(), kCloudCoverWidth, kCloudCoverHeight);
    } else if (cloudCoverUpdate_.valid()) {
        if (cloudCoverUpdate_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        auto update = cloudCoverUpdate_.get();
        if (update.config.seed != config.seed || update.config.radius != config.radius) return;
        sampledTime = update.time;
        cloudCoverPixels_ = std::move(update.pixels);
    } else {
        if (config.seed == cloudCoverSeed_ && timeSeconds - cloudCoverTime_ < 2.0) return;
        cloudCoverUpdate_ = std::async(std::launch::async, [config, timeSeconds] {
            CloudCoverUpdate update;
            update.config = config;
            update.time = timeSeconds;
            update.pixels.resize(std::size_t(kCloudCoverWidth) * kCloudCoverHeight);
            writeCloudCover(config, timeSeconds, update.pixels.data(), kCloudCoverWidth, kCloudCoverHeight);
            return update;
        });
        return;
    }
    std::memcpy(cloudStaging_.mapped, cloudCoverPixels_.data(), cloudCoverPixels_.size());
    check(vmaFlushAllocation(allocator_, cloudStaging_.allocation, 0, cloudCoverPixels_.size()), "Flush cloud cover");
    imageBarrier(command, cloudCover_.handle, VK_IMAGE_ASPECT_COLOR_BIT,
        cloudShaderReady_ ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        cloudShaderReady_ ? VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT : VK_PIPELINE_STAGE_2_NONE,
        cloudShaderReady_ ? VK_ACCESS_2_SHADER_SAMPLED_READ_BIT : 0,
        VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    VkBufferImageCopy copy{};
    copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    copy.imageExtent = {std::uint32_t(kCloudCoverWidth), std::uint32_t(kCloudCoverHeight), 1};
    vkCmdCopyBufferToImage(command, cloudStaging_.handle, cloudCover_.handle, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
    imageBarrier(command, cloudCover_.handle, VK_IMAGE_ASPECT_COLOR_BIT,
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
        VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    cloudCoverTime_ = sampledTime;
    cloudCoverSeed_ = config.seed;
    cloudShaderReady_ = true;
}

void VulkanRenderer::createSkyPipeline() {
    const char* base = SDL_GetBasePath();
    if (!base) throw std::runtime_error(SDL_GetError());
    const auto shaderPath = std::filesystem::path(base) / "shaders";
    const ShaderModule vertex(device_, shaderPath / "sky.vert.spv");
    const ShaderModule fragment(device_, shaderPath / "sky.frag.spv");
    std::array<VkPipelineShaderStageCreateInfo, 2> stages{};
    for (auto& stage : stages) { stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO; stage.pName = "main"; }
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vertex.handle;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fragment.handle;
    VkPipelineVertexInputStateCreateInfo input{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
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
    depth.depthWriteEnable = VK_FALSE;
    depth.depthCompareOp = VK_COMPARE_OP_EQUAL;
    VkPipelineColorBlendAttachmentState blendAttachment{};
    blendAttachment.blendEnable = VK_TRUE;
    blendAttachment.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
    blendAttachment.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    blendAttachment.colorBlendOp = VK_BLEND_OP_ADD;
    blendAttachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    blendAttachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    blendAttachment.alphaBlendOp = VK_BLEND_OP_ADD;
    blendAttachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    blend.attachmentCount = 1;
    blend.pAttachments = &blendAttachment;
    const VkDynamicState dynamicStates[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dynamic.dynamicStateCount = 2;
    dynamic.pDynamicStates = dynamicStates;
    VkPipelineRenderingCreateInfo rendering{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    rendering.colorAttachmentCount = 1;
    rendering.pColorAttachmentFormats = &sceneFormat_;
    rendering.depthAttachmentFormat = VK_FORMAT_D32_SFLOAT;
    VkGraphicsPipelineCreateInfo pipeline{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    pipeline.pNext = &rendering;
    pipeline.stageCount = std::uint32_t(stages.size());
    pipeline.pStages = stages.data();
    pipeline.pVertexInputState = &input;
    pipeline.pInputAssemblyState = &assembly;
    pipeline.pViewportState = &viewport;
    pipeline.pRasterizationState = &raster;
    pipeline.pMultisampleState = &samples;
    pipeline.pDepthStencilState = &depth;
    pipeline.pColorBlendState = &blend;
    pipeline.pDynamicState = &dynamic;
    pipeline.layout = skyPipelineLayout_;
    check(vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &pipeline, nullptr, &skyPipeline_), "Create sky pipeline");
}

}
