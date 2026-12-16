#include "world/WorldGeneration.h"
#include "world/Watershed.h"
#include "world/ClimateField.h"
#include "world/Erosion.h"
#include "world/Geology.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <memory>
#include <vector>

namespace fits {

glm::dvec3 GenerationRegion::direction(glm::dvec2 point, const PlanetConfig& config) const {
    const auto p = point + center;
    return glm::normalize(up * config.radius + east * p.x + north * p.y);
}

glm::dvec2 GenerationRegion::local(glm::dvec3 direction, const PlanetConfig& config) const {
    const double denominator = glm::dot(direction, up);
    if (denominator <= 0.0) return glm::dvec2(std::numeric_limits<double>::infinity());
    return glm::dvec2(glm::dot(direction, east), glm::dot(direction, north)) * (config.radius / denominator) - center;
}

GenerationRegion generationRegion(const PlanetConfig& config) {
    const auto up = terrainReferenceDirection(config);
    const auto east = glm::normalize(glm::cross(glm::dvec3(0, 1, 0), up));
    const glm::dvec2 axis(-0.8848, 0.4659);
    return {up, east, glm::normalize(glm::cross(east, up)), axis * 5200.0 + glm::dvec2(-axis.y, axis.x) * 2600.0};
}

namespace {

struct RegionalSurvey {
    std::vector<double> rainfall;
    ErosionResult erosion;
};

RegionalSurvey buildSurvey(const GenerationRegion& region, const PlanetConfig& config) {
    RegionalSurvey survey;
    std::vector<double> heights, hardness, mobility;
    const auto count = std::size_t(region.size * region.size);
    heights.reserve(count);
    hardness.reserve(count);
    mobility.reserve(count);
    survey.rainfall.reserve(count);
    for (int y = 0; y < region.size; ++y) {
        for (int x = 0; x < region.size; ++x) {
            const auto dir = region.direction(glm::dvec2(x - region.size / 2, y - region.size / 2) * region.cellMeters, config);
            const double elevation = baseTerrainElevation(dir, config);
            const double edge = double(std::min({x, y, region.size - 1 - x, region.size - 1 - y}));
            const double distance = glm::length(dir - region.up) * config.radius;
            heights.push_back(elevation);
            hardness.push_back(sampleGeology(dir, config).hardness);
            mobility.push_back(glm::smoothstep(0.0, 8.0, edge) * glm::smoothstep(380.0, 950.0, distance)
                * glm::smoothstep(0.0, 80.0, elevation));
            survey.rainfall.push_back(sampleClimateField(dir, elevation, config).rainfall);
        }
    }
    survey.erosion = erodeTerrain(region.size, region.cellMeters, heights, survey.rainfall, hardness, mobility);
    return survey;
}

struct RiverSegment {
    glm::dvec2 origin{};
    glm::dvec2 delta{};
    double inverseLengthSquared = 0;
    double level = 0;
    double levelDelta = 0;
    double width = 0;
    double depth = 0;
};

struct DrainageNeighborhood {
    std::array<int, 16> segments{};
    int count = 0;
    double lakeLevel = std::numeric_limits<double>::infinity();
};

struct RegionalDrainage {
    RegionalSurvey survey;
    Watershed basin;
    std::vector<RiverSegment> segments;
    std::vector<DrainageNeighborhood> neighborhoods;

    RegionalDrainage(const GenerationRegion& region, const PlanetConfig& config)
        : survey(buildSurvey(region, config)), basin(region.size, region.cellMeters, survey.erosion.heights, survey.rainfall) {
        const int size = region.size;
        const double threshold = region.cellMeters * region.cellMeters * 48.0;
        segments.resize(std::size_t(size * size));
        neighborhoods.resize(std::size_t((size - 1) * (size - 1)));
        for (int y = 0; y < size; ++y) {
            for (int x = 0; x < size; ++x) {
                const auto& cell = basin.cell(x, y);
                if (cell.downstream < 0 || cell.ocean || cell.runoffArea < threshold) continue;
                auto& segment = segments[std::size_t(y * size + x)];
                const int nx = cell.downstream % size, ny = cell.downstream / size;
                segment.origin = glm::dvec2(x, y);
                segment.delta = glm::dvec2(nx - x, ny - y);
                segment.inverseLengthSquared = 1.0 / glm::dot(segment.delta, segment.delta);
                segment.level = cell.spill;
                segment.levelDelta = basin.cell(nx, ny).spill - cell.spill;
                segment.width = std::clamp(26.0 + std::sqrt(cell.runoffArea) * 0.004, 32.0, 42.0);
                segment.depth = std::clamp(1.0 + std::sqrt(cell.runoffArea) * 0.001, 1.5, 5.0);
            }
        }
        for (int y = 0; y < size - 1; ++y) {
            for (int x = 0; x < size - 1; ++x) {
                auto& neighborhood = neighborhoods[std::size_t(y * (size - 1) + x)];
                for (int oy = 0; oy <= 1; ++oy) {
                    for (int ox = 0; ox <= 1; ++ox) {
                        const auto& cell = basin.cell(x + ox, y + oy);
                        if (!cell.ocean && cell.spill - cell.bed > 0.25 && cell.runoffArea > 0.0)
                            neighborhood.lakeLevel = std::min(neighborhood.lakeLevel, cell.spill);
                    }
                }
                for (int ny = std::max(0, y - 1); ny <= std::min(size - 1, y + 2); ++ny) {
                    for (int nx = std::max(0, x - 1); nx <= std::min(size - 1, x + 2); ++nx) {
                        const int i = ny * size + nx;
                        if (segments[std::size_t(i)].width > 0.0)
                            neighborhood.segments[std::size_t(neighborhood.count++)] = i;
                    }
                }
            }
        }
    }
};

const RegionalDrainage& regionalWatershed(const GenerationRegion& region, const PlanetConfig& config) {
    static thread_local std::unique_ptr<RegionalDrainage> cached;
    static thread_local PlanetConfig cachedConfig;
    if (!cached || cachedConfig.seed != config.seed || cachedConfig.radius != config.radius) {
        cached = std::make_unique<RegionalDrainage>(region, config);
        cachedConfig = config;
    }
    return *cached;
}

}

ErosionResult generateRegionalErosion(const PlanetConfig& config) {
    return regionalWatershed(generationRegion(config), config).survey.erosion;
}

GeneratedTerrain sampleGeneratedTerrain(glm::dvec3 direction, const PlanetConfig& config) {
    direction = glm::normalize(direction);
    GeneratedTerrain result;
    result.elevation = baseTerrainElevation(direction, config);
    const auto region = generationRegion(config);
    const auto point = region.local(direction, config) / region.cellMeters + double(region.size / 2);
    const double edge = std::min({point.x, point.y, region.size - 1.0 - point.x, region.size - 1.0 - point.y});
    if (!(edge > 0.0)) return result;
    const double caveDistance = glm::length(direction - region.up) * config.radius;
    const double coverage = glm::smoothstep(0.0, 8.0, edge) * glm::smoothstep(380.0, 950.0, caveDistance);
    if (coverage == 0.0) return result;
    const auto& drainage = regionalWatershed(region, config);
    const int ix = int(std::floor(point.x)), iy = int(std::floor(point.y));
    const auto& neighborhood = drainage.neighborhoods[std::size_t(iy * (region.size - 1) + ix)];
    const double tx = point.x - ix, ty = point.y - iy;
    const auto interpolate = [&](const std::vector<double>& values) {
        const auto i = std::size_t(iy * region.size + ix);
        return glm::mix(glm::mix(values[i], values[i + 1], tx),
            glm::mix(values[i + region.size], values[i + region.size + 1], tx), ty);
    };
    const auto& erosion = drainage.survey.erosion;
    result.elevation += interpolate(erosion.heightDelta) * coverage;
    result.eroded = interpolate(erosion.removed) * coverage;
    result.sediment = interpolate(erosion.sediment) * coverage;
    const double lakeLevel = neighborhood.lakeLevel;
    if (neighborhood.count == 0 && !std::isfinite(lakeLevel)) return result;
    double terrain = result.elevation;
    double lakeCoverage = 0.0;
    double riverDepth = 0.0;
    double boundary = -std::numeric_limits<double>::infinity();
    double boundaryLevel = 0.0;
    if (std::isfinite(lakeLevel)) {
        const auto& basin = drainage.basin;
        const double bed = glm::mix(glm::mix(basin.cell(ix, iy).bed, basin.cell(ix + 1, iy).bed, tx),
            glm::mix(basin.cell(ix, iy + 1).bed, basin.cell(ix + 1, iy + 1).bed, tx), ty);
        const double depth = std::max(0.0, lakeLevel - bed);
        boundary = lakeLevel - bed;
        boundaryLevel = lakeLevel;
        const double lake = glm::smoothstep(0.0, 2.0, depth);
        terrain = glm::mix(terrain, std::min(terrain, bed), lake);
        lakeCoverage = glm::smoothstep(0.0, 0.25, depth);
        result.wetness = lake;
    }
    for (int i = 0; i < neighborhood.count; ++i) {
        const auto& segment = drainage.segments[std::size_t(neighborhood.segments[std::size_t(i)])];
        const double t = std::clamp(glm::dot(point - segment.origin, segment.delta) * segment.inverseLengthSquared, 0.0, 1.0);
        const double distance = glm::length(point - segment.origin - segment.delta * t) * region.cellMeters;
        const double width = segment.width;
        if (distance >= width * 3.0) continue;
        const double level = segment.level + segment.levelDelta * t;
        const double depth = segment.depth;
        const double profile = distance / width;
        const double channelBoundary = depth * (1.0 - profile * profile);
        if (channelBoundary > boundary) {
            boundary = channelBoundary;
            boundaryLevel = level;
        }
        const double channelBed = level + depth * (profile * profile - 1.0);
        const double bank = 1.0 - glm::smoothstep(width, width * 3.0, distance);
        terrain = std::min(terrain, glm::mix(result.elevation, channelBed, bank));
        if (distance < width && level > terrain) {
            riverDepth = std::max(riverDepth, std::min(level - terrain, depth * (1.0 - profile * profile)));
            result.river = std::max(result.river, 1.0 - glm::smoothstep(0.0, width, distance));
        }
        result.wetness = std::max(result.wetness, bank);
    }
    result.elevation = glm::mix(result.elevation, terrain, coverage);
    result.wetness *= coverage;
    result.river *= coverage;
    const double lakeDepth = lakeCoverage > 0.0 ? std::max(0.0, lakeLevel - terrain) * lakeCoverage : 0.0;
    result.waterDepth = std::max(lakeDepth, riverDepth) * coverage;
    result.hasWaterSurface = std::isfinite(boundary);
    result.waterElevation = result.waterDepth > 0.0 ? result.elevation + result.waterDepth : boundaryLevel;
    result.waterBoundary = result.waterDepth > 0.0 ? result.waterDepth
        : result.hasWaterSurface ? std::min(boundary, boundaryLevel - result.elevation) * coverage : -1.0;
    return result;
}

}
