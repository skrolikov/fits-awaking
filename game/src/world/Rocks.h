#pragma once

#include "world/Planet.h"
#include <memory>
#include <span>
#include <stop_token>

namespace fits {

struct RockVertex {
    glm::vec3 position;
    glm::vec3 normal;
    float elevation = 0;
    glm::vec4 bedrock{1, 0, 0, 0};
    float wetness = 0;
};
static_assert(sizeof(RockVertex) == 48);

struct RockMesh {
    std::vector<RockVertex> vertices;
    std::vector<std::uint32_t> indices;
};

struct RockPlacement {
    std::uint64_t id = 0;
    glm::dvec3 ground{};
    glm::dvec3 center{};
    double size = 0;
    bool outcrop = false;
};

struct RockField {
    glm::dvec3 origin{};
    RockMesh mesh;
    std::vector<RockPlacement> placements;
    std::size_t outcrops = 0;
};

RockMesh buildRockShape(std::uint32_t seed, int rockType);
std::shared_ptr<const RockField> buildRockField(const PlanetConfig& config, glm::dvec3 camera,
    std::span<const std::shared_ptr<const TerrainChunk>> terrain, std::stop_token stop = {});

}
