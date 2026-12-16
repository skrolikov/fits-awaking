#include "render/VulkanRenderer.h"
#include "render/ShaderTypes.h"
#include "render/VulkanSupport.h"
#include <SDL3/SDL.h>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/ext/matrix_clip_space.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <stdexcept>
#include <cstddef>
#include <cstdint>

namespace fits {

using render_detail::PushConstants;
using render_detail::FoliagePushConstants;
using render_detail::kLocalLights;
using render_detail::kLocalShadowSize;
using render_detail::kLocalFaces;
using render_detail::kLocalLayers;
using render_detail::kLocalRadius;
using render_detail::CharacterPushConstants;
using render_detail::check;
using render_detail::ShaderModule;
using render_detail::imageBarrier;

void VulkanRenderer::createShadowPipelines() {
    const char* base = SDL_GetBasePath();
    if (!base) throw std::runtime_error(SDL_GetError());
    const auto shaderPath = std::filesystem::path(base) / "shaders";
    const ShaderModule terrainVert(device_, shaderPath / "planet.vert.spv");
    const ShaderModule rockVert(device_, shaderPath / "rock.vert.spv");
    const ShaderModule foliageVert(device_, shaderPath / "foliage.vert.spv");
    const ShaderModule foliageFragment(device_, shaderPath / "foliage-shadow.frag.spv");
    const ShaderModule charVert(device_, shaderPath / "character.vert.spv");

    const VkVertexInputBindingDescription terrainBinding{0, sizeof(TerrainVertex), VK_VERTEX_INPUT_RATE_VERTEX};
    const std::array<VkVertexInputAttributeDescription, 14> terrainAttributes{{
        {0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(TerrainVertex, position)},
        {1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(TerrainVertex, normal)},
        {2, 0, VK_FORMAT_R32_SFLOAT, offsetof(TerrainVertex, elevation)},
        {3, 0, VK_FORMAT_R32_SFLOAT, offsetof(TerrainVertex, cavity)},
        {4, 0, VK_FORMAT_R32_SFLOAT, offsetof(TerrainVertex, biomePrimary)},
        {5, 0, VK_FORMAT_R32_SFLOAT, offsetof(TerrainVertex, biomeSecondary)},
        {6, 0, VK_FORMAT_R32_SFLOAT, offsetof(TerrainVertex, biomeShare)},
        {7, 0, VK_FORMAT_R32_SFLOAT, offsetof(TerrainVertex, biomeHollow)},
        {8, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(TerrainVertex, geology)},
        {9, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(TerrainVertex, climate)},
        {10, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(TerrainVertex, erosion)},
        {11, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(TerrainVertex, morphology)},
        {12, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(TerrainVertex, bedrock)},
        {13, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(TerrainVertex, biomeEnvironment)}}};
    VkPipelineVertexInputStateCreateInfo terrainInput{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    terrainInput.vertexBindingDescriptionCount = 1;
    terrainInput.pVertexBindingDescriptions = &terrainBinding;
    terrainInput.vertexAttributeDescriptionCount = std::uint32_t(terrainAttributes.size());
    terrainInput.pVertexAttributeDescriptions = terrainAttributes.data();

    const std::array<VkVertexInputBindingDescription, 2> foliageBindings{{
        {0, sizeof(TreeVertex), VK_VERTEX_INPUT_RATE_VERTEX},
        {1, sizeof(FoliageInstance), VK_VERTEX_INPUT_RATE_INSTANCE}}};
    const std::array<VkVertexInputAttributeDescription, 7> foliageAttributes{{
        {0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(TreeVertex, position)},
        {1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(TreeVertex, normal)},
        {2, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(TreeVertex, uv)},
        {3, 0, VK_FORMAT_R32_SFLOAT, offsetof(TreeVertex, part)},
        {4, 1, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(FoliageInstance, positionScale)},
        {5, 1, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(FoliageInstance, orientation)},
        {6, 1, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(FoliageInstance, params)}}};
    VkPipelineVertexInputStateCreateInfo foliageInput{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    foliageInput.vertexBindingDescriptionCount = std::uint32_t(foliageBindings.size());
    foliageInput.pVertexBindingDescriptions = foliageBindings.data();
    foliageInput.vertexAttributeDescriptionCount = std::uint32_t(foliageAttributes.size());
    foliageInput.pVertexAttributeDescriptions = foliageAttributes.data();

    VkPipelineShaderStageCreateInfo terrainStage{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
    terrainStage.stage = VK_SHADER_STAGE_VERTEX_BIT;
    terrainStage.module = terrainVert.handle;
    terrainStage.pName = "main";

    VkPipelineShaderStageCreateInfo foliageStage{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
    foliageStage.stage = VK_SHADER_STAGE_VERTEX_BIT;
    foliageStage.module = foliageVert.handle;
    foliageStage.pName = "main";
    std::array<VkPipelineShaderStageCreateInfo, 2> foliageStages{foliageStage, foliageStage};
    foliageStages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    foliageStages[1].module = foliageFragment.handle;

    VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    viewport.viewportCount = 1;
    viewport.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    raster.polygonMode = VK_POLYGON_MODE_FILL;
    raster.cullMode = VK_CULL_MODE_BACK_BIT;
    raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    raster.depthBiasEnable = VK_TRUE;
    raster.depthBiasConstantFactor = 1.75f;
    raster.depthBiasSlopeFactor = 2.2f;
    raster.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo samples{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    samples.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineDepthStencilStateCreateInfo depth{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    depth.depthTestEnable = VK_TRUE;
    depth.depthWriteEnable = VK_TRUE;
    depth.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
    VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    const VkDynamicState dynamicStates[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dynamic.dynamicStateCount = 2;
    dynamic.pDynamicStates = dynamicStates;
    VkPipelineRenderingCreateInfo rendering{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    rendering.depthAttachmentFormat = VK_FORMAT_D32_SFLOAT;

    VkGraphicsPipelineCreateInfo pipeline{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    pipeline.pNext = &rendering;
    pipeline.stageCount = 1;
    pipeline.pStages = &terrainStage;
    pipeline.pVertexInputState = &terrainInput;
    pipeline.pInputAssemblyState = &assembly;
    pipeline.pViewportState = &viewport;
    pipeline.pRasterizationState = &raster;
    pipeline.pMultisampleState = &samples;
    pipeline.pDepthStencilState = &depth;
    pipeline.pColorBlendState = &blend;
    pipeline.pDynamicState = &dynamic;
    pipeline.layout = pipelineLayout_;
    check(vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &pipeline, nullptr, &shadowTerrainPipeline_), "Create shadow terrain pipeline");

    const VkVertexInputBindingDescription rockBinding{0, sizeof(RockVertex), VK_VERTEX_INPUT_RATE_VERTEX};
    const std::array<VkVertexInputAttributeDescription, 5> rockAttributes{{
        {0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(RockVertex, position)},
        {1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(RockVertex, normal)},
        {2, 0, VK_FORMAT_R32_SFLOAT, offsetof(RockVertex, elevation)},
        {3, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(RockVertex, bedrock)},
        {4, 0, VK_FORMAT_R32_SFLOAT, offsetof(RockVertex, wetness)}}};
    auto rockInput = terrainInput;
    rockInput.pVertexBindingDescriptions = &rockBinding;
    rockInput.vertexAttributeDescriptionCount = std::uint32_t(rockAttributes.size());
    rockInput.pVertexAttributeDescriptions = rockAttributes.data();
    auto rockStage = terrainStage;
    rockStage.module = rockVert.handle;
    pipeline.pStages = &rockStage;
    pipeline.pVertexInputState = &rockInput;
    check(vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &pipeline, nullptr, &shadowRockPipeline_), "Create shadow rock pipeline");

    raster.cullMode = VK_CULL_MODE_NONE;
    raster.depthBiasConstantFactor = 1.4f;
    raster.depthBiasSlopeFactor = 1.85f;
    pipeline.stageCount = std::uint32_t(foliageStages.size());
    pipeline.pStages = foliageStages.data();
    pipeline.pVertexInputState = &foliageInput;
    pipeline.layout = foliagePipelineLayout_;
    check(vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &pipeline, nullptr, &shadowFoliagePipeline_), "Create shadow foliage pipeline");

    const VkVertexInputBindingDescription charBinding{0, sizeof(SkinnedVertex), VK_VERTEX_INPUT_RATE_VERTEX};
    const std::array<VkVertexInputAttributeDescription, 5> charAttributes{{
        {0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(SkinnedVertex, position)},
        {1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(SkinnedVertex, normal)},
        {2, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(SkinnedVertex, uv)},
        {3, 0, VK_FORMAT_R32G32B32A32_UINT, offsetof(SkinnedVertex, joints)},
        {4, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(SkinnedVertex, weights)}}};
    VkPipelineVertexInputStateCreateInfo charInput{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    charInput.vertexBindingDescriptionCount = 1;
    charInput.pVertexBindingDescriptions = &charBinding;
    charInput.vertexAttributeDescriptionCount = std::uint32_t(charAttributes.size());
    charInput.pVertexAttributeDescriptions = charAttributes.data();
    VkPipelineShaderStageCreateInfo charStage{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
    charStage.stage = VK_SHADER_STAGE_VERTEX_BIT;
    charStage.module = charVert.handle;
    charStage.pName = "main";
    raster.depthBiasEnable = VK_FALSE;
    raster.depthBiasConstantFactor = 0.0f;
    raster.depthBiasSlopeFactor = 0.0f;
    pipeline.stageCount = 1;
    pipeline.pStages = &charStage;
    pipeline.pVertexInputState = &charInput;
    pipeline.layout = characterPipelineLayout_;
    check(vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &pipeline, nullptr, &shadowCharacterPipeline_), "Create shadow character pipeline");
}

void VulkanRenderer::bindShadowMap() {
    VkDescriptorImageInfo shadowImage{shadowSampler_, shadowMap_.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet writes[2]{};
    writes[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[0].dstSet = cloudSet_;
    writes[0].dstBinding = 1;
    writes[0].descriptorCount = 1;
    writes[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    writes[0].pImageInfo = &shadowImage;
    writes[1] = writes[0];
    writes[1].dstSet = foliageSet_;
    writes[1].dstBinding = 2;
    vkUpdateDescriptorSets(device_, 2, writes, 0, nullptr);
}

void VulkanRenderer::recreateShadowMap() {
    for (auto& view : shadowLayerViews_) {
        if (view) vkDestroyImageView(device_, view, nullptr);
        view = VK_NULL_HANDLE;
    }
    destroyImage(shadowMap_);
    shadowInitialized_ = false;
    VkImageCreateInfo shadowInfo{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    shadowInfo.imageType = VK_IMAGE_TYPE_2D;
    shadowInfo.format = VK_FORMAT_D32_SFLOAT;
    shadowInfo.extent = {shadowMapSize_, shadowMapSize_, 1};
    shadowInfo.mipLevels = 1;
    shadowInfo.arrayLayers = 3;
    shadowInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    shadowInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    shadowInfo.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    VmaAllocationCreateInfo allocation{};
    allocation.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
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
    bindShadowMap();
}

void VulkanRenderer::renderShadowPass(const Camera& camera, const PlanetConfig& config, const CelestialState& celestial) {
    constexpr double maxAnchorShift = 8.0;
    const glm::dvec3 anchorDelta = camera.position - shadowAnchor_;
    const double cameraShift = glm::length(anchorDelta);
    bool characterMoved = false;
    if (character_ && !camera.onMoon) {
        const float characterDist = glm::length(cameraRelative(character_->worldOrigin(), camera.position));
        if (characterDist < 80.0f) {
            characterMoved = glm::length(character_->worldOrigin() - lastShadowCharacterPos_) > 0.35
                || std::abs(character_->headingRadians() - lastShadowHeading_) > 0.08f;
        }
    }
    const bool needsRebuild = mask_.forceSunShadows || !shadowInitialized_
        || cameraShift > maxAnchorShift
        || characterMoved
        || glm::length(glm::vec3(celestial.sunDirection) - lastShadowSunDirection_) > 1e-5f
        || terrainStats_.revision != lastShadowTerrainRev_;
    if (!needsRebuild) return;

    shadowAnchor_ = camera.position;
    lastShadowSolarHours_ = solarHours();
    lastShadowSunDirection_ = glm::vec3(celestial.sunDirection);
    lastShadowTerrainRev_ = terrainStats_.revision;
    if (character_) {
        lastShadowCharacterPos_ = character_->worldOrigin();
        lastShadowHeading_ = character_->headingRadians();
    }
    const glm::dvec3 sunDir = glm::normalize(glm::dvec3(celestial.sunDirection));
    const glm::dvec3 sunUp = std::abs(sunDir.y) < 0.95 ? glm::dvec3(0, 1, 0) : glm::dvec3(1, 0, 0);
    const glm::dmat4 lightView = glm::lookAtRH(glm::dvec3(0.0), -sunDir, sunUp);
    const glm::dvec2 lightShift = glm::dvec2(glm::dmat3(lightView) * (shadowInitialized_ ? anchorDelta : shadowAnchor_));
    for (std::size_t cascade = 0; cascade < cachedCascadeVP_.size(); ++cascade) {
        const double radius = (cascadeRadius_[cascade] + maxAnchorShift) / 0.975;
        const double texel = 2.0 * radius / double(shadowMapSize_);
        glm::dvec2 offset = lightShift;
        if (shadowInitialized_) {
            offset += glm::dvec2(cachedCascadeVP_[cascade][3]) * glm::dvec2(radius, -radius);
        }
        offset -= glm::round(offset / texel) * texel;
        const double halfReach = radius * 1.65;
        glm::dmat4 proj = glm::orthoRH_ZO(-radius, radius, -radius, radius, -halfReach, halfReach + 80.0);
        proj[1][1] *= -1.0;
        proj[3][0] = offset.x / radius;
        proj[3][1] = -offset.y / radius;
        cachedCascadeVP_[cascade] = glm::mat4(proj * lightView);
    }

    imageBarrier(commandBuffer_, shadowMap_.handle, VK_IMAGE_ASPECT_DEPTH_BIT,
        shadowInitialized_ ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
        VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
        shadowInitialized_ ? (VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT) : VK_PIPELINE_STAGE_2_NONE,
        shadowInitialized_ ? VK_ACCESS_2_SHADER_SAMPLED_READ_BIT : 0,
        VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
        VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, 3);

    const double earthClearance = std::abs(glm::length(shadowAnchor_) - glm::length(surfacePosition(shadowAnchor_, config)));
    const double moonClearance = std::abs(glm::length(shadowAnchor_ - celestial.moonPosition) - celestial.moonRadius);
    for (int cascade = 0; cascade < 3; ++cascade) {
    const glm::mat4& shadowVP = cachedCascadeVP_[std::size_t(cascade)];
    VkRenderingAttachmentInfo depth{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    depth.imageView = shadowLayerViews_[std::size_t(cascade)];
    depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    depth.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    depth.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    depth.clearValue.depthStencil = {1.0f, 0};
    VkRenderingInfo render{VK_STRUCTURE_TYPE_RENDERING_INFO};
    render.renderArea = {{0, 0}, {shadowMapSize_, shadowMapSize_}};
    render.layerCount = 1;
    render.pDepthAttachment = &depth;
    vkCmdBeginRendering(commandBuffer_, &render);

    if (cascade < shadowCascades_ && (earthClearance < 1400.0 || moonClearance < 1400.0) && shadowTerrainPipeline_) {
        VkViewport viewport{0, 0, float(shadowMapSize_), float(shadowMapSize_), 0, 1};
        VkRect2D scissor{{0, 0}, {shadowMapSize_, shadowMapSize_}};
        vkCmdSetViewport(commandBuffer_, 0, 1, &viewport);
        vkCmdSetScissor(commandBuffer_, 0, 1, &scissor);
        vkCmdBindPipeline(commandBuffer_, VK_PIPELINE_BIND_POINT_GRAPHICS, shadowTerrainPipeline_);
        VkDeviceSize offset = 0;
        PushConstants push{};
        push.viewProjection = shadowVP;
        push.sunDirection = glm::vec4(glm::vec3(celestial.sunDirection), float(solarHours()));
        if (mask_.terrain && earthClearance < 1400.0) {
            const ViewFrustum lightFrustum(shadowVP);
            for (const auto key : activeTerrain_) {
                const auto& chunk = terrainChunks_.at(key);
                const auto rel = cameraRelative(chunk.origin, shadowAnchor_);
                if (!lightFrustum.containsSphere(rel + chunk.boundsCenter, chunk.boundsRadius)) continue;
                vkCmdBindVertexBuffers(commandBuffer_, 0, 1, &chunk.vertices.handle, &offset);
                vkCmdBindIndexBuffer(commandBuffer_, chunk.indices.handle, 0, VK_INDEX_TYPE_UINT32);
                push.patchRelative = glm::vec4(rel, 0.0f);
                push.patchDirection = glm::vec4(glm::vec3(chunk.origin / config.radius), float(config.radius));
                vkCmdPushConstants(commandBuffer_, pipelineLayout_, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(push), &push);
                vkCmdDrawIndexed(commandBuffer_, chunk.indexCount, 1, 0, 0, 0);
            }
        }
        if (earthClearance < 1400.0) drawRocks(camera, config, &shadowVP, true);
        if (mask_.trees && cascade < 2 && graphics_.foliageCastsShadows() && earthClearance < 900.0 && foliage_ && foliageInstances_.handle && shadowFoliagePipeline_ && treeLibrary_.loaded()) {
            constexpr int shadowLod = 3;
            constexpr std::uint32_t maxKeys = TreeLibrary::kSpecies * TreeLibrary::kVariants;
            std::array<std::uint32_t, maxKeys> counts{};
            shadowFoliage_.clear();
            const glm::vec3 originRel = cameraRelative(foliage_->origin, shadowAnchor_);
            for (const auto& batch : foliage_->batches) {
                if (batch.grass) continue;
                const auto center = originRel + batch.center;
                if (glm::length(center) - batch.radius > 175.0f) continue;
                const std::uint32_t key = std::uint32_t(batch.species) * TreeLibrary::kVariants + batch.variant;
                counts[key] += batch.count;
                shadowFoliage_.push_back({batch.first, batch.count, key});
            }
            std::array<std::uint32_t, maxKeys> cursor{};
            std::uint32_t total = 0;
            for (std::uint32_t k = 0; k < maxKeys; ++k) { cursor[k] = total; total += counts[k]; }
            if (total > 0) {
                shadowScratch_.resize(total);
                auto write = cursor;
                for (const auto& range : shadowFoliage_) {
                    std::memcpy(shadowScratch_.data() + write[range.key], foliage_->instances.data() + range.first, range.count * sizeof(FoliageInstance));
                    write[range.key] += range.count;
                }
                const auto bytes = VkDeviceSize(total) * sizeof(FoliageInstance);
                if (bytes > shadowDrawCapacity_) {
                    const auto cap = std::max(bytes, shadowDrawCapacity_ * 2);
                    auto buf = createBuffer(cap, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
                    destroyBuffer(shadowDrawInstances_);
                    shadowDrawInstances_ = buf;
                    shadowDrawCapacity_ = cap;
                }
                std::memcpy(shadowDrawInstances_.mapped, shadowScratch_.data(), bytes);
                check(vmaFlushAllocation(allocator_, shadowDrawInstances_.allocation, 0, bytes), "Flush shadow foliage");
                vkCmdBindPipeline(commandBuffer_, VK_PIPELINE_BIND_POINT_GRAPHICS, shadowFoliagePipeline_);
                vkCmdBindDescriptorSets(commandBuffer_, VK_PIPELINE_BIND_POINT_GRAPHICS, foliagePipelineLayout_, 0, 1, &foliageSet_, 0, nullptr);
                const VkBuffer buffers[]{treeVertices_.handle, shadowDrawInstances_.handle};
                const VkDeviceSize offsets[]{0, 0};
                vkCmdBindVertexBuffers(commandBuffer_, 0, 2, buffers, offsets);
                vkCmdBindIndexBuffer(commandBuffer_, treeIndices_.handle, 0, VK_INDEX_TYPE_UINT32);
                FoliagePushConstants fPush{};
                fPush.viewProjection = shadowVP;
                fPush.originRelative = glm::vec4(originRel, 0.0f);
                fPush.parameters = {0, float(double(SDL_GetTicks()) / 1000.0), 1.0f, 0};
                fPush.limits = glm::vec4(glm::vec3(celestial.sunDirection), float(solarHours()));
                vkCmdPushConstants(commandBuffer_, foliagePipelineLayout_, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(fPush), &fPush);
                for (std::uint32_t k = 0; k < maxKeys; ++k) {
                    if (!counts[k]) continue;
                    const int variant = int(k % TreeLibrary::kVariants);
                    const int species = int(k / TreeLibrary::kVariants);
                    const auto& mesh = treeLibrary_.mesh(species, variant, shadowLod);
                    if (!mesh.indexCount) continue;
                    vkCmdDrawIndexed(commandBuffer_, mesh.indexCount, counts[k], mesh.indexFirst, 0, cursor[k]);
                }
            }
        }
        if (cascade < 2) drawCharacter(camera, config, true, shadowVP);
        if (cascade == 0) drawCampMeshes(shadowVP, shadowAnchor_, false);
    }
    vkCmdEndRendering(commandBuffer_);
    }
    imageBarrier(commandBuffer_, shadowMap_.handle, VK_IMAGE_ASPECT_DEPTH_BIT,
        VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
        VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
        VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
        VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, 3);
    shadowInitialized_ = true;
}

void VulkanRenderer::renderLocalShadows(const Camera& camera, const PlanetConfig& config) {
    if (camera.onMoon || !localShadow_.handle || !character_ || !campIndexCount_) return;
    float nearest = 1.0e9f;
    bool visibleLight = false;
    const ViewFrustum localFrustum(frameVP_);
    for (const auto& camp : camps_) {
        if (glm::length(camp.light) < 1.0) continue;
        const auto relative = cameraRelative(camp.light, camera.position);
        nearest = std::min(nearest, glm::length(relative));
        visibleLight = visibleLight || localFrustum.containsSphere(relative, kLocalRadius);
    }
    if (nearest > 180.0f || !visibleLight) return;

    auto transition = [&](VkImage image, VkImageLayout& layout, VkImageLayout next) {
        if (layout == next) return;
        VkPipelineStageFlags2 srcStage = VK_PIPELINE_STAGE_2_NONE;
        VkAccessFlags2 srcAccess = 0;
        if (layout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) {
            srcStage = VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
            srcAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
        } else if (layout == VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL) {
            srcStage = VK_PIPELINE_STAGE_2_COPY_BIT;
            srcAccess = VK_ACCESS_2_TRANSFER_READ_BIT;
        } else if (layout == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL) {
            srcStage = VK_PIPELINE_STAGE_2_COPY_BIT;
            srcAccess = VK_ACCESS_2_TRANSFER_WRITE_BIT;
        } else if (layout == VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL) {
            srcStage = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
            srcAccess = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        }
        VkPipelineStageFlags2 dstStage = VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
        VkAccessFlags2 dstAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
        if (next == VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL) {
            dstStage = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
            dstAccess = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        } else if (next == VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL) {
            dstStage = VK_PIPELINE_STAGE_2_COPY_BIT;
            dstAccess = VK_ACCESS_2_TRANSFER_READ_BIT;
        } else if (next == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL) {
            dstStage = VK_PIPELINE_STAGE_2_COPY_BIT;
            dstAccess = VK_ACCESS_2_TRANSFER_WRITE_BIT;
        }
        imageBarrier(commandBuffer_, image, VK_IMAGE_ASPECT_DEPTH_BIT, layout, next, srcStage, srcAccess, dstStage, dstAccess, kLocalLayers);
        layout = next;
    };

    bool terrainReady = false;
    for (const auto key : activeTerrain_) {
        if (key.tile.level < 12) continue;
        const auto& chunk = terrainChunks_.at(key);
        for (const auto& camp : camps_) {
            if (glm::length(cameraRelative(chunk.origin, camp.light)) < 140.0f) terrainReady = true;
        }
    }
    if (!localBakeValid_ && terrainReady && shadowTerrainPipeline_ && shadowCampPipeline_) {
        transition(localShadowBake_.handle, localBakeLayout_, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
        for (int light = 0; light < kLocalLights; ++light) {
            const glm::dvec3 lightWorld = camps_[light].light;
            for (int face = 0; face < kLocalFaces; ++face) {
                const int layer = light * kLocalFaces + face;
                VkRenderingAttachmentInfo depth{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
                depth.imageView = localBakeFaces_[std::size_t(layer)];
                depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
                depth.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
                depth.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
                depth.clearValue.depthStencil = {1.0f, 0};
                VkRenderingInfo rendering{VK_STRUCTURE_TYPE_RENDERING_INFO};
                rendering.renderArea = {{0, 0}, {kLocalShadowSize, kLocalShadowSize}};
                rendering.layerCount = 1;
                rendering.pDepthAttachment = &depth;
                vkCmdBeginRendering(commandBuffer_, &rendering);
                VkViewport viewport{0, 0, float(kLocalShadowSize), float(kLocalShadowSize), 0, 1};
                VkRect2D scissor{{0, 0}, {kLocalShadowSize, kLocalShadowSize}};
                vkCmdSetViewport(commandBuffer_, 0, 1, &viewport);
                vkCmdSetScissor(commandBuffer_, 0, 1, &scissor);
                const glm::mat4 faceVP = localFaceVP_[face];
                vkCmdBindPipeline(commandBuffer_, VK_PIPELINE_BIND_POINT_GRAPHICS, shadowTerrainPipeline_);
                const VkDeviceSize zero = 0;
                PushConstants push{};
                push.viewProjection = faceVP;
                push.sunDirection = glm::vec4(0, 1, 0, 0);
                for (const auto key : activeTerrain_) {
                    if (key.tile.level < 12) continue;
                    const auto& chunk = terrainChunks_.at(key);
                    const glm::vec3 rel = cameraRelative(chunk.origin, lightWorld);
                    if (glm::length(rel) > 90.0f) continue;
                    vkCmdBindVertexBuffers(commandBuffer_, 0, 1, &chunk.vertices.handle, &zero);
                    vkCmdBindIndexBuffer(commandBuffer_, chunk.indices.handle, 0, VK_INDEX_TYPE_UINT32);
                    push.patchRelative = glm::vec4(rel, 0.0f);
                    push.patchDirection = glm::vec4(glm::vec3(chunk.origin / config.radius), float(config.radius));
                    vkCmdPushConstants(commandBuffer_, pipelineLayout_, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(push), &push);
                    vkCmdDrawIndexed(commandBuffer_, chunk.indexCount, 1, 0, 0, 0);
                }
                drawCampMeshes(faceVP, lightWorld, false);
                if (foliage_ && foliageInstances_.handle && shadowFoliagePipeline_ && treeLibrary_.loaded()) {
                    vkCmdBindPipeline(commandBuffer_, VK_PIPELINE_BIND_POINT_GRAPHICS, shadowFoliagePipeline_);
                    vkCmdBindDescriptorSets(commandBuffer_, VK_PIPELINE_BIND_POINT_GRAPHICS, foliagePipelineLayout_, 0, 1, &foliageSet_, 0, nullptr);
                    const VkBuffer buffers[]{treeVertices_.handle, foliageInstances_.handle};
                    const VkDeviceSize offsets[]{0, 0};
                    vkCmdBindVertexBuffers(commandBuffer_, 0, 2, buffers, offsets);
                    vkCmdBindIndexBuffer(commandBuffer_, treeIndices_.handle, 0, VK_INDEX_TYPE_UINT32);
                    FoliagePushConstants foliagePush{};
                    foliagePush.viewProjection = faceVP;
                    foliagePush.originRelative = glm::vec4(cameraRelative(foliage_->origin, lightWorld), 0.0f);
                    foliagePush.parameters = glm::vec4(0, 0, 1, 0);
                    vkCmdPushConstants(commandBuffer_, foliagePipelineLayout_, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(foliagePush), &foliagePush);
                    for (const auto& batch : foliage_->batches) {
                        if (batch.grass) continue;
                        const glm::vec3 center = glm::vec3(foliagePush.originRelative) + batch.center;
                        if (glm::length(center) - batch.radius > 16.0f) continue;
                        const auto& mesh = treeLibrary_.mesh(batch.species, batch.variant, 3);
                        if (!mesh.indexCount || !batch.count) continue;
                        vkCmdDrawIndexed(commandBuffer_, mesh.indexCount, batch.count, mesh.indexFirst, 0, batch.first);
                    }
                }
                vkCmdEndRendering(commandBuffer_);
            }
        }
        transition(localShadowBake_.handle, localBakeLayout_, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        localBakeValid_ = true;
    }

    const bool loadCopy = localBakeValid_;
    if (loadCopy) {
        transition(localShadowBake_.handle, localBakeLayout_, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        transition(localShadow_.handle, localLiveLayout_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        VkImageCopy region{};
        region.srcSubresource = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 0, kLocalLayers};
        region.dstSubresource = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 0, kLocalLayers};
        region.extent = {kLocalShadowSize, kLocalShadowSize, 1};
        vkCmdCopyImage(commandBuffer_, localShadowBake_.handle, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, localShadow_.handle, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
    }
    transition(localShadow_.handle, localLiveLayout_, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
    const auto& gpuMesh = characterMeshes_[activeCharacterMesh_];
    if (shadowCharacterPipeline_ && gpuMesh.vertices.handle && gpuMesh.indexCount) {
        const glm::mat3 basis = character_->localToWorldRotation();
        for (int light = 0; light < kLocalLights; ++light) {
            const glm::vec3 origin = cameraRelative(character_->worldOrigin(), camps_[light].light);
            if (glm::length(origin) > 16.0f) continue;
            for (int face = 0; face < kLocalFaces; ++face) {
                VkRenderingAttachmentInfo depth{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
                depth.imageView = localFaces_[std::size_t(light * kLocalFaces + face)];
                depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
                depth.loadOp = loadCopy ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_CLEAR;
                depth.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
                depth.clearValue.depthStencil = {1.0f, 0};
                VkRenderingInfo rendering{VK_STRUCTURE_TYPE_RENDERING_INFO};
                rendering.renderArea = {{0, 0}, {kLocalShadowSize, kLocalShadowSize}};
                rendering.layerCount = 1;
                rendering.pDepthAttachment = &depth;
                vkCmdBeginRendering(commandBuffer_, &rendering);
                VkViewport viewport{0, 0, float(kLocalShadowSize), float(kLocalShadowSize), 0, 1};
                VkRect2D scissor{{0, 0}, {kLocalShadowSize, kLocalShadowSize}};
                vkCmdSetViewport(commandBuffer_, 0, 1, &viewport);
                vkCmdSetScissor(commandBuffer_, 0, 1, &scissor);
                vkCmdBindPipeline(commandBuffer_, VK_PIPELINE_BIND_POINT_GRAPHICS, shadowCharacterPipeline_);
                const VkDescriptorSet sets[]{cloudSet_, characterSet_};
                vkCmdBindDescriptorSets(commandBuffer_, VK_PIPELINE_BIND_POINT_GRAPHICS, characterPipelineLayout_, 0, 2, sets, 0, nullptr);
                const VkDeviceSize zero = 0;
                vkCmdBindVertexBuffers(commandBuffer_, 0, 1, &gpuMesh.vertices.handle, &zero);
                vkCmdBindIndexBuffer(commandBuffer_, gpuMesh.indices.handle, 0, VK_INDEX_TYPE_UINT32);
                CharacterPushConstants push{};
                push.viewProjection = localFaceVP_[face];
                push.originRelative = glm::vec4(origin, 0.0f);
                push.basisRight = glm::vec4(basis[0], 0.0f);
                push.basisUp = glm::vec4(basis[1], 0.0f);
                push.basisForward = glm::vec4(basis[2], 0.0f);
                vkCmdPushConstants(commandBuffer_, characterPipelineLayout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(push), &push);
                vkCmdDrawIndexed(commandBuffer_, gpuMesh.indexCount, 1, 0, 0, 0);
                vkCmdEndRendering(commandBuffer_);
            }
        }
    }
    transition(localShadow_.handle, localLiveLayout_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}

}
