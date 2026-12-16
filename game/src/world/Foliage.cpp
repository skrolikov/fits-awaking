#include "world/Foliage.h"
#include "world/GroundSampler.h"
#include "world/Forest.h"
#include "world/TerrainDensity.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <deque>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>

namespace fits {
namespace {

std::uint64_t mix(std::uint64_t value) {
    value = (value ^ (value >> 30)) * 0xbf58476d1ce4e5b9ull;
    value = (value ^ (value >> 27)) * 0x94d049bb133111ebull;
    return value ^ (value >> 31);
}

double random(std::uint64_t id, std::uint32_t seed, std::uint64_t channel) {
    return double(mix(id ^ (std::uint64_t(seed) << 32) ^ channel) >> 40) / 16777216.0;
}

std::vector<TileId> nearbyCells(glm::dvec3 center, double radius, double planetRadius, int level) {
    const auto first = tileAtDirection(center, level);
    std::deque<TileId> pending{first};
    std::set<TileId> seen{first};
    std::vector<std::pair<double, TileId>> ordered;
    const auto surfaceCenter = glm::normalize(center) * planetRadius;
    const double margin = planetRadius * 3.0 / (1u << level);
    while (!pending.empty()) {
        const auto tile = pending.front(); pending.pop_front();
        const double distance = glm::length(tileDirection(tile) * planetRadius - surfaceCenter);
        if (distance > radius + margin) continue;
        ordered.emplace_back(distance, tile);
        for (int edge = 0; edge < 4; ++edge) {
            const auto neighbor = adjacentTile(tile, TileEdge(edge));
            if (seen.size() < 8192 && seen.insert(neighbor).second) pending.push_back(neighbor);
        }
    }
    std::sort(ordered.begin(), ordered.end());
    std::vector<TileId> result;
    result.reserve(ordered.size());
    for (const auto& [distance, tile] : ordered) result.push_back(tile);
    return result;
}

}

float forestCoverage(glm::dvec3 direction, const PlanetConfig& config) {
    const double elevation = terrainElevation(direction, config);
    const double slope = 1.0 - std::max(0.0, glm::dot(surfaceNormal(direction, config), glm::normalize(direction)));
    return float(sampleClimate(direction, elevation, slope, config).forestDensity);
}

std::shared_ptr<const FoliageSnapshot> buildFoliage(const PlanetConfig& config, glm::dvec3 camera,
    std::span<const std::shared_ptr<const TerrainChunk>> terrain, const FoliageSettings& settings, std::stop_token stop) {
    if (stop.stop_requested()) return {};
    if (!std::isfinite(settings.treeRadius) || !std::isfinite(settings.grassRadius) || settings.treeRadius < 1 || settings.treeRadius > 3000 ||
        settings.grassRadius < 1 || settings.grassRadius > 520 || settings.maxTrees > 100000 || settings.maxGrass > 100000)
        throw std::invalid_argument("Invalid foliage budgets");
    auto result = std::make_shared<FoliageSnapshot>();
    result->origin = camera;
    const double clearance = glm::length(camera) - glm::length(surfacePosition(camera, config));
    if (clearance > 5000 || clearance < -100 || terrain.empty()) return result;
    const auto cave = makeCaveSite(config);
    const TerrainDensity caves(config);
    GroundSampler ground(terrain, config);
    const int treeLevel = std::clamp(int(std::ceil(std::log2(config.radius / 160.0))), 0, 15);
    const bool wideForest = settings.treeRadius >= 2500.0;
    const double treeRadius = wideForest ? 5600.0 : (settings.treeRadius >= 1000.0 ? 3800.0 : std::min(settings.treeRadius, 2800.0));
    constexpr int treeGrid = 18;
    for (const bool grass : {false, true}) {
        if (grass && clearance > 800) continue;
        const int passes = grass ? 3 : 2;
        for (int pass = 0; pass < passes; ++pass) {
        const bool understory = !grass && pass == 1;
        if (understory && clearance > 800.0) continue;
        const int level = treeLevel + (grass ? (pass == 0 ? 6 : pass == 1 ? 4 : 3) : (understory ? 2 : 0));
        const int grid = grass ? (pass == 0 ? 5 : pass == 1 ? 4 : 3) : (understory ? 7 : treeGrid);
        const double radius = grass
            ? (pass == 0 ? std::min(48.0, settings.grassRadius) : pass == 1 ? std::min(120.0, settings.grassRadius) : std::min(420.0, settings.grassRadius))
            : (understory ? std::min(180.0, settings.treeRadius) : treeRadius);
        const double inner = grass ? (pass == 0 ? 0.0 : pass == 1 ? std::min(40.0, settings.grassRadius) : std::min(100.0, settings.grassRadius)) : 0.0;
        if (radius <= inner) continue;
        const auto treeBudget = wideForest ? std::min<std::size_t>(96000, std::size_t(double(settings.maxTrees) * 2.2)) : settings.maxTrees;
        const auto limit = grass ? settings.maxGrass : treeBudget;
        const auto reserve = clearance <= 800.0 ? std::min(std::size_t(2000), limit / 8) : std::size_t(0);
        const auto passLimit = !grass ? (understory ? limit : limit - reserve) : pass == 0 ? std::min(limit, std::size_t(14000)) : pass == 1 ? std::min(limit, std::size_t(26000)) : limit;
        auto& count = grass ? result->grass : result->trees;
        const glm::dvec3 searchOrigin = camera;
        const auto searchSurfaceCenter = glm::normalize(searchOrigin) * config.radius;
        for (const auto cell : nearbyCells(searchOrigin, radius, config.radius, level)) {
            if (stop.stop_requested()) return {};
            if (count >= passLimit) break;
            struct Key { std::uint8_t subCell; std::uint8_t species; std::uint8_t variant; auto operator<=>(const Key&) const = default; };
            struct PendingItem { FoliageInstance instance; std::uint64_t id; glm::dvec3 worldPos; };
            std::map<Key, std::vector<PendingItem>> buckets;
            const auto placementSeed = subsystemSeed(config.seed, cell, WorldSubsystem::Vegetation);
                for (int y = 0; y < grid && count < passLimit; ++y) {
                for (int x = 0; x < grid && count < passLimit; ++x) {
                    const auto gx = std::uint64_t(cell.x) * grid + x, gy = std::uint64_t(cell.y) * grid + y;
                    const std::uint64_t id = (grass ? 1ull << 63 : 0) | (understory ? 1ull << 59 : 0) | (std::uint64_t(cell.face) << 60) | (gx << 30) | gy;
                    const double chance = random(id, placementSeed, 17);
                    const double jitter = grass ? 0.75 : 0.85;
                    const double u = (x + 0.5 + (random(id, placementSeed, 31) - 0.5) * jitter) / grid;
                    const double v = (y + 0.5 + (random(id, placementSeed, 47) - 0.5) * jitter) / grid;
                    const auto up = tileDirection(cell, u, v);
                    const double surfDist = glm::length(up * config.radius - searchSurfaceCenter);
                    if (surfDist < inner || surfDist > radius) continue;
                    const double distanceThinning = grass || understory ? 1.0 : glm::mix(1.0, 0.24, glm::smoothstep(700.0, 2400.0, surfDist));
                    if (!grass && random(id, placementSeed, 107) > distanceThinning) continue;
                    const auto point = ground.sample(up);
                    if (!point || glm::dot(point->normal, up) < (grass ? 0.62 : 0.56)) continue;
                    const double slope = 1.0 - std::max(0.0, glm::dot(point->normal, up));
                    if (grass && point->elevation < 1.0) continue;
                    if (!grass && point->elevation < 8.0) continue;
                    const auto climate = sampleClimate(up, point->elevation, slope, config);
                    if (grass && climate.grassCover < 0.04) continue;
                    if (!grass && climate.forestDensity < 0.02) continue;
                    const auto forest = sampleForestPattern(point->position, config, understory);
                    if (understory && climate.forestDensity < 0.25) continue;
                    const double forestBoost = 1.0 + glm::smoothstep(0.35, 0.75, climate.forestDensity) * 0.55;
                    const double treeDensity = understory ? climate.forestDensity * forest.understory * 0.70
                        : std::min(1.0, climate.forestDensity * forestBoost * (0.12 + 0.88 * forest.canopy));
                    const double meadow = 1.0 - forest.canopy;
                    const double density = grass
                        ? (0.72 + 0.24 * (1.0 - climate.forestDensity * 0.4) * (0.55 + 0.45 * meadow)) * climate.grassCover
                        : treeDensity;
                    if (chance > density) continue;
                    const double caveDistance = glm::length(point->position - cave.origin);
                    if (!grass && chance > glm::smoothstep(32.0, 52.0, caveDistance)) continue;
                    int grassSpecies = 0;
                    if (grass) {
                        const double roll = random(id, placementSeed, 91);
                        const float dry = climate.biome.weights[std::size_t(BiomeId::Spires)]
                            + climate.biome.weights[std::size_t(BiomeId::Redlands)]
                            + climate.biome.weights[std::size_t(BiomeId::Ashlands)]
                            + climate.biome.weights[std::size_t(BiomeId::Steppe)]
                            + climate.biome.weights[std::size_t(BiomeId::Savanna)] * 0.75f
                            + climate.biome.weights[std::size_t(BiomeId::Dunes)]
                            + climate.biome.weights[std::size_t(BiomeId::StoneDesert)]
                            + climate.biome.weights[std::size_t(BiomeId::Sunfields)] * 0.65f;
                        if (climate.temperature < 0.15 || climate.moisture < 0.28 || dry > 0.5f)
                            grassSpecies = roll < 0.34 ? 4 : roll < 0.58 ? 2 : roll < 0.80 ? 1 : roll < 0.92 ? 0 : 3;
                        else if (climate.moisture > 0.42 && slope < 0.28)
                            grassSpecies = roll < 0.48 ? 0 : roll < 0.72 ? 1 : roll < 0.86 ? 2 : roll < 0.95 ? 3 : 4;
                        else
                            grassSpecies = roll < 0.30 ? 0 : roll < 0.54 ? 1 : roll < 0.72 ? 2 : roll < 0.88 ? 3 : 4;
                    }
                    constexpr int grassVariants[] = {8, 8, 6, 8, 5};
                    const auto species = grass ? TreeSpecies(grassSpecies) : (understory && random(id, placementSeed, 109) < 0.35
                        ? TreeSpecies::Bush : pickSpecies(climate, random(id, placementSeed, 53)));
                    const auto variant = grass ? std::uint8_t(random(id, placementSeed, 97) * grassVariants[grassSpecies])
                        : std::uint8_t(mix(id ^ placementSeed) % TreeLibrary::kVariants);
                    float heightMin = 16.0f;
                    float heightSpan = 10.0f;
                    if (species == TreeSpecies::Bush) { heightMin = 4.5f; heightSpan = 3.0f; }
                    else if (species == TreeSpecies::Pine) { heightMin = 22.0f; heightSpan = 14.0f; }
                    else if (species == TreeSpecies::Fir) { heightMin = 12.0f; heightSpan = 9.0f; }
                    else if (species == TreeSpecies::Birch || species == TreeSpecies::Aspen) { heightMin = 11.0f; heightSpan = 8.0f; }
                    else if (species == TreeSpecies::Oak || species == TreeSpecies::Ash) { heightMin = 14.0f; heightSpan = 11.0f; }
                    const float scale = grass ? (grassSpecies == 3 ? float(0.95 + random(id, placementSeed, 61) * 0.35) : float(1.25 + random(id, placementSeed, 61) * 0.7))
                        : (understory ? float((species == TreeSpecies::Bush ? 0.85 : 2.0) + random(id, placementSeed, 61) * (species == TreeSpecies::Bush ? 1.9 : 3.0))
                            : float((heightMin + random(id, placementSeed, 61) * heightSpan) * climate.treeHeight));
                    const float yaw = float(random(id, placementSeed, 79));
                    const float lean = float((random(id, placementSeed, 83) - 0.5) * 0.18);
                    const auto position = point->position - up * (grass ? 0.03 : 0.2);
                    if (caves.applyCaves(position - up * 0.2, 0.25) <= 0.05) continue;
                    const std::uint8_t subCell = grass ? 0 : std::uint8_t((y / 6) * 4 + (x / 6));
                    const Key key{subCell, std::uint8_t(species), variant};
                    buckets[key].push_back({
                        {glm::vec4(glm::vec3(position - result->origin), scale),
                         glm::vec4(glm::vec3(up), yaw),
                         glm::vec4(lean, float(species), float(variant), grass ? 1.0f : 0.0f)},
                        id,
                        position});
                    ++count;
                    if (understory) ++result->understory;
                }
            }
            for (const auto& [key, items] : buckets) {
                if (items.empty()) continue;
                const auto first = std::uint32_t(result->instances.size());
                glm::dvec3 batchCenter(0);
                for (const auto& item : items) {
                    result->instances.push_back(item.instance);
                    result->ids.push_back(item.id);
                    batchCenter += item.worldPos;
                }
                batchCenter /= double(items.size());
                const auto center = glm::vec3(batchCenter - result->origin);
                float extent = 0;
                float height = 0;
                for (std::uint32_t n = first; n < first + items.size(); ++n) {
                    extent = std::max(extent, glm::length(glm::vec3(result->instances[n].positionScale) - center) + result->instances[n].positionScale.w * (grass ? 1.8f : 1.2f));
                    height = std::max(height, result->instances[n].positionScale.w);
                }
                result->batches.push_back({center, extent, first, std::uint32_t(items.size()), key.species, key.variant, grass, height});
            }
        }
        }
    }
    return result;
}

ViewFrustum::ViewFrustum(const glm::mat4& viewProjection) {
    const auto rows = glm::transpose(viewProjection);
    const glm::vec4 raw[]{rows[3] + rows[0], rows[3] - rows[0], rows[3] + rows[1], rows[3] - rows[1], rows[2], rows[3] - rows[2]};
    for (int plane = 0; plane < 6; ++plane) {
        const float length = std::max(glm::length(glm::vec3(raw[plane])), 1.0e-8f);
        planes[std::size_t(plane)] = raw[plane] / length;
    }
}

bool ViewFrustum::containsSphere(glm::vec3 center, float radius) const {
    for (const auto plane : planes)
        if (glm::dot(plane, glm::vec4(center, 1)) < -radius) return false;
    return true;
}

bool visibleSphere(const glm::mat4& viewProjection, glm::vec3 center, float radius) {
    return ViewFrustum(viewProjection).containsSphere(center, radius);
}

}
