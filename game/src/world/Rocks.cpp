#include "world/Rocks.h"
#include "world/Geology.h"
#include "world/GroundSampler.h"
#include "world/SurfaceMorphology.h"
#include "world/TerrainMaterial.h"
#include "world/WorldGeneration.h"
#include "world/ClimateField.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <deque>
#include <set>

namespace fits {
namespace {

std::uint64_t scramble(std::uint64_t value) {
    value = (value ^ (value >> 30)) * 0xbf58476d1ce4e5b9ull;
    value = (value ^ (value >> 27)) * 0x94d049bb133111ebull;
    return value ^ (value >> 31);
}

double random(std::uint64_t id, std::uint64_t channel) {
    return double(scramble(id + channel * 0x9e3779b97f4a7c15ull) >> 40) / 16777216.0;
}

struct Plane { glm::dvec3 normal; double distance; };

std::vector<TileId> cellsNear(glm::dvec3 direction, double radius, const PlanetConfig& config, int level) {
    const auto first = tileAtDirection(direction, level);
    std::deque<TileId> pending{first};
    std::set<TileId> seen{first};
    std::vector<std::pair<double, TileId>> ordered;
    const auto origin = glm::normalize(direction) * config.radius;
    const double margin = config.radius * 3.0 / double(1u << level);
    while (!pending.empty()) {
        const auto tile = pending.front(); pending.pop_front();
        const double distance = glm::length(tileDirection(tile) * config.radius - origin);
        if (distance > radius + margin) continue;
        ordered.emplace_back(distance, tile);
        for (int edge = 0; edge < 4; ++edge) {
            const auto next = adjacentTile(tile, TileEdge(edge));
            if (seen.size() < 8192 && seen.insert(next).second) pending.push_back(next);
        }
    }
    std::sort(ordered.begin(), ordered.end());
    std::vector<TileId> result;
    for (const auto& [distance, tile] : ordered) result.push_back(tile);
    return result;
}

}

RockMesh buildRockShape(std::uint32_t seed, int rockType) {
    const glm::dvec3 aspect = rockType == 1 ? glm::dvec3(1.15, 0.62, 0.85) :
        rockType == 3 ? glm::dvec3(0.8, 1.0, 0.85) : glm::dvec3(1.0, 0.85, 0.9);
    glm::dvec3 extents;
    for (int axis = 0; axis < 3; ++axis) extents[axis] = aspect[axis] * (0.43 + random(seed, std::uint64_t(axis)) * 0.18);
    std::vector<Plane> planes;
    std::uint64_t channel = 10;
    for (int x = -1; x <= 1; ++x) {
        for (int y = -1; y <= 1; ++y) {
            for (int z = -1; z <= 1; ++z) {
                if (x == 0 && y == 0 && z == 0) continue;
                const auto jitter = glm::dvec3(random(seed, channel), random(seed, channel + 1), random(seed, channel + 2)) - 0.5;
                const auto normal = glm::normalize(glm::dvec3(x, y, z) + jitter * 0.8);
                const double support = glm::length(normal * extents);
                planes.push_back({normal, support * (0.78 + random(seed, channel + 3) * 0.28)});
                channel += 4;
            }
        }
    }
    std::vector<glm::dvec3> points;
    for (std::size_t i = 0; i < planes.size(); ++i) {
        for (std::size_t j = i + 1; j < planes.size(); ++j) {
            for (std::size_t k = j + 1; k < planes.size(); ++k) {
                const auto& a = planes[i]; const auto& b = planes[j]; const auto& c = planes[k];
                const double determinant = glm::dot(a.normal, glm::cross(b.normal, c.normal));
                if (std::abs(determinant) < 1e-9) continue;
                const auto p = (a.distance * glm::cross(b.normal, c.normal) + b.distance * glm::cross(c.normal, a.normal)
                    + c.distance * glm::cross(a.normal, b.normal)) / determinant;
                if (std::any_of(planes.begin(), planes.end(), [&](const auto& plane) { return glm::dot(plane.normal, p) > plane.distance + 1e-8; })) continue;
                if (std::none_of(points.begin(), points.end(), [&](const auto& other) { return glm::length(p - other) < 1e-7; })) points.push_back(p);
            }
        }
    }
    RockMesh result;
    for (const auto& plane : planes) {
        std::vector<glm::dvec3> face;
        for (const auto& point : points) if (std::abs(glm::dot(plane.normal, point) - plane.distance) < 1e-7) face.push_back(point);
        if (face.size() < 3) continue;
        glm::dvec3 center(0);
        for (const auto& point : face) center += point / double(face.size());
        const auto axis = glm::normalize(glm::cross(std::abs(plane.normal.y) < 0.9 ? glm::dvec3(0, 1, 0) : glm::dvec3(1, 0, 0), plane.normal));
        const auto across = glm::cross(plane.normal, axis);
        std::sort(face.begin(), face.end(), [&](const auto& a, const auto& b) {
            return std::atan2(glm::dot(a - center, across), glm::dot(a - center, axis))
                < std::atan2(glm::dot(b - center, across), glm::dot(b - center, axis));
        });
        const auto first = std::uint32_t(result.vertices.size());
        for (const auto& point : face) result.vertices.push_back({glm::vec3(point), glm::vec3(plane.normal)});
        for (std::uint32_t i = 1; i + 1 < face.size(); ++i) result.indices.insert(result.indices.end(), {first, first + i, first + i + 1});
    }
    return result;
}

std::shared_ptr<const RockField> buildRockField(const PlanetConfig& config, glm::dvec3 camera,
    std::span<const std::shared_ptr<const TerrainChunk>> terrain, std::stop_token stop) {
    if (stop.stop_requested()) return {};
    auto result = std::make_shared<RockField>();
    const auto radial = glm::normalize(camera);
    result->origin = tileDirection(tileAtDirection(radial, 10)) * config.radius;
    const double clearance = glm::length(camera) - glm::length(surfacePosition(radial, config));
    if (clearance < -1.0 || clearance > 1400.0 || std::none_of(terrain.begin(), terrain.end(), [](const auto& chunk) { return chunk->key.tile.level >= 10; })) return result;
    GroundSampler ground(terrain, config);
    static thread_local std::uint32_t shapeSeed = ~0u;
    static thread_local bool shapesReady = false;
    static thread_local std::array<std::array<RockMesh, 8>, 4> shapes;
    if (!shapesReady || shapeSeed != config.seed) {
        for (int type = 0; type < 4; ++type) for (int variant = 0; variant < 8; ++variant)
            shapes[std::size_t(type)][std::size_t(variant)] = buildRockShape(config.seed + std::uint32_t(type * 97 + variant * 13), type);
        shapeSeed = config.seed;
        shapesReady = true;
    }
    const auto caveDirection = terrainReferenceDirection(config);
    constexpr std::size_t byteBudget = 2 * 1024 * 1024;
    for (int band = 0; band < 2; ++band) {
        const bool outcrop = band == 0;
        const double radius = outcrop ? 1500.0 : 280.0;
        const double cellMeters = outcrop ? 78.0 : 10.0;
        const int level = std::clamp(int(std::ceil(std::log2(config.radius * 2.0 / cellMeters))), 1, 22);
        std::size_t bandCount = 0;
        for (const auto cell : cellsNear(radial, radius, config, level)) {
            if (stop.stop_requested()) return {};
            if (bandCount >= (outcrop ? 48u : 300u)) break;
            const auto id = scramble((std::uint64_t(cell.face) << 60) ^ (std::uint64_t(cell.level) << 54)
                ^ (std::uint64_t(cell.x) << 27) ^ cell.y ^ (std::uint64_t(config.seed) << 16) ^ std::uint64_t(band));
            if (random(id, 0) > (outcrop ? 0.75 : 0.48)) continue;
            const auto direction = tileDirection(cell, 0.12 + random(id, 1) * 0.76, 0.12 + random(id, 2) * 0.76);
            if (glm::length((direction - radial) * config.radius) > radius
                || glm::length((direction - caveDirection) * config.radius) < 100.0) continue;
            const auto point = ground.sample(direction);
            if (!point) continue;
            const auto generated = sampleGeneratedTerrain(direction, config);
            if (generated.elevation < -1.0) continue;
            const auto normal = surfaceNormal(direction, config);
            const float slope = float(1.0 - std::max(0.0, glm::dot(normal, direction)));
            if (slope > 0.72f) continue;
            const auto geology = sampleGeology(direction, config);
            const auto shape = sampleSurfaceMorphology(direction, config);
            const float exposure = std::clamp(0.12f - shape.concavity * 0.55f + slope * 1.8f + shape.talus * 0.9f + float(geology.fracture) * 0.2f, 0.0f, 1.0f);
            if (outcrop && (exposure < 0.42f || (slope < 0.06f && (shape.concavity > -0.35f || shape.roughness < 0.35f)))) continue;
            if (random(id, 3) > exposure * 0.8 + 0.15) continue;
            const auto climate = sampleClimateField(direction, generated.elevation, config);
            const float landform = std::clamp(0.65f - float(microElevation(direction, config)) * 0.07f, 0.0f, 1.0f);
            float soil = surfaceSoilDepth(slope, landform, float(climate.moisture), float(generated.sediment), float(generated.eroded), float(geology.volcanism));
            soil = surfaceRegolithDepth(soil, slope, shape.concavity, shape.talus);
            if (outcrop && soil > 0.30f) continue;
            const double size = outcrop ? 4.0 + std::pow(random(id, 4), 1.5) * 16.0 : 0.45 + std::pow(random(id, 4), 0.7) * 3.0;
            if (size * 0.4 - soil < 0.10 || generated.waterDepth > size * 0.35) continue;
            const int type = int(std::max_element(geology.rockWeights.begin(), geology.rockWeights.end()) - geology.rockWeights.begin());
            const auto up = outcrop ? direction : glm::normalize(glm::mix(direction, point->normal, 0.7));
            const auto east = glm::normalize(glm::cross(std::abs(up.y) < 0.95 ? glm::dvec3(0, 1, 0) : glm::dvec3(1, 0, 0), up));
            const auto north = glm::cross(east, up);
            const double angle = outcrop ? random(config.seed + std::uint32_t(geology.plate), 8) * 6.283185307179586 : random(id, 8) * 6.283185307179586;
            const glm::dmat3 basis(east * std::cos(angle) + north * std::sin(angle), up, north * std::cos(angle) - east * std::sin(angle));
            const auto center = point->position - up * (size * 0.10 + std::min(double(soil), size * 0.30));
            const auto placementStart = result->placements.size();
            for (int piece = 0; piece < (outcrop ? 3 : 1); ++piece) {
                const auto pieceId = piece == 0 ? id : scramble(id + std::uint64_t(piece) * 0x632be59bd9b4e019ull);
                const auto& mesh = shapes[std::size_t(type)][std::size_t(pieceId % 8)];
                const auto bytes = (result->mesh.vertices.size() + mesh.vertices.size()) * sizeof(RockVertex)
                    + (result->mesh.indices.size() + mesh.indices.size()) * sizeof(std::uint32_t);
                if (bytes > byteBudget) break;
                const double pieceSize = piece == 0 ? size : size * (0.55 + random(pieceId, 51) * 0.25);
                const auto offset = piece == 0 ? glm::dvec3(0) : basis * glm::dvec3((piece == 1 ? -0.30 : 0.35) * size,
                    -size * 0.08, (random(pieceId, 52) - 0.5) * size * 0.45);
                auto pieceGround = point->position;
                if (piece > 0) {
                    const auto footing = ground.sample(glm::normalize(point->position + offset));
                    if (!footing) continue;
                    pieceGround = footing->position;
                }
                const auto pieceCenter = piece == 0 ? center : pieceGround - up * (pieceSize * 0.10 + std::min(double(soil), pieceSize * 0.30));
                const auto first = std::uint32_t(result->mesh.vertices.size());
                for (const auto& source : mesh.vertices) {
                    const auto world = pieceCenter + basis * glm::dvec3(source.position) * pieceSize;
                    result->mesh.vertices.push_back({glm::vec3(world - result->origin), glm::vec3(basis * glm::dvec3(source.normal)),
                        float(glm::length(world) - config.radius), geologyRocks(geology), float(generated.wetness)});
                }
                for (const auto index : mesh.indices) result->mesh.indices.push_back(first + index);
                result->placements.push_back({pieceId, pieceGround, pieceCenter, pieceSize, outcrop});
            }
            if (result->placements.size() > placementStart) {
                result->outcrops += outcrop;
                ++bandCount;
            }
        }
    }
    return result;
}

}
