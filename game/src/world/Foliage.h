#pragma once

#include "world/Climate.h"
#include "world/TreeLibrary.h"
#include <array>
#include <memory>
#include <span>
#include <stop_token>

namespace fits {

struct FoliageSettings {
    double treeRadius = 2800;
    double grassRadius = 500;
    std::size_t maxTrees = 36000;
    std::size_t maxGrass = 36000;
};

struct FoliageInstance {
    glm::vec4 positionScale;
    glm::vec4 orientation;
    glm::vec4 params;
};
static_assert(sizeof(FoliageInstance) == 48);

struct FoliageBatch {
    glm::vec3 center;
    float radius;
    std::uint32_t first;
    std::uint32_t count;
    std::uint8_t species = 0;
    std::uint8_t variant = 0;
    bool grass = false;
    float height = 20;
};

struct FoliageSnapshot {
    glm::dvec3 origin{};
    std::vector<FoliageInstance> instances;
    std::vector<std::uint64_t> ids;
    std::vector<FoliageBatch> batches;
    std::size_t trees = 0;
    std::size_t grass = 0;
    std::size_t understory = 0;
};

std::shared_ptr<const FoliageSnapshot> buildFoliage(const PlanetConfig& config, glm::dvec3 camera,
    std::span<const std::shared_ptr<const TerrainChunk>> terrain, const FoliageSettings& settings = {}, std::stop_token stop = {});

struct ViewFrustum {
    std::array<glm::vec4, 6> planes{};
    explicit ViewFrustum(const glm::mat4& viewProjection);
    bool containsSphere(glm::vec3 center, float radius) const;
};

bool visibleSphere(const glm::mat4& viewProjection, glm::vec3 center, float radius);
float forestCoverage(glm::dvec3 direction, const PlanetConfig& config);

}
