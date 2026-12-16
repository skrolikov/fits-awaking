#include "render/VulkanRenderer.h"
#include "render/ShaderTypes.h"
#include "render/VulkanSupport.h"
#include <spdlog/spdlog.h>
#include <algorithm>
#include <cstring>

namespace fits {

void VulkanRenderer::uploadRocks(std::shared_ptr<const RockField> snapshot) {
    rocks_ = std::move(snapshot);
    if (!rocks_ || rocks_->mesh.indices.empty()) {
        destroyBuffer(rockVertices_);
        destroyBuffer(rockIndices_);
        rockVertexCapacity_ = rockIndexCapacity_ = 0;
        return;
    }
    const auto vertexBytes = rocks_->mesh.vertices.size() * sizeof(RockVertex);
    const auto indexBytes = rocks_->mesh.indices.size() * sizeof(std::uint32_t);
    auto upload = [&](Buffer& target, std::size_t& capacity, std::size_t bytes, const void* data, VkBufferUsageFlags usage) {
        if (bytes > capacity) {
            const auto next = std::min(std::size_t(2 * 1024 * 1024), std::max(bytes, capacity * 2));
            auto buffer = createBuffer(next, usage);
            destroyBuffer(target);
            target = buffer;
            capacity = next;
        }
        std::memcpy(target.mapped, data, bytes);
        render_detail::check(vmaFlushAllocation(allocator_, target.allocation, 0, bytes), "Flush rock field");
    };
    upload(rockVertices_, rockVertexCapacity_, vertexBytes, rocks_->mesh.vertices.data(), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
    upload(rockIndices_, rockIndexCapacity_, indexBytes, rocks_->mesh.indices.data(), VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
    spdlog::info("Rocks: {} pieces, {} outcrops, {} triangles, {:.2f} MiB payload", rocks_->placements.size(), rocks_->outcrops,
        rocks_->mesh.indices.size() / 3, double(vertexBytes + indexBytes) / (1024 * 1024));
}

void VulkanRenderer::drawRocks(const Camera& camera, const PlanetConfig& config, const glm::mat4* projection, bool shadow) {
    if (!mask_.terrain || !mask_.rocks || camera.onMoon || !rocks_ || rocks_->mesh.indices.empty()
        || !rockVertices_.handle) return;
    const auto pipeline = shadow ? shadowRockPipeline_ : rockPipeline_;
    if (!pipeline) return;
    const auto celestial = evaluateSystem(config, universeSeconds_, moonConfig_, system_);
    render_detail::PushConstants push{};
    push.viewProjection = projection ? *projection : frameVP_;
    push.patchRelative = glm::vec4(cameraRelative(rocks_->origin, shadow ? shadowAnchor_ : camera.position), 0);
    push.patchDirection = glm::vec4(glm::vec3(rocks_->origin - textureOrigin_), float(config.radius));
    push.sunDirection = glm::vec4(glm::vec3(celestial.sunDirection), float(renderStage_));
    vkCmdBindPipeline(commandBuffer_, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
    vkCmdBindDescriptorSets(commandBuffer_, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_, 0, 1, &cloudSet_, 0, nullptr);
    const VkDeviceSize offset = 0;
    vkCmdBindVertexBuffers(commandBuffer_, 0, 1, &rockVertices_.handle, &offset);
    vkCmdBindIndexBuffer(commandBuffer_, rockIndices_.handle, 0, VK_INDEX_TYPE_UINT32);
    vkCmdPushConstants(commandBuffer_, pipelineLayout_, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(push), &push);
    vkCmdDrawIndexed(commandBuffer_, std::uint32_t(rocks_->mesh.indices.size()), 1, 0, 0, 0);
}

}
