#include "world/Biome.h"
#include "world/Geology.h"
#include "world/ClimateField.h"
#include "world/WorldGeneration.h"
#include "world/SurfaceMorphology.h"
#include "world/TerrainDensity.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
#include <unordered_map>

namespace fits {

TerrainChunk buildVolumeChunk(const PlanetConfig& config, ChunkKey key, int edgeSegments, int cells) {
    if (!key.volume || cells < 16 || cells > 64 || edgeSegments < 2 || edgeSegments > cells ||
        cells % edgeSegments != 0 || edgeSegments % 2 != 0 || key.stitchMask > 15)
        throw std::invalid_argument("Invalid volume chunk resolution");
    const TerrainDensity field(config);
    if (key.tile != field.site().tile) throw std::invalid_argument("Volume prototype is restricted to its cave tile");
    constexpr int verticalCells = 64;
    constexpr double bottom = -95.0, top = 33.0;
    const auto stride = std::uint32_t(cells + 1);
    const auto slice = stride * (verticalCells + 1);
    struct Sample {
        glm::dvec3 position;
        double density;
        double height;
    };
    std::vector<Sample> grid(std::size_t(slice) * stride);
    const auto index = [&](int x, int y, int z) { return std::uint32_t(z) * slice + std::uint32_t(y) * stride + std::uint32_t(x); };
    for (int z = 0; z <= cells; ++z) {
        for (int x = 0; x <= cells; ++x) {
            const auto direction = tileDirection(key.tile, double(x) / cells, double(z) / cells);
            const auto surface = surfacePosition(direction, config);
            const double height = glm::length(surface) - config.radius;
            for (int y = 0; y <= verticalCells; ++y) {
                const double offset = glm::mix(bottom, top, double(y) / verticalCells);
                const auto world = surface + direction * offset;
                grid[index(x, y, z)] = {world, field.applyCaves(world, -offset), height};
            }
        }
    }
    TerrainChunk chunk{key, field.site().origin, {}, {}};
    std::unordered_map<std::uint64_t, std::uint32_t> edgeVertices;
    std::vector<glm::dvec3> normalSums;
    std::vector<glm::dvec3> boundaryNormals;
    const auto uvAt = [&](std::uint32_t i) { return glm::dvec2(double(i % stride) / cells, double(i / slice) / cells); };
    const auto heightOffset = [&](std::uint32_t i) { return glm::mix(bottom, top, double((i % slice) / stride) / verticalCells); };
    const auto vertex = [&](std::uint32_t ia, std::uint32_t ib) {
        if (ia > ib) std::swap(ia, ib);
        const std::uint64_t edgeKey = (std::uint64_t(ia) << 32) | ib;
        if (const auto found = edgeVertices.find(edgeKey); found != edgeVertices.end()) return found->second;
        const auto& a = grid[ia];
        const auto& b = grid[ib];
        const double t = std::clamp(a.density / (a.density - b.density), 0.0, 1.0);
        auto world = glm::mix(a.position, b.position, t);
        const auto uv = glm::mix(uvAt(ia), uvAt(ib), t);
        glm::dvec3 boundaryNormal(0);
        int edge = -1;
        if (uv.x < 1e-10) edge = 0;
        else if (uv.x > 1.0 - 1e-10) edge = 1;
        else if (uv.y < 1e-10) edge = 2;
        else if (uv.y > 1.0 - 1e-10) edge = 3;
        if (edge >= 0) {
            const int divisions = (key.stitchMask & (1u << edge)) ? edgeSegments / 2 : edgeSegments;
            const double along = edge < 2 ? uv.y : uv.x;
            const double scaled = std::clamp(along * divisions, 0.0, double(divisions));
            const int section = std::min(int(scaled), divisions - 1);
            const double weight = scaled - section;
            const auto edgeDirection = [&](double value) {
                return tileDirection(key.tile, edge == 0 ? 0 : edge == 1 ? 1 : value, edge == 2 ? 0 : edge == 3 ? 1 : value);
            };
            const auto da = edgeDirection(double(section) / divisions);
            const auto db = edgeDirection(double(section + 1) / divisions);
            world = glm::mix(surfacePosition(da, config), surfacePosition(db, config), weight);
            boundaryNormal = glm::normalize(glm::mix(surfaceNormal(da, config), surfaceNormal(db, config), weight));
        }
        const double depth = -glm::mix(heightOffset(ia), heightOffset(ib), t);
        const auto result = std::uint32_t(chunk.vertices.size());
        TerrainVertex vertex{glm::vec3(world - chunk.origin), glm::vec3(0), float(glm::mix(a.height, b.height, t)),
            float(glm::smoothstep(0.5, 5.0, depth))};
        vertex.biomePrimary = float(BiomeId::Hollow);
        vertex.biomeSecondary = float(BiomeId::Hollow);
        vertex.biomeShare = 1.0f;
        vertex.biomeHollow = vertex.cavity;
        const auto geology = sampleGeology(glm::normalize(world), config);
        vertex.geology = geologyProvinces(geology);
        vertex.bedrock = geologyRocks(geology);
        vertex.morphology = terrainMorphology(glm::normalize(world), config);
        const auto generated = sampleGeneratedTerrain(glm::normalize(world), config);
        const auto ecology = sampleBiomeField(glm::normalize(world), generated.elevation, config, float(generated.wetness));
        vertex.biomeEnvironment = glm::vec4(ecology.temperature, ecology.moisture, ecology.rugged, ecology.shore);
        vertex.climate = terrainClimate(glm::normalize(world), generated.wetness, config);
        vertex.erosion = glm::vec2(generated.eroded, generated.sediment);
        chunk.vertices.push_back(vertex);
        normalSums.emplace_back(0);
        boundaryNormals.push_back(boundaryNormal);
        edgeVertices.emplace(edgeKey, result);
        return result;
    };
    const auto triangle = [&](std::uint32_t a, std::uint32_t b, std::uint32_t c, glm::dvec3 towardAir) {
        const auto p = glm::dvec3(chunk.vertices[a].position);
        const auto q = glm::dvec3(chunk.vertices[b].position);
        const auto r = glm::dvec3(chunk.vertices[c].position);
        auto normal = glm::cross(q - p, r - p);
        if (glm::dot(normal, normal) < 1e-16) return;
        if (glm::dot(normal, towardAir) < 0) { std::swap(b, c); normal = -normal; }
        chunk.indices.insert(chunk.indices.end(), {a, b, c});
        normalSums[a] += normal;
        normalSums[b] += normal;
        normalSums[c] += normal;
    };
    const std::array<std::array<int, 4>, 6> tetrahedra{{{0, 1, 2, 6}, {0, 2, 3, 6}, {0, 3, 7, 6},
        {0, 7, 4, 6}, {0, 4, 5, 6}, {0, 5, 1, 6}}};
    for (int z = 0; z < cells; ++z) {
        for (int y = 0; y < verticalCells; ++y) {
            for (int x = 0; x < cells; ++x) {
                const std::array<std::uint32_t, 8> corners{index(x, y, z), index(x + 1, y, z), index(x + 1, y + 1, z), index(x, y + 1, z),
                    index(x, y, z + 1), index(x + 1, y, z + 1), index(x + 1, y + 1, z + 1), index(x, y + 1, z + 1)};
                const bool firstSolid = grid[corners[0]].density > 0;
                if (std::all_of(corners.begin(), corners.end(), [&](auto i) { return (grid[i].density > 0) == firstSolid; })) continue;
                for (const auto& tetra : tetrahedra) {
                    std::array<std::uint32_t, 4> solid{}, air{};
                    int solidCount = 0, airCount = 0;
                    glm::dvec3 solidCenter(0), airCenter(0);
                    for (const int corner : tetra) {
                        const auto i = corners[corner];
                        if (grid[i].density > 0) { solid[solidCount++] = i; solidCenter += grid[i].position; }
                        else { air[airCount++] = i; airCenter += grid[i].position; }
                    }
                    if (solidCount == 0 || airCount == 0) continue;
                    const auto towardAir = airCenter / double(airCount) - solidCenter / double(solidCount);
                    if (solidCount == 1) {
                        triangle(vertex(solid[0], air[0]), vertex(solid[0], air[1]), vertex(solid[0], air[2]), towardAir);
                    } else if (airCount == 1) {
                        triangle(vertex(air[0], solid[0]), vertex(air[0], solid[1]), vertex(air[0], solid[2]), towardAir);
                    } else {
                        const auto a = vertex(solid[0], air[0]), b = vertex(solid[0], air[1]);
                        const auto c = vertex(solid[1], air[0]), d = vertex(solid[1], air[1]);
                        triangle(a, b, c, towardAir);
                        triangle(b, d, c, towardAir);
                    }
                }
            }
        }
    }
    for (std::size_t i = 0; i < chunk.vertices.size(); ++i) {
        const auto normal = glm::length(boundaryNormals[i]) > 0 ? boundaryNormals[i] : normalSums[i];
        chunk.vertices[i].normal = glm::vec3(glm::length(normal) > 1e-12 ? glm::normalize(normal) : field.site().up);
    }
    return chunk;
}

}
