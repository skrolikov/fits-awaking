#include "world/Planet.h"
#include "world/Biome.h"
#include "world/Geology.h"
#include "world/ClimateField.h"
#include "world/Celestial.h"
#include "world/TerrainDensity.h"
#include "world/WorldGeneration.h"
#include "world/SurfaceMorphology.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
#include <optional>
#include <queue>
#include <set>

namespace fits {
namespace {

double hash(int x, int y, int z, std::uint32_t seed) {
    std::uint32_t h = std::uint32_t(x) * 374761393u + std::uint32_t(y) * 668265263u;
    h ^= std::uint32_t(z) * 2246822519u + seed * 3266489917u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return double(h) / double(UINT32_MAX) * 2.0 - 1.0;
}

double noise(glm::dvec3 p, std::uint32_t seed) {
    const auto cell = glm::ivec3(glm::floor(p));
    const auto f = glm::fract(p);
    const auto t = f * f * (3.0 - 2.0 * f);
    std::array<double, 4> xy{};
    for (int z = 0; z < 2; ++z) {
        for (int y = 0; y < 2; ++y) {
            xy[z * 2 + y] = glm::mix(hash(cell.x, cell.y + y, cell.z + z, seed),
                hash(cell.x + 1, cell.y + y, cell.z + z, seed), t.x);
        }
    }
    return glm::mix(glm::mix(xy[0], xy[1], t.y), glm::mix(xy[2], xy[3], t.y), t.z);
}

}

glm::dvec3 cubeDirection(int face, double u, double v) {
    switch (face) {
    case 0: return glm::normalize(glm::dvec3(1, v, -u));
    case 1: return glm::normalize(glm::dvec3(-1, v, u));
    case 2: return glm::normalize(glm::dvec3(u, 1, -v));
    case 3: return glm::normalize(glm::dvec3(u, -1, v));
    case 4: return glm::normalize(glm::dvec3(u, v, 1));
    case 5: return glm::normalize(glm::dvec3(-u, v, -1));
    default: throw std::invalid_argument("Cube face must be in [0, 5]");
    }
}

glm::vec3 cameraRelative(glm::dvec3 position, glm::dvec3 camera) {
    return glm::vec3(position - camera);
}

glm::dvec3 gravityAt(glm::dvec3 position, const PlanetConfig& config) {
    const double distance = glm::length(position);
    if (distance < 1e-6) return glm::dvec3(0);
    const double ratio = config.radius / distance;
    return -position / distance * config.surfaceGravity * ratio * ratio;
}

double proceduralNoise(glm::dvec3 position, std::uint32_t seed) { return noise(position, seed); }
double proceduralLatticeValue(glm::ivec3 cell, std::uint32_t seed) { return hash(cell.x, cell.y, cell.z, seed); }

double baseContinentElevation(glm::dvec3 direction, const PlanetConfig& config) {
    auto p = glm::normalize(direction) * 3.5;
    double value = 0;
    double amplitude = 6000;
    for (std::uint32_t octave = 0; octave < 6; ++octave) {
        value += noise(p, config.seed + octave) * amplitude;
        p *= 2.03;
        amplitude *= 0.48;
    }
    return value - 600.0;
}

glm::dvec3 caveTileCenterDirection(const PlanetConfig& config) {
    static thread_local std::uint32_t cachedSeed = ~0u;
    static thread_local double cachedRadius = -1.0;
    static thread_local glm::dvec3 cachedDir(0, 0, 1);
    if (cachedSeed == config.seed && cachedRadius == config.radius) return cachedDir;

    glm::dvec3 direction(0, 0, 1);
    double score = -1e30;
    for (int y = -4; y <= 4; ++y) {
        for (int x = -4; x <= 4; ++x) {
            const auto candidate = glm::normalize(glm::dvec3(x * 0.2, y * 0.2, 1.0));
            const double value = -std::abs(baseContinentElevation(candidate, config) - 1200.0);
            if (value > score) { score = value; direction = candidate; }
        }
    }
    const int level = std::clamp(int(std::ceil(std::log2(config.radius / 160.0))), 0, 16);
    cachedDir = tileDirection(tileAtDirection(direction, level));
    cachedSeed = config.seed;
    cachedRadius = config.radius;
    return cachedDir;
}

double macroElevation(glm::dvec3 direction, const PlanetConfig& config) {
    direction = glm::normalize(direction);
    const double base = baseContinentElevation(direction, config);
    const glm::dvec3 caveDir = caveTileCenterDirection(config);
    const double distFromCave = glm::length(direction - caveDir) * config.radius;
    const double caveGuard = glm::smoothstep(240.0, 620.0, distFromCave);
    if (caveGuard <= 1e-5) return base;

    const glm::dvec3 east = glm::normalize(glm::cross(glm::dvec3(0, 1, 0), caveDir));
    const glm::dvec3 north = glm::normalize(glm::cross(east, caveDir));
    const glm::dvec3 rel = (direction - caveDir) * config.radius;
    const double localX = glm::dot(rel, east);
    const double localZ = glm::dot(rel, north);
    const double scenicDist = std::sqrt(localX * localX + localZ * localZ);
    const double scenicRegion = 1.0 - glm::smoothstep(6000.0, 18000.0, scenicDist);

    const glm::dvec3 warp(
        noise(direction * 18.0, config.seed + 211),
        noise(direction * 18.0, config.seed + 212),
        noise(direction * 18.0, config.seed + 213));
    const glm::dvec3 warpedDir = glm::normalize(direction + warp * 0.025);

    const double r1 = 1.0 - std::abs(noise(warpedDir * 52.0, config.seed + 231));
    const double r2 = 1.0 - std::abs(noise(warpedDir * 115.0, config.seed + 233));
    const double r3 = 1.0 - std::abs(noise(direction * 240.0, config.seed + 239));
    const double ridgeChain = (r1 * r1 * 0.55 + r2 * r2 * r1 * 0.32 + r3 * r3 * r2 * 0.13);

    const double valleyNoise = noise(warpedDir * 24.0, config.seed + 251);
    const double valleyMask = glm::smoothstep(-120.0, 120.0, base) * (1.0 - glm::smoothstep(1100.0, 2200.0, base))
        * glm::smoothstep(-0.15, 0.45, valleyNoise);
    const double valleyFloor = 45.0 + glm::clamp(base * 0.08, 0.0, 95.0);
    double sculpted = glm::mix(base, valleyFloor, valleyMask * 0.85);

    const double riverMeander = std::abs(noise(warpedDir * 36.0, config.seed + 221));
    const double lakeWidening = glm::smoothstep(0.20, 0.78, noise(warpedDir * 21.0, config.seed + 223) * 0.5 + 0.5);
    const double riverWidth = 0.055 + 0.075 * lakeWidening;
    const double riverChannel = (1.0 - glm::smoothstep(0.0, riverWidth, riverMeander)) * valleyMask;
    sculpted -= riverChannel * (sculpted + 16.0);

    const double mountainRange = glm::smoothstep(0.32, 0.78, -valleyNoise) * glm::smoothstep(180.0, 850.0, base);
    sculpted += (mountainRange * 1650.0 + glm::smoothstep(950.0, 2100.0, base) * 1400.0) * std::max(0.0, ridgeChain - 0.32);

    const double foothills = (1.0 - riverChannel) * glm::smoothstep(0.48, 0.86, r2) * (1.0 - valleyMask * 0.75);
    sculpted += foothills * 155.0 * glm::smoothstep(20.0, 220.0, sculpted);

    if (scenicRegion > 0.001) {
        const glm::dvec2 valleyAxis(-0.8848, 0.4659);
        const glm::dvec2 valleyPerp(-valleyAxis.y, valleyAxis.x);

        const glm::dvec2 valleyCenter = valleyAxis * 5200.0 + valleyPerp * 2600.0;
        const glm::dvec2 pos2D = glm::dvec2(localX, localZ) - valleyCenter;
        const double along = glm::dot(pos2D, valleyAxis);
        const double meander = std::sin(along * 0.00065) * 420.0 + std::cos(along * 0.0014) * 180.0;
        const double across = glm::dot(pos2D, valleyPerp) + meander;

        const auto smoothRidge = [](double v, double k) {
            return (1.0 - std::sqrt(v * v + k * k)) / (1.0 - k);
        };
        const double p0 = smoothRidge(noise(direction * 210.0, config.seed + 301), 0.025);
        const double p1 = smoothRidge(noise(direction * 460.0, config.seed + 307), 0.040);
        const double p2 = smoothRidge(noise(direction * 980.0, config.seed + 313), 0.075);
        const double p3 = smoothRidge(noise(direction * 2100.0, config.seed + 317), 0.120);
        const double ridge1 = p0 * p0;
        const double ridge2 = p1 * p1 * (0.45 + 0.55 * ridge1);
        const double ridge3 = p2 * p2 * (0.40 + 0.60 * ridge2);
        const double ridge4 = p3 * p3 * (0.35 + 0.65 * ridge3);
        const double craggyPeaks = ridge1 * 0.64 + ridge2 * 0.28 + ridge3 * 0.06 + ridge4 * 0.02;

        const double farBend = glm::smoothstep(1600.0, 5200.0, along) * 950.0;
        const double valleyAcross = across - farBend;
        const double absValleyAcross = std::abs(valleyAcross);

        const double valleyFloorMask = glm::smoothstep(520.0, 2650.0, absValleyAcross);
        const double lakeWidth = (250.0 + 180.0 * std::max(0.0, std::sin(along * 0.0011 + 0.5))) * (1.0 - glm::smoothstep(2400.0, 4800.0, along));
        const double riverCarveMask = (1.0 - glm::smoothstep(lakeWidth * 0.50, std::max(lakeWidth, 10.0), absValleyAcross))
            * (1.0 - glm::smoothstep(2600.0, 4600.0, along));
        const double islandBar = glm::smoothstep(0.66, 0.88, p2) * glm::smoothstep(0.0, lakeWidth * 0.45, absValleyAcross);

        const double foothillOutcrops = glm::smoothstep(620.0, 2000.0, absValleyAcross) * (1.0 - glm::smoothstep(2800.0, 4400.0, absValleyAcross));
        const double mountainMassif = glm::smoothstep(1750.0, 4600.0, absValleyAcross);

        const double midRangeGate = std::exp(-std::pow((along - 2400.0) / 1100.0, 2.0)) * glm::smoothstep(280.0, 1450.0, std::abs(across + 380.0));
        const double secondRangeGate = std::exp(-std::pow((along - 4400.0) / 1350.0, 2.0)) * glm::smoothstep(120.0, 1200.0, std::abs(across - 460.0));
        const double horizonRange = glm::smoothstep(3200.0, 6200.0, along);

        const double rangeEnvelope = 1.0 - (1.0 - mountainMassif) * (1.0 - midRangeGate * 0.55)
            * (1.0 - secondRangeGate * 0.80) * (1.0 - horizonRange * 0.92);
        const double horizonBoost = glm::smoothstep(3200.0, 6500.0, along) * 280.0;

        double scenicHeight = 18.0 + valleyFloorMask * 85.0 + (1.0 - riverCarveMask) * (ridge3 * 12.0 + ridge4 * 4.0);
        scenicHeight -= riverCarveMask * (1.0 - islandBar * 0.55) * 42.0;
        scenicHeight += foothillOutcrops * (75.0 + ridge2 * 185.0 + ridge3 * 35.0);
        scenicHeight += rangeEnvelope * (280.0 + craggyPeaks * 1720.0) + horizonBoost;

        const double blendIn = (1.0 - glm::smoothstep(9500.0, 17500.0, glm::length(pos2D)))
            * glm::smoothstep(380.0, 950.0, distFromCave);
        sculpted = glm::mix(sculpted, scenicHeight, blendIn);
    }

    return glm::mix(base, sculpted, caveGuard);
}

double microElevation(glm::dvec3 direction, const PlanetConfig& config) {
    const auto p = glm::normalize(direction) * config.radius;
    return noise(p / 180.0, config.seed + 101) * 8.0 + noise(p / 45.0, config.seed + 102) * 2.5 +
        noise(p / 12.0, config.seed + 103) * 0.55;
}

double authoredValleyWeight(glm::dvec3 direction, const PlanetConfig& config) {
    direction = glm::normalize(direction);
    const double distance = glm::length(direction - caveTileCenterDirection(config)) * config.radius;
    return 1.0 - glm::smoothstep(7000.0, 17000.0, distance);
}

namespace {

struct TerrainSurface {
    double elevation = 0;
    BiomeField biome{};
};

double evaluateTerrainSurface(glm::dvec3 direction, const PlanetConfig& config) {
    direction = glm::normalize(direction);
    const double macro = macroElevation(direction, config);
    const double valley = authoredValleyWeight(direction, config);
    if (valley >= 1.0) {
        const bool exposed = macro > 180.0 && glm::length(direction - terrainReferenceDirection(config)) * config.radius > 380.0;
        const double meso = exposed ? geologicalMesoRelief(direction, macro, sampleGeology(direction, config), config) : 0.0;
        return macro + meso
            + glm::smoothstep(0.0, 80.0, macro) * microElevation(direction, config);
    }
    const auto geology = sampleGeology(direction, config);
    const double delta = geologicalReliefDelta(direction, macro, geology, config) * (1.0 - valley);
    const double scale = glm::mix(geologicalMicroAmplitude(geology), 1.0, valley);
    const double shaped = macro + delta;
    return shaped + geologicalMesoRelief(direction, shaped, geology, config)
        + glm::smoothstep(0.0, 80.0, shaped) * microElevation(direction, config) * scale;
}

}

glm::dvec3 terrainReferenceDirection(const PlanetConfig& config) {
    return caveTileCenterDirection(config);
}

double baseTerrainElevation(glm::dvec3 direction, const PlanetConfig& config) {
    return evaluateTerrainSurface(direction, config);
}

double terrainElevation(glm::dvec3 direction, const PlanetConfig& config) {
    return sampleGeneratedTerrain(direction, config).elevation;
}

double terrainShell(double elevation) {
    return std::max(-42.0, elevation);
}

glm::dvec3 surfacePosition(glm::dvec3 direction, const PlanetConfig& config) {
    direction = glm::normalize(direction);
    return direction * (config.radius + terrainShell(terrainElevation(direction, config)));
}

glm::dvec3 surfaceNormal(glm::dvec3 direction, const PlanetConfig& config) {
    direction = glm::normalize(direction);
    const auto tangent = glm::normalize(glm::cross(direction, std::abs(direction.y) < 0.9 ? glm::dvec3(0, 1, 0) : glm::dvec3(1, 0, 0)));
    const auto bitangent = glm::cross(direction, tangent);
    const double epsilon = 1.5 / config.radius;
    const auto du = surfacePosition(direction + tangent * epsilon, config) - surfacePosition(direction - tangent * epsilon, config);
    const auto dv = surfacePosition(direction + bitangent * epsilon, config) - surfacePosition(direction - bitangent * epsilon, config);
    return glm::normalize(glm::cross(du, dv));
}

namespace {

TerrainVertex sampleVertex(glm::dvec3 direction, glm::dvec3 origin, const PlanetConfig& config, bool detailed = false) {
    direction = glm::normalize(direction);
    const auto generated = sampleGeneratedTerrain(direction, config);
    const auto surface = TerrainSurface{generated.elevation,
        sampleBiomeField(direction, generated.elevation, config, float(generated.wetness))};
    const auto position = direction * (config.radius + terrainShell(surface.elevation));
    TerrainVertex vertex;
    vertex.position = glm::vec3(position - origin);
    vertex.normal = glm::vec3(surfaceNormal(direction, config));
    vertex.elevation = float(surface.elevation);
    vertex.biomePrimary = float(std::uint8_t(surface.biome.primary));
    vertex.biomeSecondary = float(std::uint8_t(surface.biome.secondary));
    vertex.biomeShare = surface.biome.primaryShare;
    vertex.biomeEnvironment = glm::vec4(surface.biome.temperature, surface.biome.moisture, surface.biome.rugged, surface.biome.shore);
    vertex.biomeHollow = 0;
    const auto geology = sampleGeology(direction, config);
    vertex.geology = geologyProvinces(geology);
    vertex.bedrock = geologyRocks(geology);
    if (detailed) vertex.morphology = terrainMorphology(direction, config);
    vertex.climate = terrainClimate(direction, generated.wetness, config);
    vertex.erosion = glm::vec2(generated.eroded, generated.sediment);
    return vertex;
}

}

PlanetMesh buildPlanetMesh(const PlanetConfig& config, int patchesPerEdge, int segments) {
    if (patchesPerEdge < 1 || patchesPerEdge > 32 || segments < 1 || segments > 128 || config.radius <= 0)
        throw std::invalid_argument("Invalid planet mesh dimensions");
    PlanetMesh mesh;
    const int patchCount = 6 * patchesPerEdge * patchesPerEdge;
    mesh.vertices.reserve(std::size_t(patchCount) * (segments + 1) * (segments + 1));
    mesh.indices.reserve(std::size_t(patchCount) * segments * segments * 6);
    for (int face = 0; face < 6; ++face) {
        for (int py = 0; py < patchesPerEdge; ++py) {
            for (int px = 0; px < patchesPerEdge; ++px) {
                const double u0 = -1.0 + 2.0 * px / patchesPerEdge;
                const double v0 = -1.0 + 2.0 * py / patchesPerEdge;
                const double width = 2.0 / patchesPerEdge;
                TerrainPatch patch{cubeDirection(face, u0 + width / 2, v0 + width / 2) * config.radius,
                    std::uint32_t(mesh.indices.size()), std::uint32_t(segments * segments * 6)};
                const auto base = std::uint32_t(mesh.vertices.size());
                for (int y = 0; y <= segments; ++y) {
                    for (int x = 0; x <= segments; ++x) {
                        const double u = u0 + width * x / segments;
                        const double v = v0 + width * y / segments;
                        const auto dir = cubeDirection(face, u, v);
                        mesh.vertices.push_back(sampleVertex(dir, patch.origin, config));
                    }
                }
                for (int y = 0; y < segments; ++y) {
                    for (int x = 0; x < segments; ++x) {
                        const auto a = base + std::uint32_t(y * (segments + 1) + x);
                        const auto b = a + 1;
                        const auto c = a + std::uint32_t(segments + 1);
                        const auto d = c + 1;
                        mesh.indices.insert(mesh.indices.end(), {a, b, c, b, d, c});
                    }
                }
                mesh.patches.push_back(patch);
            }
        }
    }
    return mesh;
}

glm::dvec3 tileDirection(TileId tile, double x, double y) {
    if (tile.level < 0 || tile.level > 20 || tile.face < 0 || tile.face > 5)
        throw std::invalid_argument("Invalid terrain tile");
    const auto count = 1u << tile.level;
    if (tile.x >= count || tile.y >= count) throw std::invalid_argument("Tile coordinates out of range");
    return cubeDirection(tile.face, -1.0 + 2.0 * (tile.x + x) / count, -1.0 + 2.0 * (tile.y + y) / count);
}

TileId tileAtDirection(glm::dvec3 direction, int level) {
    if (level < 0 || level > 20 || !std::isfinite(glm::length(direction)) || glm::length(direction) < 1e-12)
        throw std::invalid_argument("Invalid tile lookup");
    const auto a = glm::abs(direction);
    int face;
    glm::dvec2 uv;
    if (a.x >= a.y && a.x >= a.z) {
        face = direction.x > 0 ? 0 : 1;
        uv = {direction.x > 0 ? -direction.z / a.x : direction.z / a.x, direction.y / a.x};
    } else if (a.y >= a.z) {
        face = direction.y > 0 ? 2 : 3;
        uv = {direction.x / a.y, direction.y > 0 ? -direction.z / a.y : direction.z / a.y};
    } else {
        face = direction.z > 0 ? 4 : 5;
        uv = {direction.z > 0 ? direction.x / a.z : -direction.x / a.z, direction.y / a.z};
    }
    const auto count = 1u << level;
    const auto x = std::uint32_t(std::clamp((uv.x + 1.0) * 0.5 * count, 0.0, double(count - 1)));
    const auto y = std::uint32_t(std::clamp((uv.y + 1.0) * 0.5 * count, 0.0, double(count - 1)));
    return {face, level, x, y};
}

TileId adjacentTile(TileId tile, TileEdge edge) {
    double x = 0.5, y = 0.5;
    switch (edge) {
    case TileEdge::Left: x = -0.000001; break;
    case TileEdge::Right: x = 1.000001; break;
    case TileEdge::Bottom: y = -0.000001; break;
    case TileEdge::Top: y = 1.000001; break;
    default: throw std::invalid_argument("Invalid terrain edge");
    }
    return tileAtDirection(tileDirection(tile, x, y), tile.level);
}

namespace {

std::optional<TileId> coveringLeaf(const std::set<TileId>& leaves, TileId tile) {
    for (;;) {
        if (leaves.contains(tile)) return tile;
        if (tile.level == 0) return std::nullopt;
        tile = {tile.face, tile.level - 1, tile.x / 2, tile.y / 2};
    }
}

void splitBalanced(std::set<TileId>& leaves, TileId tile, std::vector<TileId>& added) {
    if (!leaves.contains(tile)) return;
    for (int edge = 0; edge < 4; ++edge) {
        const auto neighbor = coveringLeaf(leaves, adjacentTile(tile, TileEdge(edge)));
        if (neighbor && neighbor->level < tile.level) splitBalanced(leaves, *neighbor, added);
    }
    leaves.erase(tile);
    for (std::uint32_t y = 0; y < 2; ++y) {
        for (std::uint32_t x = 0; x < 2; ++x) {
            const TileId child{tile.face, tile.level + 1, tile.x * 2 + x, tile.y * 2 + y};
            leaves.insert(child);
            added.push_back(child);
        }
    }
}

double refinementScore(TileId tile, glm::dvec3 camera, const PlanetConfig& config, double splitFactor) {
    const std::array<glm::dvec3, 6> uAxes{{{0, 0, -1}, {0, 0, 1}, {1, 0, 0}, {1, 0, 0}, {1, 0, 0}, {-1, 0, 0}}};
    const std::array<glm::dvec3, 6> vAxes{{{0, 1, 0}, {0, 1, 0}, {0, 0, -1}, {0, 0, 1}, {0, 1, 0}, {0, 1, 0}}};
    const auto normal = cubeDirection(tile.face, 0, 0);
    const double denominator = glm::dot(camera, normal);
    auto closest = tileDirection(tile);
    const double width = 2.0 / (1u << tile.level);
    double u = 0;
    double v = 0;
    bool projected = false;
    if (denominator > 0) {
        const double u0 = -1.0 + width * tile.x;
        const double v0 = -1.0 + width * tile.y;
        u = std::clamp(glm::dot(camera, uAxes[tile.face]) / denominator, u0, u0 + width);
        v = std::clamp(glm::dot(camera, vAxes[tile.face]) / denominator, v0, v0 + width);
        closest = cubeDirection(tile.face, u, v);
        projected = true;
    }
    const double elevation = terrainElevation(closest, config);
    const double distance = glm::length(camera - closest * (config.radius + std::max(0.0, elevation)));
    const double span = width * config.radius;
    double rise = 0;
    double lo = elevation;
    double hi = elevation;
    if (projected) {
        const double offsets[2][2] = {{0.5, 0.0}, {0.0, 0.5}};
        for (const auto& offset : offsets) {
            const auto shifted = cubeDirection(tile.face, std::clamp(u + width * offset[0], -1.0, 1.0), std::clamp(v + width * offset[1], -1.0, 1.0));
            if (glm::length(shifted - closest) * config.radius < 1.0) continue;
            const double sample = terrainElevation(shifted, config);
            lo = std::min(lo, sample);
            hi = std::max(hi, sample);
            rise = std::max(rise, std::abs(elevation - sample));
        }
    }
    const bool shore = lo < 24.0 && hi > -12.0;
    double error = span;
    if (shore) error = std::max(error, span * 1.5);
    if (rise > 60.0) error = std::max(error, std::min(rise * 2.0, span * 2.0));
    return error * splitFactor / std::max(1.0, distance);
}

bool refineSurfaceEdges(TerrainChunk& chunk, const PlanetConfig& config, int segments) {
    if (config.radius < 1000 || chunk.key.tile.level < 10 || segments < 8) return false;
    const double spacing = glm::length(tileDirection(chunk.key.tile, 0, 0.5) - tileDirection(chunk.key.tile, 1, 0.5))
        * config.radius / segments;
    if (spacing < 4.0 || spacing > 48.0) return false;
    if (glm::length(chunk.origin - terrainReferenceDirection(config) * config.radius) < 950.0 + spacing * segments * 1.5) return false;
    const int stride = segments + 1;
    const auto baseCount = chunk.vertices.size();
    struct Edge { double error; int x; int y; bool horizontal; };
    std::vector<Edge> candidates;
    const auto consider = [&](int x, int y, bool horizontal) {
        const int a = y * stride + x;
        const int b = horizontal ? a + 1 : a + stride;
        const auto& va = chunk.vertices[std::size_t(a)];
        const auto& vb = chunk.vertices[std::size_t(b)];
        if (std::min(va.elevation, vb.elevation) < 180.0f) return;
        const auto dir = tileDirection(chunk.key.tile, (x + (horizontal ? 0.5 : 0.0)) / segments,
            (y + (horizontal ? 0.0 : 0.5)) / segments);
        if (1.0 - std::min(glm::dot(glm::dvec3(va.normal), dir), glm::dot(glm::dvec3(vb.normal), dir)) < 0.05) return;
        const auto linear = chunk.origin + (glm::dvec3(va.position) + glm::dvec3(vb.position)) * 0.5;
        const double error = glm::length(surfacePosition(dir, config) - linear);
        if (error > std::max(0.75, spacing * 0.08)) candidates.push_back({error, x, y, horizontal});
    };
    for (int y = 2; y < segments - 1; ++y) for (int x = 1; x < segments - 1; ++x) consider(x, y, true);
    for (int y = 1; y < segments - 1; ++y) for (int x = 2; x < segments - 1; ++x) consider(x, y, false);
    if (candidates.empty()) return false;
    std::sort(candidates.begin(), candidates.end(), [](const Edge& a, const Edge& b) {
        if (a.error != b.error) return a.error > b.error;
        if (a.y != b.y) return a.y < b.y;
        if (a.x != b.x) return a.x < b.x;
        return a.horizontal < b.horizontal;
    });
    constexpr auto absent = UINT32_MAX;
    std::vector<std::uint32_t> horizontal(baseCount, absent), vertical(baseCount, absent);
    std::vector<bool> refined(std::size_t(segments) * segments);
    chunk.surfaceCoordinates.reserve(baseCount + baseCount / 4);
    for (int y = 0; y <= segments; ++y) for (int x = 0; x <= segments; ++x)
        chunk.surfaceCoordinates.emplace_back(x, y);
    const auto addVertex = [&](double x, double y) {
        const auto index = std::uint32_t(chunk.vertices.size());
        const glm::vec2 coordinate(x, y);
        chunk.vertices.push_back(sampleVertex(tileDirection(chunk.key.tile, double(coordinate.x) / segments,
            double(coordinate.y) / segments), chunk.origin, config, true));
        chunk.surfaceCoordinates.push_back(coordinate);
        return index;
    };
    std::size_t reserved = 0;
    for (const auto& edge : candidates) {
        const int first = edge.horizontal ? (edge.y - 1) * segments + edge.x : edge.y * segments + edge.x - 1;
        const int second = edge.y * segments + edge.x;
        const auto cost = std::size_t(1 + !refined[std::size_t(first)] + !refined[std::size_t(second)]);
        if (reserved + cost > baseCount / 4) continue;
        const int a = edge.y * stride + edge.x, b = edge.horizontal ? a + 1 : a + stride;
        const auto pa = chunk.origin + glm::dvec3(chunk.vertices[std::size_t(a)].position);
        const auto pb = chunk.origin + glm::dvec3(chunk.vertices[std::size_t(b)].position);
        double fraction = 0.5, error = edge.error;
        for (double step : {0.25, 0.125, 0.0625}) {
            const double start = fraction;
            for (double t : {start - step, start + step}) {
                if (t <= 0 || t >= 1) continue;
                const auto dir = tileDirection(chunk.key.tile, (edge.x + (edge.horizontal ? t : 0.0)) / segments,
                    (edge.y + (edge.horizontal ? 0.0 : t)) / segments);
                const double deviation = glm::length(surfacePosition(dir, config) - glm::mix(pa, pb, t));
                if (deviation > error) { error = deviation; fraction = t; }
            }
        }
        auto& target = edge.horizontal ? horizontal : vertical;
        target[std::size_t(edge.y * stride + edge.x)] = addVertex(edge.x + (edge.horizontal ? fraction : 0.0),
            edge.y + (edge.horizontal ? 0.0 : fraction));
        refined[std::size_t(first)] = refined[std::size_t(second)] = true;
        reserved += cost;
    }
    const auto index = [&](int x, int y) {
        if ((x == 0 && (chunk.key.stitchMask & 1)) || (x == segments && (chunk.key.stitchMask & 2))) y -= y % 2;
        if ((y == 0 && (chunk.key.stitchMask & 4)) || (y == segments && (chunk.key.stitchMask & 8))) x -= x % 2;
        return std::uint32_t(y * stride + x);
    };
    const auto triangle = [&](std::uint32_t a, std::uint32_t b, std::uint32_t c) {
        const auto ab = chunk.surfaceCoordinates[b] - chunk.surfaceCoordinates[a];
        const auto ac = chunk.surfaceCoordinates[c] - chunk.surfaceCoordinates[a];
        if (ab.x * ac.y - ab.y * ac.x > 0) chunk.indices.insert(chunk.indices.end(), {a, b, c});
    };
    chunk.cellIndexOffsets.reserve(std::size_t(segments) * segments + 1);
    for (int y = 0; y < segments; ++y) for (int x = 0; x < segments; ++x) {
        chunk.cellIndexOffsets.push_back(std::uint32_t(chunk.indices.size()));
        if (!refined[std::size_t(y * segments + x)]) {
            const auto a = index(x, y), b = index(x + 1, y), c = index(x, y + 1), d = index(x + 1, y + 1);
            if (x == segments - 1 && y == segments - 1 && (chunk.key.stitchMask & 10) == 10) {
                triangle(a, b, d); triangle(a, d, c);
            } else { triangle(a, b, c); triangle(b, d, c); }
            continue;
        }
        const std::array corners{index(x, y), index(x + 1, y), index(x + 1, y + 1), index(x, y + 1)};
        const std::array middles{horizontal[std::size_t(y * stride + x)], vertical[std::size_t(y * stride + x + 1)],
            horizontal[std::size_t((y + 1) * stride + x)], vertical[std::size_t(y * stride + x)]};
        glm::dvec2 feature(0);
        int count = 0;
        for (auto middle : middles) if (middle != absent) { feature += glm::dvec2(chunk.surfaceCoordinates[middle]); ++count; }
        feature = count > 1 ? feature / double(count) : (feature + glm::dvec2(x + 0.5, y + 0.5)) * 0.5;
        feature = glm::clamp(feature, glm::dvec2(x + 0.2, y + 0.2), glm::dvec2(x + 0.8, y + 0.8));
        const auto center = addVertex(feature.x, feature.y);
        for (std::size_t side = 0; side < 4; ++side) {
            const auto a = corners[side], b = corners[(side + 1) % 4], middle = middles[side];
            if (middle == absent) triangle(center, a, b);
            else { triangle(center, a, middle); triangle(center, middle, b); }
        }
    }
    chunk.cellIndexOffsets.push_back(std::uint32_t(chunk.indices.size()));
    return true;
}

}

std::vector<ChunkKey> selectTerrain(const PlanetConfig& config, glm::dvec3 camera, const LodSettings& settings) {
    if (config.radius <= 0 || !std::isfinite(config.radius) || !std::isfinite(glm::length(camera)) ||
        settings.minLevel < 0 || settings.minLevel > 5 || settings.maxLevel < settings.minLevel || settings.maxLevel > 20 ||
        settings.segments < 2 || settings.segments > 64 || settings.segments % 2 != 0 ||
        !std::isfinite(settings.splitFactor) || settings.splitFactor <= 0 ||
        settings.maxChunks < std::size_t(6) * (std::size_t(1) << (2 * settings.minLevel)) || settings.maxChunks > 4096)
        throw std::invalid_argument("Invalid terrain LOD settings");
    const auto cave = config.radius >= 1000 ? std::optional<CaveSite>(makeCaveSite(config)) : std::nullopt;
    const bool volumeAvailable = cave && cave->tile.level >= settings.minLevel && cave->tile.level <= settings.maxLevel;
    const bool nearCave = volumeAvailable && glm::length(camera - cave->origin) < 1500.0;
    std::set<TileId> leaves;
    std::priority_queue<std::pair<double, TileId>> candidates;
    const auto enqueue = [&](TileId tile) {
        if (tile.level >= settings.maxLevel || (volumeAvailable && tile == cave->tile)) return;
        double score = refinementScore(tile, camera, config, settings.splitFactor);
        if (nearCave && tile.face == cave->tile.face && tile.level < cave->tile.level) {
            const int shift = cave->tile.level - tile.level;
            if ((cave->tile.x >> shift) == tile.x && (cave->tile.y >> shift) == tile.y) score = 1e12;
        }
        candidates.emplace(score, tile);
    };
    const auto count = 1u << settings.minLevel;
    for (int face = 0; face < 6; ++face) {
        for (std::uint32_t y = 0; y < count; ++y) {
            for (std::uint32_t x = 0; x < count; ++x) {
                const TileId tile{face, settings.minLevel, x, y};
                leaves.insert(tile);
                enqueue(tile);
            }
        }
    }
    while (!candidates.empty() && leaves.size() + 3 <= settings.maxChunks) {
        const auto [score, tile] = candidates.top();
        candidates.pop();
        if (score <= 1.0) break;
        if (!leaves.contains(tile)) continue;
        auto proposed = leaves;
        std::vector<TileId> added;
        splitBalanced(proposed, tile, added);
        if (proposed.size() > settings.maxChunks || (volumeAvailable && leaves.contains(cave->tile) && !proposed.contains(cave->tile))) continue;
        leaves.swap(proposed);
        for (const auto child : added) if (leaves.contains(child)) enqueue(child);
    }
    std::vector<ChunkKey> result;
    result.reserve(leaves.size());
    for (const auto tile : leaves) {
        std::uint8_t mask = 0;
        for (int edge = 0; edge < 4; ++edge) {
            const auto neighbor = coveringLeaf(leaves, adjacentTile(tile, TileEdge(edge)));
            if (neighbor && neighbor->level < tile.level) mask |= std::uint8_t(1u << edge);
        }
        result.push_back({tile, mask, volumeAvailable && tile == cave->tile, settings.segments});
    }
    return result;
}

TerrainChunk buildTerrainChunk(const PlanetConfig& config, ChunkKey key) {
    return buildTerrainChunk(config, key, key.segments > 0 ? key.segments : LodSettings{}.segments);
}

TerrainChunk buildTerrainChunk(const PlanetConfig& config, ChunkKey key, int segments) {
    if (key.segments != 0 && key.segments != segments) throw std::invalid_argument("Terrain resolution does not match its cache key");
    if (key.volume) return buildVolumeChunk(config, key, segments);
    if (segments < 2 || segments > 64 || segments % 2 != 0 || key.stitchMask > 15 || config.radius <= 0)
        throw std::invalid_argument("Invalid terrain chunk dimensions");
    TerrainChunk chunk{key, tileDirection(key.tile) * config.radius, {}, {}};
    chunk.vertices.reserve(std::size_t(segments + 1) * (segments + 1));
    chunk.indices.reserve(std::size_t(segments) * segments * 6);
    for (int y = 0; y <= segments; ++y) {
        for (int x = 0; x <= segments; ++x) {
            const auto dir = tileDirection(key.tile, double(x) / segments, double(y) / segments);
            chunk.vertices.push_back(sampleVertex(dir, chunk.origin, config, key.tile.level >= 9));
        }
    }
    if (refineSurfaceEdges(chunk, config, segments)) return chunk;
    const auto index = [&](int x, int y) {
        if ((x == 0 && (key.stitchMask & 1)) || (x == segments && (key.stitchMask & 2))) y -= y % 2;
        if ((y == 0 && (key.stitchMask & 4)) || (y == segments && (key.stitchMask & 8))) x -= x % 2;
        return std::uint32_t(y * (segments + 1) + x);
    };
    const auto triangle = [&](std::uint32_t a, std::uint32_t b, std::uint32_t c) {
        const int stride = segments + 1;
        const int abx = int(b) % stride - int(a) % stride, aby = int(b) / stride - int(a) / stride;
        const int acx = int(c) % stride - int(a) % stride, acy = int(c) / stride - int(a) / stride;
        if (abx * acy - aby * acx != 0) chunk.indices.insert(chunk.indices.end(), {a, b, c});
    };
    for (int y = 0; y < segments; ++y) {
        for (int x = 0; x < segments; ++x) {
            const auto a = index(x, y), b = index(x + 1, y), c = index(x, y + 1), d = index(x + 1, y + 1);
            if (x == segments - 1 && y == segments - 1 && (key.stitchMask & 10) == 10) {
                triangle(a, b, d); triangle(a, d, c);
            } else { triangle(a, b, c); triangle(b, d, c); }
        }
    }
    return chunk;
}

}
