#pragma once

#include <glm/glm.hpp>
#include <cstdint>
#include <compare>
#include <cstddef>
#include <vector>

namespace fits {

struct PlanetConfig {
    double radius = 640'000.0;
    double surfaceGravity = 9.81;
    std::uint32_t seed = 4550;
};

struct TerrainVertex {
    glm::vec3 position;
    glm::vec3 normal;
    float elevation;
    float cavity = 0;
    float biomePrimary = 0;
    float biomeSecondary = 0;
    float biomeShare = 1;
    float biomeHollow = 0;
    glm::vec4 geology{0.0f};
    glm::vec4 climate{0.0f};
    glm::vec2 erosion{0.0f};
    glm::vec4 morphology{0.0f};
    glm::vec4 bedrock{1.0f, 0.0f, 0.0f, 0.0f};
    glm::vec4 biomeEnvironment{0.5f, 0.5f, 0.3f, 0.0f};
};

struct TerrainPatch {
    glm::dvec3 origin;
    std::uint32_t firstIndex;
    std::uint32_t indexCount;
};

struct PlanetMesh {
    std::vector<TerrainVertex> vertices;
    std::vector<std::uint32_t> indices;
    std::vector<TerrainPatch> patches;
};

enum class TileEdge { Left, Right, Bottom, Top };

struct TileId {
    int face = 0;
    int level = 0;
    std::uint32_t x = 0;
    std::uint32_t y = 0;
    auto operator<=>(const TileId&) const = default;
};

struct ChunkKey {
    TileId tile;
    std::uint8_t stitchMask = 0;
    bool volume = false;
    int segments = 0;
    auto operator<=>(const ChunkKey&) const = default;
};

struct LodSettings {
    int minLevel = 1;
    int maxLevel = 14;
    int segments = 32;
    std::size_t maxChunks = 384;
    double splitFactor = 1.25;
};

struct TerrainChunk {
    ChunkKey key;
    glm::dvec3 origin;
    std::vector<TerrainVertex> vertices;
    std::vector<std::uint32_t> indices;
    std::vector<glm::vec2> surfaceCoordinates;
    std::vector<std::uint32_t> cellIndexOffsets;
};

TileId tileAtDirection(glm::dvec3 direction, int level);
TileId adjacentTile(TileId tile, TileEdge edge);
glm::dvec3 tileDirection(TileId tile, double x = 0.5, double y = 0.5);
std::vector<ChunkKey> selectTerrain(const PlanetConfig& config, glm::dvec3 camera, const LodSettings& settings = {});
TerrainChunk buildTerrainChunk(const PlanetConfig& config, ChunkKey key);
TerrainChunk buildTerrainChunk(const PlanetConfig& config, ChunkKey key, int segments);

glm::dvec3 cubeDirection(int face, double u, double v);
glm::vec3 cameraRelative(glm::dvec3 position, glm::dvec3 camera);
glm::dvec3 gravityAt(glm::dvec3 position, const PlanetConfig& config);
double proceduralNoise(glm::dvec3 position, std::uint32_t seed);
double proceduralLatticeValue(glm::ivec3 cell, std::uint32_t seed);
double macroElevation(glm::dvec3 direction, const PlanetConfig& config);
double microElevation(glm::dvec3 direction, const PlanetConfig& config);
double authoredValleyWeight(glm::dvec3 direction, const PlanetConfig& config);
glm::dvec3 terrainReferenceDirection(const PlanetConfig& config);
double baseTerrainElevation(glm::dvec3 direction, const PlanetConfig& config);
double terrainElevation(glm::dvec3 direction, const PlanetConfig& config);
double terrainShell(double elevation);
glm::dvec3 surfaceNormal(glm::dvec3 direction, const PlanetConfig& config);
glm::dvec3 surfacePosition(glm::dvec3 direction, const PlanetConfig& config);
PlanetMesh buildPlanetMesh(const PlanetConfig& config, int patchesPerEdge = 4, int segments = 24);

}
