#include "render/VulkanRenderer.h"
#include "render/ShaderTypes.h"
#include "render/VulkanSupport.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cstring>
#include <stdexcept>
#include <cstddef>
#include <cstdint>

namespace fits {

using render_detail::PostPush;
using render_detail::PostParamsData;
using render_detail::kLumWidth;
using render_detail::kLumHeight;
using render_detail::check;
using render_detail::ShaderModule;
using render_detail::imageBarrier;

void VulkanRenderer::createFrameTargets() {
    destroyFrameTargets();
    const auto makeTarget = [&](Image& image, VkFormat format, VkExtent2D extent, VkImageUsageFlags usage,
        VkImageAspectFlags aspect = VK_IMAGE_ASPECT_COLOR_BIT) {
        VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        info.imageType = VK_IMAGE_TYPE_2D;
        info.format = format;
        info.extent = {extent.width, extent.height, 1};
        info.mipLevels = 1;
        info.arrayLayers = 1;
        info.samples = VK_SAMPLE_COUNT_1_BIT;
        info.tiling = VK_IMAGE_TILING_OPTIMAL;
        info.usage = usage;
        VmaAllocationCreateInfo allocation{};
        allocation.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
        check(vmaCreateImage(allocator_, &info, &allocation, &image.handle, &image.allocation, nullptr), "Create frame target");
        VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        view.image = image.handle;
        view.viewType = VK_IMAGE_VIEW_TYPE_2D;
        view.format = format;
        view.subresourceRange = {aspect, 0, 1, 0, 1};
        check(vkCreateImageView(device_, &view, nullptr, &image.view), "Create frame target view");
    };
    const VkImageUsageFlags colorUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    makeTarget(hdrColor_, sceneFormat_, extent_, colorUsage | VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
    makeTarget(waterSceneColor_, sceneFormat_, extent_, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
    waterReflectionExtent_ = {std::max(1u, (extent_.width + 1) / 2), std::max(1u, (extent_.height + 1) / 2)};
    makeTarget(waterReflectionColor_, sceneFormat_, waterReflectionExtent_, colorUsage);
    makeTarget(waterReflectionDepth_, VK_FORMAT_D32_SFLOAT, waterReflectionExtent_, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
        VK_IMAGE_ASPECT_DEPTH_BIT);
    waterViewUniforms_ = createBuffer(sizeof(render_detail::WaterViewUniforms), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
    makeTarget(waterSceneDepth_, VK_FORMAT_D32_SFLOAT, extent_, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
        VK_IMAGE_ASPECT_DEPTH_BIT);
    makeTarget(historyColor_[0], sceneFormat_, extent_, colorUsage);
    makeTarget(historyColor_[1], sceneFormat_, extent_, colorUsage);
    makeTarget(lumImage_, VK_FORMAT_R32_SFLOAT, {kLumWidth, kLumHeight}, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
    lumReadback_ = createBuffer(VkDeviceSize(kLumWidth) * kLumHeight * sizeof(float), VK_BUFFER_USAGE_TRANSFER_DST_BIT, true);
    postParams_ = createBuffer(sizeof(PostParamsData), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);

    VkSamplerCreateInfo sampler{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sampler.magFilter = VK_FILTER_LINEAR;
    sampler.minFilter = VK_FILTER_LINEAR;
    sampler.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sampler.addressModeU = sampler.addressModeV = sampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    check(vkCreateSampler(device_, &sampler, nullptr, &postSampler_), "Create post sampler");
    sampler.magFilter = VK_FILTER_NEAREST;
    sampler.minFilter = VK_FILTER_NEAREST;
    check(vkCreateSampler(device_, &sampler, nullptr, &depthSampler_), "Create depth sampler");
    const VkDescriptorImageInfo waterDepthInfo{depthSampler_, waterSceneDepth_.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet waterDepthWrite{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    waterDepthWrite.dstSet = cloudSet_;
    waterDepthWrite.dstBinding = 10;
    waterDepthWrite.descriptorCount = 1;
    waterDepthWrite.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    waterDepthWrite.pImageInfo = &waterDepthInfo;
    vkUpdateDescriptorSets(device_, 1, &waterDepthWrite, 0, nullptr);
    const VkDescriptorImageInfo waterColorInfo{postSampler_, waterSceneColor_.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    waterDepthWrite.dstBinding = 11;
    waterDepthWrite.pImageInfo = &waterColorInfo;
    vkUpdateDescriptorSets(device_, 1, &waterDepthWrite, 0, nullptr);
    const VkDescriptorBufferInfo waterViewInfo{waterViewUniforms_.handle, 0, sizeof(render_detail::WaterViewUniforms)};
    VkWriteDescriptorSet waterViewWrite{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    waterViewWrite.dstSet = cloudSet_;
    waterViewWrite.dstBinding = 12;
    waterViewWrite.descriptorCount = 1;
    waterViewWrite.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    waterViewWrite.pBufferInfo = &waterViewInfo;
    vkUpdateDescriptorSets(device_, 1, &waterViewWrite, 0, nullptr);
    const VkDescriptorImageInfo reflectionInfo{postSampler_, waterReflectionColor_.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    waterDepthWrite.dstBinding = 13;
    waterDepthWrite.pImageInfo = &reflectionInfo;
    vkUpdateDescriptorSets(device_, 1, &waterDepthWrite, 0, nullptr);

    const VkDescriptorSetLayoutBinding bindings[] = {
        {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {3, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
    };
    VkDescriptorSetLayoutCreateInfo setInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    setInfo.bindingCount = 4;
    setInfo.pBindings = bindings;
    check(vkCreateDescriptorSetLayout(device_, &setInfo, nullptr, &postSetLayout_), "Create post set layout");
    VkPushConstantRange pushRange{VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(PostPush)};
    VkPipelineLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    layoutInfo.setLayoutCount = 1;
    layoutInfo.pSetLayouts = &postSetLayout_;
    layoutInfo.pushConstantRangeCount = 1;
    layoutInfo.pPushConstantRanges = &pushRange;
    check(vkCreatePipelineLayout(device_, &layoutInfo, nullptr, &postLayout_), "Create post pipeline layout");
    const VkDescriptorPoolSize poolSizes[] = {
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 3},
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1},
    };
    VkDescriptorPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    poolInfo.maxSets = 1;
    poolInfo.poolSizeCount = 2;
    poolInfo.pPoolSizes = poolSizes;
    check(vkCreateDescriptorPool(device_, &poolInfo, nullptr, &postPool_), "Create post descriptor pool");
    VkDescriptorSetAllocateInfo alloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    alloc.descriptorPool = postPool_;
    alloc.descriptorSetCount = 1;
    alloc.pSetLayouts = &postSetLayout_;
    check(vkAllocateDescriptorSets(device_, &alloc, &postSet_), "Allocate post descriptor set");

    const char* base = SDL_GetBasePath();
    if (!base) throw std::runtime_error(SDL_GetError());
    const auto shaderPath = std::filesystem::path(base) / "shaders";
    const ShaderModule postVertex(device_, shaderPath / "post.vert.spv");
    const ShaderModule postFragment(device_, shaderPath / "post.frag.spv");
    const ShaderModule lumFragment(device_, shaderPath / "loglum.frag.spv");
    auto makeStage = [](VkShaderStageFlagBits stage, VkShaderModule module) {
        VkPipelineShaderStageCreateInfo info{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
        info.stage = stage;
        info.module = module;
        info.pName = "main";
        return info;
    };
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
    const VkDynamicState dynamicStates[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dynamic.dynamicStateCount = 2;
    dynamic.pDynamicStates = dynamicStates;
    VkPipelineColorBlendAttachmentState blendAttachments[2]{};
    blendAttachments[0].colorWriteMask = blendAttachments[1].colorWriteMask =
        VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    blend.attachmentCount = 2;
    blend.pAttachments = blendAttachments;
    const VkFormat postFormats[] = {colorFormat_, sceneFormat_};
    VkPipelineRenderingCreateInfo rendering{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    rendering.colorAttachmentCount = 2;
    rendering.pColorAttachmentFormats = postFormats;
    const VkPipelineShaderStageCreateInfo postStages[] = {
        makeStage(VK_SHADER_STAGE_VERTEX_BIT, postVertex.handle),
        makeStage(VK_SHADER_STAGE_FRAGMENT_BIT, postFragment.handle),
    };
    VkGraphicsPipelineCreateInfo pipeline{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    pipeline.pNext = &rendering;
    pipeline.stageCount = 2;
    pipeline.pStages = postStages;
    pipeline.pVertexInputState = &input;
    pipeline.pInputAssemblyState = &assembly;
    pipeline.pViewportState = &viewport;
    pipeline.pRasterizationState = &raster;
    pipeline.pMultisampleState = &samples;
    pipeline.pColorBlendState = &blend;
    pipeline.pDynamicState = &dynamic;
    pipeline.layout = postLayout_;
    check(vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &pipeline, nullptr, &postPipeline_), "Create post pipeline");

    VkFormat lumFormat = VK_FORMAT_R32_SFLOAT;
    rendering.colorAttachmentCount = 1;
    rendering.pColorAttachmentFormats = &lumFormat;
    blend.attachmentCount = 1;
    const VkPipelineShaderStageCreateInfo lumStages[] = {
        makeStage(VK_SHADER_STAGE_VERTEX_BIT, postVertex.handle),
        makeStage(VK_SHADER_STAGE_FRAGMENT_BIT, lumFragment.handle),
    };
    pipeline.pStages = lumStages;
    check(vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &pipeline, nullptr, &loglumPipeline_), "Create luminance pipeline");
}

void VulkanRenderer::destroyFrameTargets() {
    if (postPipeline_) vkDestroyPipeline(device_, postPipeline_, nullptr);
    postPipeline_ = VK_NULL_HANDLE;
    if (loglumPipeline_) vkDestroyPipeline(device_, loglumPipeline_, nullptr);
    loglumPipeline_ = VK_NULL_HANDLE;
    if (postLayout_) vkDestroyPipelineLayout(device_, postLayout_, nullptr);
    postLayout_ = VK_NULL_HANDLE;
    if (postPool_) vkDestroyDescriptorPool(device_, postPool_, nullptr);
    postPool_ = VK_NULL_HANDLE;
    postSet_ = VK_NULL_HANDLE;
    if (postSetLayout_) vkDestroyDescriptorSetLayout(device_, postSetLayout_, nullptr);
    postSetLayout_ = VK_NULL_HANDLE;
    if (postSampler_) vkDestroySampler(device_, postSampler_, nullptr);
    postSampler_ = VK_NULL_HANDLE;
    if (depthSampler_) vkDestroySampler(device_, depthSampler_, nullptr);
    depthSampler_ = VK_NULL_HANDLE;
    destroyImage(hdrColor_);
    destroyImage(waterSceneDepth_);
    destroyImage(waterSceneColor_);
    destroyImage(waterReflectionColor_);
    destroyImage(waterReflectionDepth_);
    waterReflectionReady_ = false;
    waterReflectionActive_ = false;
    destroyBuffer(waterViewUniforms_);
    waterSceneDepthReady_ = false;
    destroyImage(historyColor_[0]);
    destroyImage(historyColor_[1]);
    destroyImage(lumImage_);
    destroyBuffer(lumReadback_);
    destroyBuffer(postParams_);
    destroyHiZ();
    hdrReady_ = false;
    lumReady_ = false;
    lumPending_ = false;
    historyValid_ = false;
    historyWrite_ = 0;
    historyLayout_[0] = historyLayout_[1] = VK_IMAGE_LAYOUT_UNDEFINED;
}

void VulkanRenderer::renderPost(std::uint32_t swapIndex, const Camera& camera) {
    imageBarrier(commandBuffer_, hdrColor_.handle, VK_IMAGE_ASPECT_COLOR_BIT,
        VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
        VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    imageBarrier(commandBuffer_, depth_, VK_IMAGE_ASPECT_DEPTH_BIT,
        VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
        VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
        VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);

    const int writeHistory = historyWrite_;
    const int readHistory = 1 - writeHistory;
    auto transitionHistory = [&](int slot, VkImageLayout next) {
        const VkImageLayout current = historyLayout_[slot];
        if (current == next) return;
        const bool fromWrite = current == VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        const bool fromRead = current == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        imageBarrier(commandBuffer_, historyColor_[std::size_t(slot)].handle, VK_IMAGE_ASPECT_COLOR_BIT, current, next,
            fromWrite ? VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT : (fromRead ? VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT : VK_PIPELINE_STAGE_2_NONE),
            fromWrite ? VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT : (fromRead ? VK_ACCESS_2_SHADER_SAMPLED_READ_BIT : 0),
            next == VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL ? VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT : VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
            next == VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL ? VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT : VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
        historyLayout_[slot] = next;
    };
    transitionHistory(readHistory, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    transitionHistory(writeHistory, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);

    const glm::dvec3 delta = camera.position - prevCameraPosition_;
    const double orientationDot = std::abs(glm::dot(glm::normalize(camera.orientation), glm::normalize(prevCameraOrientation_)));
    const bool temporal = mask_.post && mask_.temporal && renderStage_ <= 4;
    const double nearScale = std::min(frameVP_[3][2], prevViewProjection_[3][2]);
    const double maxTravel = std::max(12.0, 16.0 * nearScale);
    const bool reuseHistory = temporal && historyValid_ && glm::length(delta) < maxTravel
        && orientationDot > glm::cos(glm::radians(15.0))
        && std::abs(camera.focalLengthMm - prevCameraFocalLengthMm_) < 0.10 * prevCameraFocalLengthMm_;
    PostParamsData params{};
    params.settings = glm::vec4(adaptedExposure_, reuseHistory ? 1.0f : 0.0f, float(renderStage_), mask_.post ? 0.0f : 1.0f);
    params.cameraDelta = reuseHistory ? glm::vec4(glm::vec3(delta), 0.0f) : glm::vec4(0.0f);
    std::memcpy(postParams_.mapped, &params, sizeof(params));
    check(vmaFlushAllocation(allocator_, postParams_.allocation, 0, sizeof(params)), "Flush post parameters");

    const VkDescriptorImageInfo images[] = {
        {postSampler_, hdrColor_.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
        {depthSampler_, depthView_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
        {postSampler_, historyColor_[std::size_t(readHistory)].view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
    };
    const VkDescriptorBufferInfo paramsInfo{postParams_.handle, 0, sizeof(PostParamsData)};
    VkWriteDescriptorSet writes[4]{};
    for (int i = 0; i < 3; ++i) {
        writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[i].dstSet = postSet_;
        writes[i].dstBinding = std::uint32_t(i);
        writes[i].descriptorCount = 1;
        writes[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[i].pImageInfo = &images[i];
    }
    writes[3].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[3].dstSet = postSet_;
    writes[3].dstBinding = 3;
    writes[3].descriptorCount = 1;
    writes[3].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    writes[3].pBufferInfo = &paramsInfo;
    vkUpdateDescriptorSets(device_, 4, writes, 0, nullptr);

    imageBarrier(commandBuffer_, lumImage_.handle, VK_IMAGE_ASPECT_COLOR_BIT,
        lumReady_ ? VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
        VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        lumReady_ ? VK_PIPELINE_STAGE_2_COPY_BIT : VK_PIPELINE_STAGE_2_NONE,
        lumReady_ ? VK_ACCESS_2_TRANSFER_READ_BIT : 0,
        VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
    VkRenderingAttachmentInfo lumColor{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    lumColor.imageView = lumImage_.view;
    lumColor.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    lumColor.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    lumColor.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingInfo lumRender{VK_STRUCTURE_TYPE_RENDERING_INFO};
    lumRender.renderArea = {{0, 0}, {kLumWidth, kLumHeight}};
    lumRender.layerCount = 1;
    lumRender.colorAttachmentCount = 1;
    lumRender.pColorAttachments = &lumColor;
    vkCmdBeginRendering(commandBuffer_, &lumRender);
    VkViewport lumViewport{0, 0, float(kLumWidth), float(kLumHeight), 0, 1};
    VkRect2D lumScissor{{0, 0}, {kLumWidth, kLumHeight}};
    vkCmdSetViewport(commandBuffer_, 0, 1, &lumViewport);
    vkCmdSetScissor(commandBuffer_, 0, 1, &lumScissor);
    vkCmdBindPipeline(commandBuffer_, VK_PIPELINE_BIND_POINT_GRAPHICS, loglumPipeline_);
    vkCmdBindDescriptorSets(commandBuffer_, VK_PIPELINE_BIND_POINT_GRAPHICS, postLayout_, 0, 1, &postSet_, 0, nullptr);
    vkCmdDraw(commandBuffer_, 3, 1, 0, 0);
    vkCmdEndRendering(commandBuffer_);
    imageBarrier(commandBuffer_, lumImage_.handle, VK_IMAGE_ASPECT_COLOR_BIT,
        VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
        VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
    VkBufferImageCopy lumCopy{};
    lumCopy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    lumCopy.imageExtent = {kLumWidth, kLumHeight, 1};
    vkCmdCopyImageToBuffer(commandBuffer_, lumImage_.handle, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, lumReadback_.handle, 1, &lumCopy);
    VkMemoryBarrier2 host{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
    host.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
    host.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    host.dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT;
    host.dstAccessMask = VK_ACCESS_2_HOST_READ_BIT;
    VkDependencyInfo hostDependency{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    hostDependency.memoryBarrierCount = 1;
    hostDependency.pMemoryBarriers = &host;
    vkCmdPipelineBarrier2(commandBuffer_, &hostDependency);
    lumReady_ = true;
    lumPending_ = true;

    VkRenderingAttachmentInfo outputs[2]{};
    outputs[0].sType = outputs[1].sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    outputs[0].imageView = imageViews_[swapIndex];
    outputs[0].imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    outputs[0].loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    outputs[0].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    outputs[1].imageView = historyColor_[std::size_t(writeHistory)].view;
    outputs[1].imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    outputs[1].loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    outputs[1].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingInfo postRender{VK_STRUCTURE_TYPE_RENDERING_INFO};
    postRender.renderArea = {{0, 0}, extent_};
    postRender.layerCount = 1;
    postRender.colorAttachmentCount = 2;
    postRender.pColorAttachments = outputs;
    vkCmdBeginRendering(commandBuffer_, &postRender);
    VkViewport viewport{0, 0, float(extent_.width), float(extent_.height), 0, 1};
    VkRect2D scissor{{0, 0}, extent_};
    vkCmdSetViewport(commandBuffer_, 0, 1, &viewport);
    vkCmdSetScissor(commandBuffer_, 0, 1, &scissor);
    vkCmdBindPipeline(commandBuffer_, VK_PIPELINE_BIND_POINT_GRAPHICS, postPipeline_);
    vkCmdBindDescriptorSets(commandBuffer_, VK_PIPELINE_BIND_POINT_GRAPHICS, postLayout_, 0, 1, &postSet_, 0, nullptr);
    const auto withoutJitter = [](const glm::mat4& viewProjection) {
        auto rows = glm::transpose(viewProjection);
        const glm::vec4 forward = rows[3];
        rows[0] -= forward * glm::dot(rows[0], forward);
        rows[1] -= forward * glm::dot(rows[1], forward);
        return glm::transpose(rows);
    };
    PostPush postPush{glm::inverse(withoutJitter(frameVP_)), withoutJitter(prevViewProjection_)};
    vkCmdPushConstants(commandBuffer_, postLayout_, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(postPush), &postPush);
    vkCmdDraw(commandBuffer_, 3, 1, 0, 0);
    vkCmdEndRendering(commandBuffer_);

    historyValid_ = temporal;
    historyWrite_ = readHistory;
    prevCameraPosition_ = camera.position;
    prevCameraOrientation_ = camera.orientation;
    prevCameraFocalLengthMm_ = camera.focalLengthMm;
    prevViewProjection_ = frameVP_;
}

}
