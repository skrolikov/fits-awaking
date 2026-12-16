#pragma once

#include "world/TerrainDensity.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <optional>
#include <span>

namespace fits {

struct GroundPoint { glm::dvec3 position; glm::dvec3 normal; double elevation; };

class GroundSampler {
public:
    GroundSampler(std::span<const std::shared_ptr<const TerrainChunk>> terrain, const PlanetConfig& config)
        : config_(config), density_(config) {
        for (const auto& chunk : terrain) { chunks_.emplace(chunk->key.tile, chunk.get()); maxLevel_ = std::max(maxLevel_, chunk->key.tile.level); }
    }

    std::optional<GroundPoint> sample(glm::dvec3 direction) const {
        auto tile = tileAtDirection(direction, maxLevel_);
        auto found = chunks_.find(tile);
        while (found == chunks_.end() && tile.level > 0) {
            tile = {tile.face, tile.level - 1, tile.x / 2, tile.y / 2};
            found = chunks_.find(tile);
        }
        if (found == chunks_.end()) return std::nullopt;
        const auto& chunk = *found->second;
        if (chunk.key.volume) {
            const auto dir = glm::normalize(direction);
            const auto baseSurface = surfacePosition(dir, config_);
            if (density_.applyCaves(baseSurface - dir * 0.25, 0.25) <= 0.05 ||
                density_.applyCaves(baseSurface - dir * 4.5, 4.5) <= 0.05) {
                return std::nullopt;
            }
            return GroundPoint{baseSurface, surfaceNormal(dir, config_), terrainElevation(dir, config_)};
        }
        const int segments = chunk.cellIndexOffsets.empty() ? int(std::sqrt(double(chunk.vertices.size()))) - 1
            : int(std::sqrt(double(chunk.cellIndexOffsets.size() - 1)));
        const int stride = segments + 1;
        const auto normal = cubeDirection(tile.face, 0, 0);
        const auto uAxis = cubeDirection(tile.face, 1, 0) * std::sqrt(2.0) - normal;
        const auto vAxis = cubeDirection(tile.face, 0, 1) * std::sqrt(2.0) - normal;
        const double denominator = glm::dot(direction, normal);
        const glm::dvec2 uv(glm::dot(direction, uAxis) / denominator, glm::dot(direction, vAxis) / denominator);
        const auto local = ((uv + 1.0) * (double(1u << tile.level) * 0.5) - glm::dvec2(tile.x, tile.y)) * double(segments);
        const int cx = std::clamp(int(local.x), 0, segments - 1), cy = std::clamp(int(local.y), 0, segments - 1);
        const auto index = [&](int x, int y) {
            if ((x == 0 && (chunk.key.stitchMask & 1)) || (x == segments && (chunk.key.stitchMask & 2))) y -= y % 2;
            if ((y == 0 && (chunk.key.stitchMask & 4)) || (y == segments && (chunk.key.stitchMask & 8))) x -= x % 2;
            return y * stride + x;
        };
        const auto triangle = [&](int a, int b, int c) -> std::optional<GroundPoint> {
            const auto coordinate = [&](int i) { return chunk.surfaceCoordinates.empty()
                ? glm::dvec2(i % stride, i / stride) : glm::dvec2(chunk.surfaceCoordinates[std::size_t(i)]); };
            const auto pa = coordinate(a), pb = coordinate(b), pc = coordinate(c);
            const auto ab = pb - pa, ac = pc - pa, ap = local - pa;
            const double determinant = ab.x * ac.y - ab.y * ac.x;
            if (std::abs(determinant) < 1e-10) return std::nullopt;
            const double v = (ap.x * ac.y - ap.y * ac.x) / determinant;
            const double w = (ab.x * ap.y - ab.y * ap.x) / determinant;
            const double u = 1.0 - v - w;
            if (u < -1e-8 || v < -1e-8 || w < -1e-8) return std::nullopt;
            const auto& va = chunk.vertices[a]; const auto& vb = chunk.vertices[b]; const auto& vc = chunk.vertices[c];
            return GroundPoint{chunk.origin + glm::dvec3(va.position) * u + glm::dvec3(vb.position) * v + glm::dvec3(vc.position) * w,
                glm::normalize(glm::dvec3(va.normal) * u + glm::dvec3(vb.normal) * v + glm::dvec3(vc.normal) * w),
                va.elevation * u + vb.elevation * v + vc.elevation * w};
        };
        const auto cell = [&](int x, int y) -> std::optional<GroundPoint> {
            if (chunk.cellIndexOffsets.empty()) {
                if (x == segments - 1 && y == segments - 1 && (chunk.key.stitchMask & 10) == 10) {
                    if (auto p = triangle(index(x, y), index(x + 1, y), index(x + 1, y + 1))) return p;
                    return triangle(index(x, y), index(x + 1, y + 1), index(x, y + 1));
                }
                if (auto p = triangle(index(x, y), index(x + 1, y), index(x, y + 1))) return p;
                return triangle(index(x + 1, y), index(x + 1, y + 1), index(x, y + 1));
            }
            const auto n = std::size_t(y * segments + x);
            for (auto i = chunk.cellIndexOffsets[n]; i < chunk.cellIndexOffsets[n + 1]; i += 3)
                if (auto p = triangle(int(chunk.indices[i]), int(chunk.indices[i + 1]), int(chunk.indices[i + 2]))) return p;
            return std::nullopt;
        };
        if (auto p = cell(cx, cy)) return p;
        for (int y = std::max(0, cy - 1); y <= std::min(segments - 1, cy + 1); ++y) {
            for (int x = std::max(0, cx - 1); x <= std::min(segments - 1, cx + 1); ++x) {
                if (auto p = cell(x, y)) return p;
            }
        }
        return std::nullopt;
    }

private:
    const PlanetConfig& config_;
    TerrainDensity density_;
    std::map<TileId, const TerrainChunk*> chunks_;
    int maxLevel_ = 0;
};

}
