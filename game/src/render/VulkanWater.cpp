#include "render/VulkanRenderer.h"
#include "render/ShaderTypes.h"
#include "render/VulkanSupport.h"
#include "world/WaterSurface.h"
#include "world/WorldGeneration.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <stdexcept>
#include <utility>
#include <vector>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace fits {

using render_detail::PushConstants;
using render_detail::check;
using render_detail::ShaderModule;
using render_detail::imageBarrier;

void VulkanRenderer::createWaterPipeline() {
    static_assert(sizeof(WaterVertex) == 32);
    static_assert(offsetof(WaterVertex, depth) == 12);
    static_assert(offsetof(WaterVertex, normal) == 16);
    static_assert(offsetof(WaterVertex, edge) == 28);
    const char* base = SDL_GetBasePath();
    if (!base) throw std::runtime_error(SDL_GetError());
    const auto shaderPath = std::filesystem::path(base) / "shaders";
    const ShaderModule vertex(device_, shaderPath / "water.vert.spv");
    const ShaderModule fragment(device_, shaderPath / "water.frag.spv");
    std::array<VkPipelineShaderStageCreateInfo, 2> stages{};
    for (auto& stage : stages) { stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO; stage.pName = "main"; }
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vertex.handle;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fragment.handle;
    const VkVertexInputBindingDescription binding{0, sizeof(WaterVertex), VK_VERTEX_INPUT_RATE_VERTEX};
    const std::array<VkVertexInputAttributeDescription, 4> attributes{{
        {0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(WaterVertex, position)},
        {1, 0, VK_FORMAT_R32_SFLOAT, offsetof(WaterVertex, depth)},
        {2, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(WaterVertex, normal)},
        {3, 0, VK_FORMAT_R32_SFLOAT, offsetof(WaterVertex, edge)}}};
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
    blendAttachment.blendEnable = VK_TRUE;
    blendAttachment.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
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
    pipeline.layout = pipelineLayout_;
    check(vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &pipeline, nullptr, &waterPipeline_), "Create water pipeline");
}

void VulkanRenderer::recreateWaterMap() {
    hydrology_.resize(graphics_.waterSize());
    hydroReady_ = false;
    waterMeshClock_ = -1.0;
    waterMeshDirty_ = false;
    hydroAnchor_ = {};
    waterCpu_.clear();
    waterIndicesCpu_.clear();
    waterBedCpu_.clear();
    waterGeneratedCpu_.clear();
    waterBoundaryCpu_.clear();
    waterIndexCount_ = 0;
    destroyImage(waterMap_);
    destroyBuffer(waterStaging_);
    waterLayout_ = VK_IMAGE_LAYOUT_UNDEFINED;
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
    VkDescriptorImageInfo waterDesc{waterSampler_, waterMap_.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet waterWrite{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    waterWrite.dstSet = cloudSet_;
    waterWrite.dstBinding = 8;
    waterWrite.descriptorCount = 1;
    waterWrite.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    waterWrite.pImageInfo = &waterDesc;
    vkUpdateDescriptorSets(device_, 1, &waterWrite, 0, nullptr);
}

void VulkanRenderer::updateHydrology(const Camera& camera, const PlanetConfig& config) {
    hydroCenter_ = glm::vec2(0.0f);
    if (camera.onMoon || !waterMap_.handle) {
        hydroReady_ = false;
        waterCpu_.clear();
        waterIndicesCpu_.clear();
        waterIndexCount_ = 0;
        return;
    }
    const double now = double(SDL_GetTicks()) / 1000.0;
    const double dt = hydroClock_ < 0.0 ? 0.0 : std::clamp(now - hydroClock_, 0.0, 0.1);
    hydroClock_ = now;
    const glm::dvec3 anchor = glm::normalize(camera.position);
    const glm::dvec3 pole = std::abs(anchor.y) < 0.95 ? glm::dvec3(0.0, 1.0, 0.0) : glm::dvec3(1.0, 0.0, 0.0);
    const glm::dvec3 east = glm::normalize(glm::cross(pole, anchor));
    const glm::dvec3 north = glm::normalize(glm::cross(east, anchor));
    const int size = hydrology_.size();
    const double cell = hydrology_.cellMeters();
    const bool moved = !hydroReady_ || glm::length((anchor - hydroAnchor_) * config.radius) > cell * 24.0;
    if (moved) {
        waterBedCpu_.assign(std::size_t(size * 4 + 1) * std::size_t(size * 4 + 1), std::numeric_limits<float>::quiet_NaN());
        waterGeneratedCpu_.assign(waterBedCpu_.size(), std::numeric_limits<float>::quiet_NaN());
        waterBoundaryCpu_.assign(waterBedCpu_.size(), -1.0f);
        std::vector<float> oldDepths;
        glm::dvec3 oldAnchor{};
        glm::dvec3 oldEast{};
        glm::dvec3 oldNorth{};
        if (hydroReady_) {
            oldDepths.resize(hydrology_.depths().size());
            for (int y = 0; y < size; ++y)
                for (int x = 0; x < size; ++x) oldDepths[std::size_t(y * size + x)] = hydrology_.mobileDepth(x, y);
            oldAnchor = hydroAnchor_;
            oldEast = hydroEast_;
            oldNorth = hydroNorth_;
        }
        for (int y = 0; y < size; ++y) {
            for (int x = 0; x < size; ++x) {
                const double lx = (x + 0.5 - size * 0.5) * cell;
                const double ly = (y + 0.5 - size * 0.5) * cell;
                const glm::dvec3 point = anchor * config.radius + east * lx + north * ly;
                const auto generated = sampleGeneratedTerrain(glm::normalize(point), config);
                hydrology_.setBed(x, y, float(terrainShell(generated.elevation)));
                float carried = 0.0f;
                if (!oldDepths.empty()) {
                    const glm::dvec3 rel = point - oldAnchor * config.radius;
                    const double ou = glm::dot(rel, oldEast) / cell + size * 0.5 - 0.5;
                    const double ov = glm::dot(rel, oldNorth) / cell + size * 0.5 - 0.5;
                    const int x0 = int(std::floor(ou));
                    const int y0 = int(std::floor(ov));
                    const float tx = float(ou - x0);
                    const float ty = float(ov - y0);
                    auto sample = [&](int sx, int sy) {
                        if (sx < 0 || sy < 0 || sx >= size || sy >= size) return 0.0f;
                        return oldDepths[std::size_t(sy * size + sx)];
                    };
                    carried = (sample(x0, y0) * (1.0f - tx) + sample(x0 + 1, y0) * tx) * (1.0f - ty)
                        + (sample(x0, y0 + 1) * (1.0f - tx) + sample(x0 + 1, y0 + 1) * tx) * ty;
                }
                const float baseline = generated.waterDepth > 0.05
                    ? float(std::max(0.0, generated.waterElevation - terrainShell(generated.elevation))) : 0.0f;
                hydrology_.setDepth(x, y, carried + baseline);
                hydrology_.setGeneratedSurface(x, y, generated.waterDepth > 0.05
                    ? float(generated.waterElevation) : std::numeric_limits<float>::quiet_NaN());
            }
        }
        hydrology_.sealOcean();
        hydroAnchor_ = anchor;
        hydroEast_ = east;
        hydroNorth_ = north;
        hydroReady_ = true;
    }
    if (dt > 0.0) hydrology_.step(dt);
    const glm::dvec3 refUp = glm::normalize(camera.position);
    const glm::dvec3 refPole = std::abs(refUp.y) < 0.95 ? glm::dvec3(0.0, 1.0, 0.0) : glm::dvec3(1.0, 0.0, 0.0);
    const glm::dvec3 refEast = glm::normalize(glm::cross(refPole, refUp));
    const glm::dvec3 refNorth = glm::normalize(glm::cross(refEast, refUp));
    const glm::dvec3 center = hydroAnchor_ * config.radius;
    hydroCenter_ = glm::vec2(
        float(glm::dot(center - textureOrigin_, refEast)),
        float(glm::dot(center - textureOrigin_, refNorth)));

    const int cells = hydrology_.size();
    const double cellSize = hydrology_.cellMeters();
    if (camera.altitude(config) >= 6000.0) {
        waterIndexCount_ = 0;
        waterMeshClock_ = -1.0;
        return;
    }
    if (!moved && waterMeshClock_ >= 0.0 && now - waterMeshClock_ < 0.1) return;
    waterMeshClock_ = now;
    waterMeshOrigin_ = center;
    waterMeshDirty_ = true;
    waterCpu_.clear();
    waterIndicesCpu_.clear();
    auto evaluateWet = [&](int x, int y) {
        if (x < 0 || y < 0 || x >= cells || y >= cells) return false;
        if (hydrology_.ocean(x, y)) return true;
        if (hydrology_.depth(x, y) < 0.35f) return false;
        if (hydrology_.generatedWater(x, y)) return true;
        float rise = 0.0f;
        const int nx[4] = {1, -1, 0, 0};
        const int ny[4] = {0, 0, 1, -1};
        const float bed = hydrology_.bed(x, y);
        for (int k = 0; k < 4; ++k) {
            const int px = x + nx[k];
            const int py = y + ny[k];
            if (px < 0 || py < 0 || px >= cells || py >= cells) continue;
            rise = std::max(rise, std::abs(hydrology_.bed(px, py) - bed));
        }
        return hydrology_.depth(x, y) > std::max(0.35f, rise * 0.5f + 0.05f);
    };
    std::vector<std::uint8_t> wetCells(std::size_t(cells) * cells);
    for (int y = 0; y < cells; ++y)
        for (int x = 0; x < cells; ++x) wetCells[std::size_t(y * cells + x)] = evaluateWet(x, y) ? 1 : 0;
    auto wet = [&](int x, int y) {
        return x >= 0 && y >= 0 && x < cells && y < cells && wetCells[std::size_t(y * cells + x)] != 0;
    };
    auto corner = [&](int ix, int iy, float& height, float& column) {
        height = 0.0f;
        column = 0.0f;
        int count = 0;
        const int cx[4] = {ix - 1, ix, ix - 1, ix};
        const int cy[4] = {iy - 1, iy - 1, iy, iy};
        for (int k = 0; k < 4; ++k) {
            const int x = cx[k];
            const int y = cy[k];
            if (!wet(x, y)) continue;
            height += hydrology_.ocean(x, y) ? 0.0f : hydrology_.surface(x, y);
            column += hydrology_.depth(x, y);
            ++count;
        }
        if (count == 0) {
            for (int y = iy - 2; y <= iy + 1; ++y) {
                for (int x = ix - 2; x <= ix + 1; ++x) {
                    if (!wet(x, y)) continue;
                    height += hydrology_.ocean(x, y) ? 0.0f : hydrology_.surface(x, y);
                    column += hydrology_.depth(x, y);
                    ++count;
                }
            }
        }
        if (count > 0) {
            height /= float(count);
            column /= float(count);
        }
    };
    const int bedStride = cells * 4 + 1;
    auto bedAt = [&](int ix, int iy) {
        auto& cached = waterBedCpu_[std::size_t(iy * bedStride + ix)];
        if (!std::isfinite(cached)) {
            const double lx = (ix * 0.25 - cells * 0.5) * cellSize;
            const double ly = (iy * 0.25 - cells * 0.5) * cellSize;
            const auto point = center + hydroEast_ * lx + hydroNorth_ * ly;
            const auto generated = sampleGeneratedTerrain(glm::normalize(point), config);
            cached = float(terrainShell(generated.elevation));
            waterGeneratedCpu_[std::size_t(iy * bedStride + ix)] = generated.hasWaterSurface
                ? float(generated.waterElevation) : std::numeric_limits<float>::quiet_NaN();
            waterBoundaryCpu_[std::size_t(iy * bedStride + ix)] = float(generated.waterBoundary);
        }
        return double(cached);
    };
    auto emit = [&](const std::array<WaterSurfaceVertex, 3>& triangle, bool generated) {
        const auto clipped = generated ? clipGeneratedWaterSurface(triangle) : clipWaterSurface(triangle);
        if (clipped.count < 3) return;
        const auto base = std::uint32_t(waterCpu_.size());
        for (std::size_t k = 0; k < clipped.count; ++k) {
            const auto& vertex = clipped.vertices[k];
            const auto point = center + hydroEast_ * vertex.position.x + hydroNorth_ * vertex.position.z;
            const auto direction = glm::normalize(point);
            const auto world = direction * (config.radius + vertex.position.y);
            waterCpu_.push_back({glm::vec3(world - waterMeshOrigin_), float(vertex.depth), glm::vec3(direction), 0.0f});
        }
        for (std::uint32_t k = 1; k + 1 < clipped.count; ++k)
            waterIndicesCpu_.insert(waterIndicesCpu_.end(), {base, base + k, base + k + 1});
    };
    for (int y = 0; y < cells; ++y) {
        for (int x = 0; x < cells; ++x) {
            bool nearbyWater = wet(x, y);
            if (!nearbyWater) {
                for (int oy = -1; oy <= 1; ++oy)
                    for (int ox = -1; ox <= 1; ++ox) nearbyWater = nearbyWater || wet(x + ox, y + oy);
            }
            if (!nearbyWater) continue;
            bool generated = false;
            for (int oy = -1; oy <= 1; ++oy) {
                for (int ox = -1; ox <= 1; ++ox) {
                    const int nx = x + ox, ny = y + oy;
                    if (nx >= 0 && ny >= 0 && nx < cells && ny < cells)
                        generated = generated || hydrology_.generatedWater(nx, ny);
                }
            }
            float heights[4];
            float unused = 0.0f;
            corner(x, y, heights[0], unused);
            corner(x + 1, y, heights[1], unused);
            corner(x + 1, y + 1, heights[2], unused);
            corner(x, y + 1, heights[3], unused);
            const bool boundary = !wet(x, y) || !wet(x - 1, y) || !wet(x + 1, y) || !wet(x, y - 1) || !wet(x, y + 1);
            const int subdivisions = generated || boundary ? 4 : 1;
            const int step = 4 / subdivisions;
            for (int sy = 0; sy < subdivisions; ++sy) {
                for (int sx = 0; sx < subdivisions; ++sx) {
                    std::array<WaterSurfaceVertex, 4> vertices;
                    const int ox[4] = {0, 1, 1, 0};
                    const int oy[4] = {0, 0, 1, 1};
                    for (int k = 0; k < 4; ++k) {
                        const int ix = x * 4 + (sx + ox[k]) * step;
                        const int iy = y * 4 + (sy + oy[k]) * step;
                        const double u = double(sx + ox[k]) / subdivisions;
                        const double v = double(sy + oy[k]) / subdivisions;
                        double height = std::lerp(std::lerp(double(heights[0]), double(heights[1]), u),
                            std::lerp(double(heights[3]), double(heights[2]), u), v);
                        const double bed = bedAt(ix, iy);
                        double depth = height - bed;
                        if (generated) {
                            const float planned = waterGeneratedCpu_[std::size_t(iy * bedStride + ix)];
                            const float plannedDepth = waterBoundaryCpu_[std::size_t(iy * bedStride + ix)];
                            const bool sea = hydrology_.ocean(std::min(ix / 4, cells - 1), std::min(iy / 4, cells - 1));
                            const bool seaSurface = sea && (!std::isfinite(planned) || plannedDepth <= 0.0f);
                            height = seaSurface ? 0.0 : std::isfinite(planned) ? double(planned) : bed;
                            depth = seaSurface ? height - bed : std::isfinite(planned) ? double(plannedDepth) : -0.001;
                            if (depth <= 0.0) height = bed;
                        }
                        vertices[k] = {{(ix * 0.25 - cells * 0.5) * cellSize, height,
                            (iy * 0.25 - cells * 0.5) * cellSize}, depth};
                    }
                    emit({vertices[0], vertices[3], vertices[2]}, generated);
                    emit({vertices[0], vertices[2], vertices[1]}, generated);
                }
            }
        }
    }
    waterIndexCount_ = std::uint32_t(waterIndicesCpu_.size());
}

void VulkanRenderer::uploadHydrology() {
    if (!waterMap_.handle || !waterStaging_.mapped) return;
    const auto bytes = VkDeviceSize(hydrology_.depths().size() * sizeof(float));
    std::memcpy(waterStaging_.mapped, hydrology_.depths().data(), std::size_t(bytes));
    check(vmaFlushAllocation(allocator_, waterStaging_.allocation, 0, bytes), "Flush water map");
    const bool fresh = waterLayout_ == VK_IMAGE_LAYOUT_UNDEFINED;
    imageBarrier(commandBuffer_, waterMap_.handle, VK_IMAGE_ASPECT_COLOR_BIT,
        fresh ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        fresh ? VK_PIPELINE_STAGE_2_NONE : VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
        fresh ? VkAccessFlags2(0) : VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
        VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    VkBufferImageCopy copy{};
    copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    copy.imageExtent = {std::uint32_t(hydrology_.size()), std::uint32_t(hydrology_.size()), 1};
    vkCmdCopyBufferToImage(commandBuffer_, waterStaging_.handle, waterMap_.handle, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
    imageBarrier(commandBuffer_, waterMap_.handle, VK_IMAGE_ASPECT_COLOR_BIT,
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
        VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    waterLayout_ = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    if (!waterMeshDirty_) return;
    waterMeshDirty_ = false;
    if (waterCpu_.empty() || waterIndicesCpu_.empty()) return;
    const auto vertexBytes = VkDeviceSize(waterCpu_.size() * sizeof(WaterVertex));
    const auto indexBytes = VkDeviceSize(waterIndicesCpu_.size() * sizeof(std::uint32_t));
    if (vertexBytes > waterVertexBytes_) {
        destroyBuffer(waterVertices_);
        waterVertices_ = createBuffer(vertexBytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
        waterVertexBytes_ = vertexBytes;
    }
    if (indexBytes > waterIndexBytes_) {
        destroyBuffer(waterIndices_);
        waterIndices_ = createBuffer(indexBytes, VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
        waterIndexBytes_ = indexBytes;
    }
    std::memcpy(waterVertices_.mapped, waterCpu_.data(), std::size_t(vertexBytes));
    std::memcpy(waterIndices_.mapped, waterIndicesCpu_.data(), std::size_t(indexBytes));
    check(vmaFlushAllocation(allocator_, waterVertices_.allocation, 0, vertexBytes), "Flush water vertices");
    check(vmaFlushAllocation(allocator_, waterIndices_.allocation, 0, indexBytes), "Flush water indices");
}

void VulkanRenderer::renderWaterReflection(const Camera& camera, const PlanetConfig& config, const CelestialState& celestial) {
    waterReflectionActive_ = false;
    if (graphics_.water == GraphicsTier::Low && waterReflectionReady_) return;
    const bool stationary = glm::length(camera.position - waterQueryPosition_) < 1e-6
        && std::abs(glm::dot(camera.orientation, waterQueryOrientation_)) > 1.0 - 1e-10
        && camera.focalLengthMm == waterQueryFocalMm_;
    if (waterReflectionReady_ && waterOcclusionKnown_ && !waterWasVisible_ && stationary) return;
    double best = std::numeric_limits<double>::max();
    glm::dvec3 surface = waterMeshOrigin_;
    const ViewFrustum mainFrustum(frameVP_);
    const glm::vec3 rayOrigin = glm::vec3(camera.position - waterMeshOrigin_);
    const auto invVP = glm::inverse(frameVP_);
    bool foundSurface = false;
    for (const glm::vec2 ndc : {glm::vec2(0.0f, 0.4f), glm::vec2(0.0f, 0.75f),
        glm::vec2(-0.45f, 0.5f), glm::vec2(0.45f, 0.5f), glm::vec2(0.0f)}) {
        const glm::vec4 nearPoint = invVP * glm::vec4(ndc, 1.0f, 1.0f);
        const glm::vec3 ray = glm::normalize(glm::vec3(nearPoint) / nearPoint.w);
        float nearest = std::numeric_limits<float>::max();
        for (std::size_t i = 0; i + 2 < waterIndicesCpu_.size(); i += 3) {
            const auto& a = waterCpu_[waterIndicesCpu_[i]];
            const auto& b = waterCpu_[waterIndicesCpu_[i + 1]];
            const auto& c = waterCpu_[waterIndicesCpu_[i + 2]];
            const auto edgeA = b.position - a.position;
            const auto edgeB = c.position - a.position;
            const auto cross = glm::cross(ray, edgeB);
            const float determinant = glm::dot(edgeA, cross);
            if (std::abs(determinant) < 1e-8f) continue;
            const auto fromA = rayOrigin - a.position;
            const float u = glm::dot(fromA, cross) / determinant;
            if (u < 0.0f || u > 1.0f) continue;
            const auto q = glm::cross(fromA, edgeA);
            const float v = glm::dot(ray, q) / determinant;
            if (v < 0.0f || u + v > 1.0f) continue;
            const float distance = glm::dot(edgeB, q) / determinant;
            if (distance <= 0.03f || distance >= nearest) continue;
            if (a.depth * (1.0f - u - v) + b.depth * u + c.depth * v < 0.03f) continue;
            nearest = distance;
        }
        if (nearest < std::numeric_limits<float>::max()) {
            surface = camera.position + glm::dvec3(ray) * double(nearest);
            best = double(nearest);
            foundSurface = true;
            break;
        }
    }
    if (!foundSurface) {
        const auto stride = std::max<std::size_t>(1, waterCpu_.size() / 4096);
        const auto up = glm::normalize(waterMeshOrigin_);
        for (std::size_t i = 0; i < waterCpu_.size(); i += stride) {
            const auto& vertex = waterCpu_[i];
            if (vertex.depth <= 0.02f) continue;
            const glm::dvec3 point = waterMeshOrigin_ + glm::dvec3(vertex.position);
            if (glm::dot(camera.position - point, up) < 0.03) continue;
            const glm::vec3 relative = cameraRelative(point, camera.position);
            const double score = glm::dot(point - camera.position, point - camera.position)
                * (mainFrustum.containsSphere(relative, 30.0f) ? 1.0 : 1000.0);
            if (score < best) { best = score; surface = point; }
        }
    }
    auto reflectionProjection = frameVP_;
    for (int column = 0; column < 4; ++column) {
        reflectionProjection[column][0] *= 0.9f;
        reflectionProjection[column][1] *= 0.9f;
    }
    const auto reflected = makeWaterReflectionView(reflectionProjection, camera.position, surface, glm::normalize(waterMeshOrigin_));
    waterReflectionActive_ = graphics_.water != GraphicsTier::Low
        && reflected.has_value() && best < std::numeric_limits<double>::max();
    if (waterReflectionActive_) {
        waterReflectionVP_ = reflected->viewProjection;
        waterReflectionPlane_ = reflected->plane;
    }
    imageBarrier(commandBuffer_, waterReflectionColor_.handle, VK_IMAGE_ASPECT_COLOR_BIT,
        waterReflectionReady_ ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
        VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        waterReflectionReady_ ? VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT : VK_PIPELINE_STAGE_2_NONE,
        waterReflectionReady_ ? VK_ACCESS_2_SHADER_SAMPLED_READ_BIT : 0,
        VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
    const auto depthStages = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
    imageBarrier(commandBuffer_, waterReflectionDepth_.handle, VK_IMAGE_ASPECT_DEPTH_BIT,
        waterReflectionReady_ ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
        VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
        waterReflectionReady_ ? depthStages : VK_PIPELINE_STAGE_2_NONE,
        waterReflectionReady_ ? VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT : 0,
        depthStages, VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
    VkRenderingAttachmentInfo color{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    color.imageView = waterReflectionColor_.view;
    color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    color.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    color.clearValue.color = {{0.03f, 0.07f, 0.12f, 1.0f}};
    VkRenderingAttachmentInfo depth{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    depth.imageView = waterReflectionDepth_.view;
    depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    depth.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    depth.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    depth.clearValue.depthStencil = {0.0f, 0};
    VkRenderingInfo render{VK_STRUCTURE_TYPE_RENDERING_INFO};
    render.renderArea = {{0, 0}, waterReflectionExtent_};
    render.layerCount = 1;
    render.colorAttachmentCount = 1;
    render.pColorAttachments = &color;
    render.pDepthAttachment = &depth;
    vkCmdBeginRendering(commandBuffer_, &render);
    VkViewport viewport{0.0f, float(waterReflectionExtent_.height), float(waterReflectionExtent_.width),
        -float(waterReflectionExtent_.height), 0.0f, 1.0f};
    VkRect2D scissor{{0, 0}, waterReflectionExtent_};
    vkCmdSetViewport(commandBuffer_, 0, 1, &viewport);
    vkCmdSetScissor(commandBuffer_, 0, 1, &scissor);
    if (waterReflectionActive_) {
        const ViewFrustum frustum(waterReflectionVP_);
        if (mask_.terrain) {
            vkCmdBindPipeline(commandBuffer_, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_);
            vkCmdBindDescriptorSets(commandBuffer_, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_, 0, 1, &cloudSet_, 0, nullptr);
            PushConstants push{};
            push.viewProjection = waterReflectionVP_;
            push.sunDirection = glm::vec4(glm::vec3(celestial.sunDirection), float(renderStage_));
            const VkDeviceSize offset = 0;
            for (const auto key : activeTerrain_) {
                const auto& chunk = terrainChunks_.at(key);
                const auto relative = cameraRelative(chunk.origin, camera.position);
                if (!frustum.containsSphere(relative + chunk.boundsCenter, chunk.boundsRadius)) continue;
                vkCmdBindVertexBuffers(commandBuffer_, 0, 1, &chunk.vertices.handle, &offset);
                vkCmdBindIndexBuffer(commandBuffer_, chunk.indices.handle, 0, VK_INDEX_TYPE_UINT32);
                push.patchRelative = glm::vec4(relative, lodDebug_ ? float(key.tile.level + 1) : 0.0f);
                push.patchDirection = glm::vec4(glm::vec3(chunk.origin - textureOrigin_), float(config.radius));
                vkCmdPushConstants(commandBuffer_, pipelineLayout_, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(push), &push);
                vkCmdDrawIndexed(commandBuffer_, chunk.indexCount, 1, 0, 0, 0);
            }
        }
        const auto mainStats = foliageStats_;
        drawRocks(camera, config, &waterReflectionVP_);
        drawFoliage(camera, config, &waterReflectionVP_);
        foliageStats_ = mainStats;
        const auto mainVP = frameVP_;
        frameVP_ = waterReflectionVP_;
        if (mask_.character) drawCharacter(camera, config);
        frameVP_ = mainVP;
        if (mask_.camp) drawCampMeshes(waterReflectionVP_, camera.position, true);
        if (mask_.sky && skyPipeline_) {
            struct SkyPush {
                glm::mat4 invViewProjection;
                glm::vec4 planetCenter;
                glm::vec4 light;
                glm::vec4 moon;
                glm::vec4 companion;
            };
            const auto toMoon = celestial.moonPosition - camera.position;
            const auto toCompanion = celestial.companionPosition - camera.position;
            const double moonDistance = std::max(glm::length(toMoon), 1.0);
            const double companionDistance = std::max(glm::length(toCompanion), 1.0);
            SkyPush sky{};
            sky.invViewProjection = reflected->skyInvViewProjection;
            sky.planetCenter = glm::vec4(glm::vec3(glm::normalize(camera.position)), float(camera.altitude(config)));
            sky.light = glm::vec4(glm::vec3(celestial.sunDirection), float(config.radius));
            sky.moon = glm::vec4(glm::vec3(toMoon / moonDistance), float(moonDistance));
            sky.companion = glm::vec4(glm::vec3(toCompanion / companionDistance),
                float(std::asin(std::clamp((celestial.companionRadius + 6000.0) / companionDistance, 0.0, 1.0))));
            vkCmdBindPipeline(commandBuffer_, VK_PIPELINE_BIND_POINT_GRAPHICS, skyPipeline_);
            vkCmdBindDescriptorSets(commandBuffer_, VK_PIPELINE_BIND_POINT_GRAPHICS, skyPipelineLayout_, 0, 1, &cloudSet_, 0, nullptr);
            vkCmdPushConstants(commandBuffer_, skyPipelineLayout_, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(sky), &sky);
            vkCmdDraw(commandBuffer_, 3, 1, 0, 0);
            sky.planetCenter.w = -std::abs(sky.planetCenter.w) - 1.0f;
            vkCmdPushConstants(commandBuffer_, skyPipelineLayout_, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(sky), &sky);
            vkCmdDraw(commandBuffer_, 3, 1, 0, 0);
        }
    }
    vkCmdEndRendering(commandBuffer_);
    imageBarrier(commandBuffer_, waterReflectionColor_.handle, VK_IMAGE_ASPECT_COLOR_BIT,
        VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
        VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    waterReflectionReady_ = true;
}

void VulkanRenderer::drawWater(const Camera& camera) {
    if (!waterPipeline_ || waterIndexCount_ == 0 || !waterVertices_.handle || !waterIndices_.handle) return;
    vkCmdBindPipeline(commandBuffer_, VK_PIPELINE_BIND_POINT_GRAPHICS, waterPipeline_);
    vkCmdBindDescriptorSets(commandBuffer_, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_, 0, 1, &cloudSet_, 0, nullptr);
    const VkDeviceSize offset = 0;
    vkCmdBindVertexBuffers(commandBuffer_, 0, 1, &waterVertices_.handle, &offset);
    vkCmdBindIndexBuffer(commandBuffer_, waterIndices_.handle, 0, VK_INDEX_TYPE_UINT32);
    PushConstants push{};
    push.viewProjection = frameVP_;
    push.patchRelative = glm::vec4(glm::vec3(glm::normalize(textureOrigin_)), 0.0f);
    push.patchDirection = glm::vec4(cameraRelative(waterMeshOrigin_, camera.position), 0.0f);
    vkCmdPushConstants(commandBuffer_, pipelineLayout_, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(glm::mat4) + 2 * sizeof(glm::vec4), &push);
    vkCmdDrawIndexed(commandBuffer_, waterIndexCount_, 1, 0, 0, 0);
}

}
