#include "render/VulkanRenderer.h"
#include "render/VulkanSupport.h"
#include <SDL3/SDL.h>
#include <spdlog/spdlog.h>
#include <array>
#include <cstring>
#include <stdexcept>
#include <set>
#include <utility>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <chrono>

namespace fits {

using render_detail::check;
using render_detail::ShaderModule;

void VulkanRenderer::queueTerrain(std::shared_ptr<const TerrainSnapshot> terrain) {
    const TerrainAcceptance a = terrainAcceptance(terrain.get());
    if (!a.accepted) {
        spdlog::warn("queueTerrain REJECTED: {} | incoming chunks={} | pending={} queued={} | stats rev={} active={} resident={}",
            a.reason, terrain ? terrain->chunks.size() : 0,
            pendingTerrain_ ? "yes" : "no", queuedTerrain_ ? "yes" : "no",
            terrainStats_.revision, terrainStats_.activeChunks, terrainStats_.residentChunks);
        return;
    }
    spdlog::info("queueTerrain ACCEPTED: snapshot rev={} chunks={} (stats rev={} active={} resident={})",
        terrain->revision, terrain->chunks.size(),
        terrainStats_.revision, terrainStats_.activeChunks, terrainStats_.residentChunks);
    queuedTerrain_ = std::move(terrain);
}

VulkanRenderer::TerrainDiagnosticState VulkanRenderer::terrainDiagnosticState(std::size_t uploadBudget) const {
    TerrainDiagnosticState s;
    s.statsRevision = terrainStats_.revision;
    s.activeChunks = terrainStats_.activeChunks;
    s.residentChunks = terrainStats_.residentChunks;
    s.hasPending = pendingTerrain_ != nullptr;
    if (pendingTerrain_) { s.pendingRevision = pendingTerrain_->revision; s.pendingChunks = pendingTerrain_->chunks.size(); }
    s.hasQueued = queuedTerrain_ != nullptr;
    if (queuedTerrain_) { s.queuedRevision = queuedTerrain_->revision; s.queuedChunks = queuedTerrain_->chunks.size(); }
    s.uploadBudget = uploadBudget;
    s.pbrOn = pbrTerrain();
    s.detailedPipelineSet = detailedPipeline_ != VK_NULL_HANDLE;
    return s;
}

void VulkanRenderer::uploadTerrain(std::size_t budget) {
    terrainStats_.uploadedThisFrame = 0;
    terrainStats_.uploadedBytesThisFrame = 0;
    if (!pendingTerrain_ && queuedTerrain_) {
        pendingTerrain_ = std::exchange(queuedTerrain_, {});
        uploadCursor_ = 0;
        spdlog::info("uploadTerrain: promoted queued rev={} chunks={} -> pending (budget={})",
            pendingTerrain_->revision, pendingTerrain_->chunks.size(), budget);
    }
    if (!pendingTerrain_) {
        spdlog::info("uploadTerrain: nothing pending (queued={}) -> no-op | stats rev={} active={} resident={}",
            queuedTerrain_ ? "yes" : "no", terrainStats_.revision, terrainStats_.activeChunks, terrainStats_.residentChunks);
        return;
    }
    while (uploadCursor_ < pendingTerrain_->chunks.size()) {
        const auto& source = *pendingTerrain_->chunks[uploadCursor_];
        if (!terrainChunks_.contains(source.key)) {
            if (terrainStats_.uploadedThisFrame >= budget) {
                spdlog::warn("uploadTerrain BREAK: uploadedThisFrame={} >= budget={} at chunk {}/{}",
                    terrainStats_.uploadedThisFrame, budget, uploadCursor_, pendingTerrain_->chunks.size());
                break;
            }
            const auto vertexBytes = source.vertices.size() * sizeof(TerrainVertex);
            const auto indexBytes = source.indices.size() * sizeof(std::uint32_t);
            if (terrainStats_.uploadedThisFrame > 0 && terrainStats_.uploadedBytesThisFrame + vertexBytes + indexBytes > 2 * 1024 * 1024) {
                spdlog::warn("uploadTerrain BREAK: 2MiB byte budget at chunk {}/{}", uploadCursor_, pendingTerrain_->chunks.size());
                break;
            }
            auto& chunk = terrainChunks_.try_emplace(source.key).first->second;
            chunk.vertices = createBuffer(vertexBytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
            chunk.indices = createBuffer(indexBytes, VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
            std::memcpy(chunk.vertices.mapped, source.vertices.data(), vertexBytes);
            std::memcpy(chunk.indices.mapped, source.indices.data(), indexBytes);
            check(vmaFlushAllocation(allocator_, chunk.vertices.allocation, 0, VK_WHOLE_SIZE), "Flush terrain vertices");
            check(vmaFlushAllocation(allocator_, chunk.indices.allocation, 0, VK_WHOLE_SIZE), "Flush terrain indices");
            chunk.origin = source.origin;
            glm::vec3 boundsMin(1.0e30f);
            glm::vec3 boundsMax(-1.0e30f);
            for (const auto& vertex : source.vertices) {
                boundsMin = glm::min(boundsMin, vertex.position);
                boundsMax = glm::max(boundsMax, vertex.position);
            }
            chunk.boundsCenter = (boundsMin + boundsMax) * 0.5f;
            chunk.boundsRadius = glm::length(boundsMax - boundsMin) * 0.5f;
            chunk.indexCount = std::uint32_t(source.indices.size());
            chunk.bytes = vertexBytes + indexBytes;
            terrainStats_.bytes += chunk.bytes;
            terrainStats_.uploadedBytesThisFrame += chunk.bytes;
            ++terrainStats_.uploadedThisFrame;
        }
        ++uploadCursor_;
    }
    terrainStats_.pendingChunks = pendingTerrain_->chunks.size() - uploadCursor_;
    if (uploadCursor_ == pendingTerrain_->chunks.size()) {
        activeTerrain_.clear();
        terrainStats_.triangles = 0;
        terrainStats_.volumeChunks = 0;
        for (const auto& chunk : pendingTerrain_->chunks) {
            activeTerrain_.push_back(chunk->key);
            terrainStats_.triangles += chunk->indices.size() / 3;
            terrainStats_.volumeChunks += chunk->key.volume;
        }
        const std::set<ChunkKey> retained(activeTerrain_.begin(), activeTerrain_.end());
        for (auto it = terrainChunks_.begin(); it != terrainChunks_.end();) {
            if (retained.contains(it->first)) { ++it; continue; }
            terrainStats_.bytes -= it->second.bytes;
            destroyBuffer(it->second.vertices);
            destroyBuffer(it->second.indices);
            it = terrainChunks_.erase(it);
        }
        terrainStats_.revision = pendingTerrain_->revision;
        terrainStats_.maxLevel = pendingTerrain_->maxLevel;
        terrainStats_.activeChunks = activeTerrain_.size();
        spdlog::info("Terrain #{}: {} chunks, LOD {}, {} triangles, CPU {:.1f} ms ({} new / {} cached)",
            terrainStats_.revision, terrainStats_.activeChunks, terrainStats_.maxLevel, terrainStats_.triangles,
            pendingTerrain_->buildMilliseconds, pendingTerrain_->generated, pendingTerrain_->reused);
        uploadFoliage(pendingTerrain_->foliage);
        uploadRocks(pendingTerrain_->rocks);
        pendingTerrain_.reset();
    }
    terrainStats_.residentChunks = terrainChunks_.size();
}

void VulkanRenderer::createPipeline(bool foliage, bool softCompanion, bool rocks, bool wire, bool orbit, bool detailed) {
    const char* base = SDL_GetBasePath();
    if (!base) throw std::runtime_error(SDL_GetError());
    const auto shaderPath = std::filesystem::path(base) / "shaders";
    const ShaderModule vertex(device_, shaderPath / (foliage ? "foliage.vert.spv" : rocks ? "rock.vert.spv" : "planet.vert.spv"));
    const char* fragmentName = foliage ? "foliage.frag.spv" : softCompanion ? "companion.frag.spv"
        : rocks ? "rock.frag.spv"
        : detailed ? (const char*)(std::getenv("FITS_PBR_FRAG") ? std::getenv("FITS_PBR_FRAG")
            : detailedFragmentName())
        : orbit ? "planet-orbit.frag.spv" : "planet.frag.spv";
    spdlog::info("Pipeline fragment SPIR-V: {} (detailed={})", fragmentName, detailed ? "true" : "false");
    const ShaderModule fragment(device_, shaderPath / fragmentName);
    std::array<VkPipelineShaderStageCreateInfo, 2> stages{};
    for (auto& stage : stages) { stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO; stage.pName = "main"; }
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vertex.handle;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fragment.handle;
    const VkVertexInputBindingDescription terrainBinding{0, sizeof(TerrainVertex), VK_VERTEX_INPUT_RATE_VERTEX};
    const VkVertexInputBindingDescription rockBinding{0, sizeof(RockVertex), VK_VERTEX_INPUT_RATE_VERTEX};
    const std::array<VkVertexInputAttributeDescription, 5> rockAttributes{{
        {0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(RockVertex, position)},
        {1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(RockVertex, normal)},
        {2, 0, VK_FORMAT_R32_SFLOAT, offsetof(RockVertex, elevation)},
        {3, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(RockVertex, bedrock)},
        {4, 0, VK_FORMAT_R32_SFLOAT, offsetof(RockVertex, wetness)}}};
    const std::array<VkVertexInputBindingDescription, 2> foliageBindings{{
        {0, sizeof(TreeVertex), VK_VERTEX_INPUT_RATE_VERTEX},
        {1, sizeof(FoliageInstance), VK_VERTEX_INPUT_RATE_INSTANCE}}};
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
    const std::array<VkVertexInputAttributeDescription, 7> foliageAttributes{{
        {0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(TreeVertex, position)},
        {1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(TreeVertex, normal)},
        {2, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(TreeVertex, uv)},
        {3, 0, VK_FORMAT_R32_SFLOAT, offsetof(TreeVertex, part)},
        {4, 1, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(FoliageInstance, positionScale)},
        {5, 1, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(FoliageInstance, orientation)},
        {6, 1, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(FoliageInstance, params)}}};
    VkPipelineVertexInputStateCreateInfo input{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    if (foliage) {
        input.vertexBindingDescriptionCount = std::uint32_t(foliageBindings.size());
        input.pVertexBindingDescriptions = foliageBindings.data();
        input.vertexAttributeDescriptionCount = std::uint32_t(foliageAttributes.size());
        input.pVertexAttributeDescriptions = foliageAttributes.data();
    } else if (rocks) {
        input.vertexBindingDescriptionCount = 1;
        input.pVertexBindingDescriptions = &rockBinding;
        input.vertexAttributeDescriptionCount = std::uint32_t(rockAttributes.size());
        input.pVertexAttributeDescriptions = rockAttributes.data();
    } else {
        input.vertexBindingDescriptionCount = 1;
        input.pVertexBindingDescriptions = &terrainBinding;
        input.vertexAttributeDescriptionCount = std::uint32_t(terrainAttributes.size());
        input.pVertexAttributeDescriptions = terrainAttributes.data();
    }
    VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    viewport.viewportCount = 1;
    viewport.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    raster.polygonMode = wire ? VK_POLYGON_MODE_LINE : VK_POLYGON_MODE_FILL;
    raster.cullMode = foliage ? VK_CULL_MODE_NONE : VK_CULL_MODE_BACK_BIT;
    raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    raster.lineWidth = 1;
    VkPipelineMultisampleStateCreateInfo samples{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    samples.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineDepthStencilStateCreateInfo depth{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    depth.depthTestEnable = VK_TRUE;
    depth.depthWriteEnable = softCompanion ? VK_FALSE : VK_TRUE;
    depth.depthCompareOp = VK_COMPARE_OP_GREATER_OR_EQUAL;
    VkPipelineColorBlendAttachmentState blendAttachment{};
    blendAttachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    if (softCompanion) {
        blendAttachment.blendEnable = VK_TRUE;
        blendAttachment.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
        blendAttachment.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        blendAttachment.colorBlendOp = VK_BLEND_OP_ADD;
        blendAttachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        blendAttachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        blendAttachment.alphaBlendOp = VK_BLEND_OP_ADD;
    }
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
    pipeline.layout = foliage ? foliagePipelineLayout_ : pipelineLayout_;
    VkPipeline* target = wire ? &wirePipeline_ : foliage ? &foliagePipeline_ : rocks ? &rockPipeline_
        : softCompanion ? &companionPipeline_ : detailed ? &detailedPipeline_ : orbit ? &orbitPipeline_ : &pipeline_;
    const char* label = foliage ? "foliage" : softCompanion ? "companion" : rocks ? "rock"
        : wire ? "wireframe" : detailed ? "terrain PBR" : orbit ? "orbit" : "terrain";
    const auto pipelineStart = std::chrono::steady_clock::now();
    spdlog::info("Creating {} graphics pipeline", label);
    const std::string errorLabel = std::string("Create ") + label + " pipeline";
    check(vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &pipeline, nullptr, target), errorLabel.c_str());
    const auto pipelineMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - pipelineStart).count();
    spdlog::info("Created {} graphics pipeline in {:.1f} ms", label, pipelineMs);
}

void VulkanRenderer::ensureDetailedPipeline() {
    if (!pbrTerrainEnabled_ || detailedPipeline_ || detailedPipelineFailed_) return;
    try {
        createPipeline(false, false, false, false, false, true);
        spdlog::info("PBR surface pipeline ready (lazy)");
    } catch (const std::exception& error) {
        detailedPipelineFailed_ = true;
        spdlog::warn("PBR surface pipeline unavailable, falling back to compact terrain shader: {}", error.what());
    }
}

}
