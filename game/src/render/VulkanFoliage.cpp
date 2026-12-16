#include "render/VulkanRenderer.h"
#include "render/ShaderTypes.h"
#include "render/VulkanSupport.h"
#include <SDL3/SDL.h>
#include <spdlog/spdlog.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <stdexcept>
#include <utility>
#include <vector>
#include <cstddef>
#include <cstdint>

namespace fits {

using render_detail::FoliagePushConstants;
using render_detail::SceneLightingUBO;
using render_detail::check;
using render_detail::ShaderModule;

void VulkanRenderer::loadTreeAssets() {
    const char* base = SDL_GetBasePath();
    if (!base) throw std::runtime_error(SDL_GetError());
    treeLibrary_.load(std::filesystem::path(base) / "assets" / "trees" / "trees.pack");
    treeLibrary_.buildImpostors();
    treeImpostorAlbedo_ = createMipTextureArray(treeLibrary_.impostorAlbedo(), TreeLibrary::kImpostorSize,
        TreeLibrary::kImpostorMips, TreeLibrary::kSpecies * TreeLibrary::kVariants, TreeLibrary::kImpostorMipBytes, true);
    treeImpostorNormals_ = createMipTextureArray(treeLibrary_.impostorNormals(), TreeLibrary::kImpostorSize,
        TreeLibrary::kImpostorMips, TreeLibrary::kSpecies * TreeLibrary::kVariants, TreeLibrary::kImpostorMipBytes);
    TreeTextureLayer bark[TreeLibrary::kSpecies];
    TreeTextureLayer leaf[TreeLibrary::kSpecies];
    for (int i = 0; i < TreeLibrary::kSpecies; ++i) {
        bark[i] = treeLibrary_.bark(i);
        leaf[i] = treeLibrary_.leaf(i);
    }
    barkArray_ = createTextureArray(bark);
    leafArray_ = createTextureArray(leaf);
    const auto vertexBytes = treeLibrary_.vertices().size() * sizeof(TreeVertex);
    const auto indexBytes = treeLibrary_.indices().size() * sizeof(std::uint32_t);
    treeVertices_ = createBuffer(vertexBytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
    treeIndices_ = createBuffer(indexBytes, VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
    std::memcpy(treeVertices_.mapped, treeLibrary_.vertices().data(), vertexBytes);
    std::memcpy(treeIndices_.mapped, treeLibrary_.indices().data(), indexBytes);
    check(vmaFlushAllocation(allocator_, treeVertices_.allocation, 0, VK_WHOLE_SIZE), "Flush tree vertices");
    check(vmaFlushAllocation(allocator_, treeIndices_.allocation, 0, VK_WHOLE_SIZE), "Flush tree indices");
    grassLibrary_.load(std::filesystem::path(base) / "assets" / "grass" / "grass.pack", std::filesystem::path(base) / "assets" / "models");
    const auto grassBytes = grassLibrary_.vertices().size() * sizeof(GrassVertex);
    const auto grassIndexBytes = grassLibrary_.indices().size() * sizeof(std::uint32_t);
    grassMesh_ = createBuffer(grassBytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
    grassIndices_ = createBuffer(grassIndexBytes, VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
    std::memcpy(grassMesh_.mapped, grassLibrary_.vertices().data(), grassBytes);
    std::memcpy(grassIndices_.mapped, grassLibrary_.indices().data(), grassIndexBytes);
    check(vmaFlushAllocation(allocator_, grassMesh_.allocation, 0, VK_WHOLE_SIZE), "Flush grass mesh");
    check(vmaFlushAllocation(allocator_, grassIndices_.allocation, 0, VK_WHOLE_SIZE), "Flush grass indices");
    grassAlbedo_ = createMipTextureArray(grassLibrary_.albedo(), GrassLibrary::kTextureSize, GrassLibrary::kMipLevels,
        GrassLibrary::kTextureLayers, grassLibrary_.layerMipBytes(), true);
    VkPhysicalDeviceFeatures supported{};
    vkGetPhysicalDeviceFeatures(physicalDevice_, &supported);
    VkSamplerCreateInfo grassSampler{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    grassSampler.magFilter = VK_FILTER_LINEAR;
    grassSampler.minFilter = VK_FILTER_LINEAR;
    grassSampler.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    grassSampler.addressModeU = grassSampler.addressModeV = grassSampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    grassSampler.mipLodBias = -0.35f;
    grassSampler.maxLod = float(GrassLibrary::kMipLevels);
    if (supported.samplerAnisotropy) {
        grassSampler.anisotropyEnable = VK_TRUE;
        grassSampler.maxAnisotropy = 8.0f;
    }
    check(vkCreateSampler(device_, &grassSampler, nullptr, &grassSampler_), "Create grass sampler");
    auto moonMesh = buildMoonMesh(moonConfig_, 3, 20);
    for (auto& vertex : moonMesh.vertices) vertex.biomePrimary = -1.0f;
    const auto moonVertBytes = moonMesh.vertices.size() * sizeof(TerrainVertex);
    const auto moonIdxBytes = moonMesh.indices.size() * sizeof(std::uint32_t);
    moonVertices_ = createBuffer(moonVertBytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
    moonIndices_ = createBuffer(moonIdxBytes, VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
    std::memcpy(moonVertices_.mapped, moonMesh.vertices.data(), moonVertBytes);
    std::memcpy(moonIndices_.mapped, moonMesh.indices.data(), moonIdxBytes);
    check(vmaFlushAllocation(allocator_, moonVertices_.allocation, 0, VK_WHOLE_SIZE), "Flush moon vertices");
    check(vmaFlushAllocation(allocator_, moonIndices_.allocation, 0, VK_WHOLE_SIZE), "Flush moon indices");
    moonPatches_ = moonMesh.patches;
    const auto companionMesh = buildCompanionMesh(system_, 4, 32);
    const auto companionVertBytes = companionMesh.vertices.size() * sizeof(TerrainVertex);
    const auto companionIdxBytes = companionMesh.indices.size() * sizeof(std::uint32_t);
    companionVertices_ = createBuffer(companionVertBytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
    companionIndices_ = createBuffer(companionIdxBytes, VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
    std::memcpy(companionVertices_.mapped, companionMesh.vertices.data(), companionVertBytes);
    std::memcpy(companionIndices_.mapped, companionMesh.indices.data(), companionIdxBytes);
    check(vmaFlushAllocation(allocator_, companionVertices_.allocation, 0, VK_WHOLE_SIZE), "Flush companion vertices");
    check(vmaFlushAllocation(allocator_, companionIndices_.allocation, 0, VK_WHOLE_SIZE), "Flush companion indices");
    companionPatches_ = companionMesh.patches;
    VkDescriptorImageInfo barkInfo{foliageSampler_, barkArray_.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo leafInfo{foliageSampler_, leafArray_.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo shadowInfo{shadowSampler_, shadowMap_.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo cloudInfo{cloudSampler_, cloudCover_.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo impostorInfo{foliageSampler_, treeImpostorAlbedo_.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo normalInfo{foliageSampler_, treeImpostorNormals_.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorBufferInfo uboInfo{sceneUniforms_.handle, 0, sizeof(SceneLightingUBO)};
    VkWriteDescriptorSet writes[7]{};
    writes[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[0].dstSet = foliageSet_;
    writes[0].dstBinding = 0;
    writes[0].descriptorCount = 1;
    writes[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    writes[0].pImageInfo = &barkInfo;
    writes[1] = writes[0];
    writes[1].dstBinding = 1;
    writes[1].pImageInfo = &leafInfo;
    writes[2] = writes[0];
    writes[2].dstBinding = 2;
    writes[2].pImageInfo = &shadowInfo;
    writes[3] = writes[0];
    writes[3].dstBinding = 3;
    writes[3].pImageInfo = &cloudInfo;
    writes[4].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[4].dstSet = foliageSet_;
    writes[4].dstBinding = 4;
    writes[4].descriptorCount = 1;
    writes[4].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    writes[4].pBufferInfo = &uboInfo;
    writes[5] = writes[0];
    writes[5].dstBinding = 6;
    writes[5].pImageInfo = &impostorInfo;
    writes[6] = writes[0];
    writes[6].dstBinding = 7;
    writes[6].pImageInfo = &normalInfo;
    vkUpdateDescriptorSets(device_, 7, writes, 0, nullptr);
    terrainMaterials_.load(std::filesystem::path(base) / "assets" / "terrain" / "terrain.pack");
    terrainAlbedoRough_ = createMipTextureArray(
        terrainMaterials_.albedoRoughness(),
        TerrainMaterialLibrary::kBaseSize,
        TerrainMaterialLibrary::kMipLevels,
        TerrainMaterialLibrary::kLayers,
        terrainMaterials_.layerMipBytes(), true);
    terrainNormalHeightAo_ = createMipTextureArray(
        terrainMaterials_.normalHeightAo(),
        TerrainMaterialLibrary::kBaseSize,
        TerrainMaterialLibrary::kMipLevels,
        TerrainMaterialLibrary::kLayers,
        terrainMaterials_.layerMipBytes());
    VkSamplerCreateInfo terrainSampler{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    terrainSampler.magFilter = VK_FILTER_LINEAR;
    terrainSampler.minFilter = VK_FILTER_LINEAR;
    terrainSampler.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    terrainSampler.addressModeU = terrainSampler.addressModeV = terrainSampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    terrainSampler.mipLodBias = 0.0f;
    if (supported.samplerAnisotropy) {
        terrainSampler.anisotropyEnable = VK_TRUE;
        terrainSampler.maxAnisotropy = 8.0f;
    }
    terrainSampler.maxLod = float(TerrainMaterialLibrary::kMipLevels);
    check(vkCreateSampler(device_, &terrainSampler, nullptr, &terrainSampler_), "Create terrain sampler");
    VkDescriptorImageInfo albInfo{terrainSampler_, terrainAlbedoRough_.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo nrmInfo{terrainSampler_, terrainNormalHeightAo_.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet terrainWrites[2]{};
    terrainWrites[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    terrainWrites[0].dstSet = cloudSet_;
    terrainWrites[0].dstBinding = 3;
    terrainWrites[0].descriptorCount = 1;
    terrainWrites[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    terrainWrites[0].pImageInfo = &albInfo;
    terrainWrites[1] = terrainWrites[0];
    terrainWrites[1].dstBinding = 4;
    terrainWrites[1].pImageInfo = &nrmInfo;
    vkUpdateDescriptorSets(device_, 2, terrainWrites, 0, nullptr);
    VkDescriptorImageInfo grassInfo{grassSampler_, grassAlbedo_.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet grassWrite{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    grassWrite.dstSet = cloudSet_;
    grassWrite.dstBinding = 5;
    grassWrite.descriptorCount = 1;
    grassWrite.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    grassWrite.pImageInfo = &grassInfo;
    vkUpdateDescriptorSets(device_, 1, &grassWrite, 0, nullptr);
    spdlog::info("Tree library: {} verts, {} indices, {} species x {} variants x {} LODs | {} PBR terrain materials",
        treeLibrary_.vertices().size(), treeLibrary_.indices().size(),
        TreeLibrary::kSpecies, TreeLibrary::kVariants, TreeLibrary::kLods, TerrainMaterialLibrary::kLayers);
}

void VulkanRenderer::uploadFoliage(std::shared_ptr<const FoliageSnapshot> snapshot) {
    foliage_ = std::move(snapshot);
    foliageStats_ = {};
    if (!foliage_ || foliage_->instances.empty()) {
        destroyBuffer(foliageInstances_);
        foliageCapacity_ = 0;
        if (foliage_) spdlog::info("Foliage: empty at this camera");
        return;
    }
    const auto bytes = foliage_->instances.size() * sizeof(FoliageInstance);
    if (bytes > foliageCapacity_) {
        const auto capacity = std::max(bytes, foliageCapacity_ * 2);
        auto buffer = createBuffer(capacity, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
        destroyBuffer(foliageInstances_);
        foliageInstances_ = buffer;
        foliageCapacity_ = capacity;
    }
    std::memcpy(foliageInstances_.mapped, foliage_->instances.data(), bytes);
    check(vmaFlushAllocation(allocator_, foliageInstances_.allocation, 0, bytes), "Flush foliage instances");
    foliageStats_.trees = foliage_->trees;
    foliageStats_.grass = foliage_->grass;
    foliageStats_.bytes = bytes;
    spdlog::info("Foliage: {} trees ({} understory), {} grass clumps, {} batches, {:.2f} MiB instance payload", foliageStats_.trees,
        foliage_->understory, foliageStats_.grass, foliage_->batches.size(), double(bytes) / (1024 * 1024));
}

void VulkanRenderer::drawFoliage(const Camera& camera, const PlanetConfig& config, const glm::mat4* reflectionVP) {
    foliageStats_.submittedTrees = foliageStats_.submittedGrass = foliageStats_.drawCalls = 0;
    foliageStats_.submittedTreeTriangles = 0;
    foliageStats_.treesByLod.fill(0);
    if (!mask_.trees && !mask_.grass) return;
    if (!foliage_ || !foliageInstances_.handle || !foliagePipeline_ || !treeLibrary_.loaded()) return;
    const double clearance = glm::length(camera.position) - glm::length(surfacePosition(camera.position, config));
    if (clearance < -3.5 || camera.onMoon) return;
    const auto celestial = evaluateSystem(config, universeSeconds_, moonConfig_, system_);
    FoliagePushConstants push{};
    push.viewProjection = reflectionVP ? *reflectionVP : frameVP_;
    push.originRelative = glm::vec4(cameraRelative(foliage_->origin, camera.position), 0);
    push.parameters = {0, float(double(SDL_GetTicks()) / 1000.0), 0, 0};
    push.limits = glm::vec4(glm::vec3(celestial.sunDirection), float(solarHours()));
    const float zoomFactor = float(std::tan(glm::radians(32.5)) / std::tan(0.5 * camera.verticalFovRadians()));
    const ViewFrustum frustum(push.viewProjection);
    constexpr std::uint32_t grassKey = TreeLibrary::kSpecies * TreeLibrary::kVariants * TreeLibrary::kLods;
    constexpr std::uint32_t grassLods = 3;
    std::array<std::uint32_t, grassKey + grassLods> counts{};
    visibleFoliage_.clear();
    std::vector<float> transitions;
    for (const auto& batch : foliage_->batches) {
        const auto center = glm::vec3(push.originRelative) + batch.center;
        const float distance = glm::length(center);
        if (!frustum.containsSphere(center, batch.radius)) continue;
        std::uint32_t key = grassKey;
        if (batch.grass || !mask_.trees) continue;
        {
            const float effDist = std::max(distance - batch.radius * 0.25f, 1.0f) / std::clamp(zoomFactor, 0.8f, 1.35f);
            if (effDist > 7200.0f) continue;
            const float tanHalf = std::tan(0.5f * float(camera.verticalFovRadians()));
            const float pixels = float(reflectionVP ? waterReflectionExtent_.height : extent_.height)
                * (batch.height / effDist) / (2.0f * std::max(tanHalf, 0.1f));
            const float lodScale = graphics_.vegetation == GraphicsTier::Low ? 0.55f
                : (graphics_.vegetation == GraphicsTier::Medium ? 0.8f : 1.0f);
            const float lodPixels = pixels * lodScale;
            if (lodPixels > 40.0f && lodPixels < 50.0f) {
                const float fade = (50.0f - lodPixels) * 0.1f;
                const auto baseKey = (std::uint32_t(batch.species) * TreeLibrary::kVariants + batch.variant) * TreeLibrary::kLods;
                for (int level = 3; level <= 4; ++level) {
                    const auto drawKey = baseKey + std::uint32_t(level);
                    counts[drawKey] += batch.count;
                    visibleFoliage_.push_back({batch.first, batch.count, drawKey});
                    transitions.push_back(level == 3 ? fade : -1.0f - fade);
                }
                foliageStats_.submittedTrees += batch.count;
                continue;
            }
            const int lod = pickTreeLod(lodPixels);
            if (lod >= TreeLibrary::kLods) continue;
            key = (std::uint32_t(batch.species) * TreeLibrary::kVariants + batch.variant) * TreeLibrary::kLods + std::uint32_t(lod);
            foliageStats_.submittedTrees += batch.count;
        }
        counts[key] += batch.count;
        visibleFoliage_.push_back({batch.first, batch.count, key});
        transitions.push_back(0.0f);
    }
    std::array<std::uint32_t, grassKey + grassLods> cursor{};
    std::uint32_t total = 0;
    for (std::uint32_t key = 0; key < grassKey + grassLods; ++key) { cursor[key] = total; total += counts[key]; }
    drawScratch_.resize(total);
    auto write = cursor;
    for (std::size_t i = 0; i < visibleFoliage_.size(); ++i) {
        const auto& range = visibleFoliage_[i];
        auto* target = drawScratch_.data() + write[range.key];
        std::memcpy(target, foliage_->instances.data() + range.first, range.count * sizeof(FoliageInstance));
        if (transitions[i] != 0.0f)
            for (std::uint32_t n = 0; n < range.count; ++n) target[n].params.w = transitions[i];
        write[range.key] += range.count;
    }
    const glm::vec3 foliageOrigin = glm::vec3(push.originRelative);
    for (std::uint32_t key = 0; key < grassKey + grassLods; ++key) {
        if (counts[key] < 2) continue;
        auto* begin = drawScratch_.data() + cursor[key];
        std::sort(begin, begin + counts[key], [&](const FoliageInstance& a, const FoliageInstance& b) {
            const glm::vec3 da = foliageOrigin + glm::vec3(a.positionScale);
            const glm::vec3 db = foliageOrigin + glm::vec3(b.positionScale);
            return glm::dot(da, da) < glm::dot(db, db);
        });
    }
    constexpr int gKeys = GrassLibrary::kSpecies * GrassLibrary::kVariants * GrassLibrary::kLods;
    std::array<std::uint32_t, gKeys> gCounts{};
    std::array<std::uint32_t, gKeys> gCursor{};
    std::uint32_t grassTotal = 0;
    if (mask_.grass && grassPipeline_ && grassLibrary_.loaded()) {
        std::vector<VisibleFoliage> grassVisible;
        for (const auto& batch : foliage_->batches) {
            if (!batch.grass) continue;
            const auto center = glm::vec3(push.originRelative) + batch.center;
            const float distance = glm::length(center);
            if (distance - batch.radius > 440.0f || !frustum.containsSphere(center, batch.radius)) continue;
            int lod = distance > 110.0f ? 2 : distance > 52.0f ? 1 : 0;
            while (lod < GrassLibrary::kLods && !grassLibrary_.mesh(batch.species, batch.variant, lod).indexCount) ++lod;
            if (lod >= GrassLibrary::kLods) continue;
            const auto key = (std::uint32_t(batch.species) * GrassLibrary::kVariants + batch.variant) * GrassLibrary::kLods + std::uint32_t(lod);
            gCounts[key] += batch.count;
            grassVisible.push_back({batch.first, batch.count, key});
            foliageStats_.submittedGrass += batch.count;
        }
        for (int key = 0; key < gKeys; ++key) { gCursor[key] = grassTotal; grassTotal += gCounts[key]; }
        if (grassTotal) {
            drawScratch_.resize(total + grassTotal);
            auto grassWrite = gCursor;
            for (const auto& range : grassVisible) {
                std::memcpy(drawScratch_.data() + total + grassWrite[range.key], foliage_->instances.data() + range.first, range.count * sizeof(FoliageInstance));
                grassWrite[range.key] += range.count;
            }
            for (int key = 0; key < gKeys; ++key) {
                if (gCounts[key] < 2) continue;
                auto* begin = drawScratch_.data() + total + gCursor[key];
                std::sort(begin, begin + gCounts[key], [&](const FoliageInstance& a, const FoliageInstance& b) {
                    const glm::vec3 da = foliageOrigin + glm::vec3(a.positionScale);
                    const glm::vec3 db = foliageOrigin + glm::vec3(b.positionScale);
                    return glm::dot(da, da) > glm::dot(db, db);
                });
            }
        }
    }
    const auto drawCount = total + grassTotal;
    if (!drawCount) return;
    const auto bytes = VkDeviceSize(drawCount) * sizeof(FoliageInstance);
    auto& drawInstances = reflectionVP ? foliageReflectionInstances_ : foliageDrawInstances_;
    auto& drawCapacity = reflectionVP ? foliageReflectionCapacity_ : foliageDrawCapacity_;
    if (bytes > drawCapacity) {
        auto buffer = createBuffer(std::max(bytes, drawCapacity * 2), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
        destroyBuffer(drawInstances);
        drawInstances = buffer;
        drawCapacity = std::max(bytes, drawCapacity * 2);
    }
    std::memcpy(drawInstances.mapped, drawScratch_.data(), bytes);
    check(vmaFlushAllocation(allocator_, drawInstances.allocation, 0, bytes), "Flush foliage draws");
    const VkDeviceSize offsets[]{0, 0};
    bool treesBound = false;
    std::vector<std::uint32_t> treeDrawKeys;
    for (std::uint32_t key = 0; key < grassKey; ++key) if (counts[key]) treeDrawKeys.push_back(key);
    std::sort(treeDrawKeys.begin(), treeDrawKeys.end(), [&](std::uint32_t a, std::uint32_t b) {
        const auto da = foliageOrigin + glm::vec3(drawScratch_[cursor[a]].positionScale);
        const auto db = foliageOrigin + glm::vec3(drawScratch_[cursor[b]].positionScale);
        return glm::dot(da, da) < glm::dot(db, db);
    });
    for (const auto key : treeDrawKeys) {
        if (!counts[key]) continue;
        const int lod = int(key % TreeLibrary::kLods);
        const int variant = int((key / TreeLibrary::kLods) % TreeLibrary::kVariants);
        const int species = int(key / (TreeLibrary::kLods * TreeLibrary::kVariants));
        const auto& mesh = treeLibrary_.mesh(species, variant, lod);
        if (!mesh.indexCount) continue;
        foliageStats_.submittedTreeTriangles += std::size_t(mesh.indexCount / 3) * counts[key];
        foliageStats_.treesByLod[std::size_t(lod)] += counts[key];
        if (!treesBound) {
            vkCmdBindPipeline(commandBuffer_, VK_PIPELINE_BIND_POINT_GRAPHICS, foliagePipeline_);
            vkCmdBindDescriptorSets(commandBuffer_, VK_PIPELINE_BIND_POINT_GRAPHICS, foliagePipelineLayout_, 0, 1, &foliageSet_, 0, nullptr);
            const VkBuffer buffers[]{treeVertices_.handle, drawInstances.handle};
            vkCmdBindVertexBuffers(commandBuffer_, 0, 2, buffers, offsets);
            vkCmdBindIndexBuffer(commandBuffer_, treeIndices_.handle, 0, VK_INDEX_TYPE_UINT32);
            vkCmdPushConstants(commandBuffer_, foliagePipelineLayout_, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(push), &push);
            treesBound = true;
        }
        vkCmdDrawIndexed(commandBuffer_, mesh.indexCount, counts[key], mesh.indexFirst, 0, cursor[key]);
        ++foliageStats_.drawCalls;
    }
    if (grassTotal) {
        const auto grassBase = total;
        vkCmdBindPipeline(commandBuffer_, VK_PIPELINE_BIND_POINT_GRAPHICS, grassPipeline_);
            vkCmdBindDescriptorSets(commandBuffer_, VK_PIPELINE_BIND_POINT_GRAPHICS, grassPipelineLayout_, 0, 1, &cloudSet_, 0, nullptr);
            const VkBuffer buffers[]{grassMesh_.handle, drawInstances.handle};
            vkCmdBindVertexBuffers(commandBuffer_, 0, 2, buffers, offsets);
            vkCmdBindIndexBuffer(commandBuffer_, grassIndices_.handle, 0, VK_INDEX_TYPE_UINT32);
            for (int lod = GrassLibrary::kLods - 1; lod >= 0; --lod) {
                for (int species = 0; species < GrassLibrary::kSpecies; ++species) {
                    for (int variant = 0; variant < GrassLibrary::kVariants; ++variant) {
                        const auto key = (species * GrassLibrary::kVariants + variant) * GrassLibrary::kLods + lod;
                        const auto& mesh = grassLibrary_.mesh(species, variant, lod);
                        if (!gCounts[key] || !mesh.indexCount) continue;
                        push.parameters = {float(species * 2 + (lod == 2 ? 1 : 0)), float(double(SDL_GetTicks()) / 1000.0), lod == 2 ? 1.0f : 0.0f, float(species)};
                        vkCmdPushConstants(commandBuffer_, grassPipelineLayout_, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(push), &push);
                        vkCmdDrawIndexed(commandBuffer_, mesh.indexCount, gCounts[key], mesh.indexFirst, 0, grassBase + gCursor[key]);
                        ++foliageStats_.drawCalls;
                    }
                }
            }
    }
}

void VulkanRenderer::createGrassPipeline() {
    const char* base = SDL_GetBasePath();
    if (!base) throw std::runtime_error(SDL_GetError());
    const auto shaderPath = std::filesystem::path(base) / "shaders";
    const ShaderModule vertex(device_, shaderPath / "grass.vert.spv");
    const ShaderModule fragment(device_, shaderPath / "grass.frag.spv");
    std::array<VkPipelineShaderStageCreateInfo, 2> stages{};
    for (auto& stage : stages) { stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO; stage.pName = "main"; }
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vertex.handle;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fragment.handle;
    const std::array<VkVertexInputBindingDescription, 2> bindings{{
        {0, sizeof(GrassVertex), VK_VERTEX_INPUT_RATE_VERTEX},
        {1, sizeof(FoliageInstance), VK_VERTEX_INPUT_RATE_INSTANCE}}};
    const std::array<VkVertexInputAttributeDescription, 7> attributes{{
        {0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(GrassVertex, position)},
        {1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(GrassVertex, normal)},
        {2, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(GrassVertex, uv)},
        {3, 0, VK_FORMAT_R32_SFLOAT, offsetof(GrassVertex, wind)},
        {4, 1, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(FoliageInstance, positionScale)},
        {5, 1, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(FoliageInstance, orientation)},
        {6, 1, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(FoliageInstance, params)}}};
    VkPipelineVertexInputStateCreateInfo input{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    input.vertexBindingDescriptionCount = 2;
    input.pVertexBindingDescriptions = bindings.data();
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
    depth.depthWriteEnable = VK_FALSE;
    depth.depthCompareOp = VK_COMPARE_OP_GREATER_OR_EQUAL;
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
    pipeline.layout = grassPipelineLayout_;
    check(vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &pipeline, nullptr, &grassPipeline_), "Create grass pipeline");
}

}
