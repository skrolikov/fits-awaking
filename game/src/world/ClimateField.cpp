#include "world/ClimateField.h"
#include "world/WorldSeed.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <numeric>
#include <stdexcept>

namespace fits {
namespace {

constexpr double pi = 3.14159265358979323846;

glm::dvec3 gridDirection(int x, int y, int width, int height) {
    if (y == 0) return {0, -1, 0};
    if (y == height - 1) return {0, 1, 0};
    const double longitude = (double(x) / width - 0.5) * 2.0 * pi;
    const double latitude = (double(y) / (height - 1) - 0.5) * pi;
    return {std::cos(latitude) * std::cos(longitude), std::sin(latitude), std::cos(latitude) * std::sin(longitude)};
}

struct Interpolation {
    std::array<std::size_t, 4> index;
    glm::dvec2 weight;
};

Interpolation coordinates(glm::dvec3 direction, int width, int height) {
    direction = glm::normalize(direction);
    const double u = (std::atan2(direction.z, direction.x) / (2.0 * pi) + 0.5) * width;
    const double v = std::clamp((std::asin(std::clamp(direction.y, -1.0, 1.0)) / pi + 0.5) * (height - 1), 0.0, double(height - 1));
    const int floorX = int(std::floor(u));
    const int x = floorX % width;
    const int nextX = (x + 1) % width;
    const int y = std::min(int(std::floor(v)), height - 2);
    return {{std::size_t(y * width + x), std::size_t(y * width + nextX),
        std::size_t((y + 1) * width + x), std::size_t((y + 1) * width + nextX)}, {u - floorX, v - y}};
}

double interpolate(std::span<const double> values, const Interpolation& at) {
    return glm::mix(glm::mix(values[at.index[0]], values[at.index[1]], at.weight.x),
        glm::mix(values[at.index[2]], values[at.index[3]], at.weight.x), at.weight.y);
}

void unifyPoles(std::vector<double>& values, int width, int height) {
    for (int row : {0, height - 1}) {
        auto first = values.begin() + row * width;
        const double mean = std::accumulate(first, first + width, 0.0) / width;
        std::fill(first, first + width, mean);
    }
}

std::vector<double> oceanMask(std::span<const double> heights, int width, int height) {
    std::vector<int> labels(heights.size(), -1);
    std::vector<std::size_t> queue;
    double largestArea = 0;
    int largest = -1, label = 0;
    for (std::size_t i = 0; i < heights.size(); ++i) {
        if (heights[i] > 0.0 || labels[i] >= 0) continue;
        labels[i] = label;
        queue.clear();
        queue.push_back(i);
        double area = 0;
        for (std::size_t cursor = 0; cursor < queue.size(); ++cursor) {
            const auto cell = queue[cursor];
            const int x = int(cell % width), y = int(cell / width);
            area += std::max(1e-6, std::cos((double(y) / (height - 1) - 0.5) * pi));
            const std::array<int, 4> neighbors{y * width + (x + width - 1) % width, y * width + (x + 1) % width,
                std::max(0, y - 1) * width + x, std::min(height - 1, y + 1) * width + x};
            for (const int next : neighbors) {
                if (labels[std::size_t(next)] >= 0 || heights[std::size_t(next)] > 0.0) continue;
                labels[std::size_t(next)] = label;
                queue.push_back(std::size_t(next));
            }
        }
        if (area > largestArea) { largestArea = area; largest = label; }
        ++label;
    }
    std::vector<double> result(heights.size());
    for (std::size_t i = 0; i < result.size(); ++i) result[i] = largest >= 0 && labels[i] == largest ? 1.0 : 0.0;
    return result;
}

}

glm::dvec3 prevailingWind(glm::dvec3 direction, const PlanetConfig& config) {
    direction = glm::normalize(direction);
    const auto east = glm::cross(direction, glm::dvec3(0, 1, 0));
    const auto north = glm::dvec3(0, 1, 0) - direction * direction.y;
    const double latitude = std::asin(std::clamp(direction.y, -1.0, 1.0));
    const auto seed = subsystemSeed(config.seed, WorldSubsystem::Climate);
    const double zonal = -8.0 * std::cos(latitude * 4.0) + proceduralNoise(direction * 2.0, seed + 3) * 2.0;
    return east * zonal - north * (3.0 * std::sin(latitude * 6.0));
}

ClimateAtlas::ClimateAtlas(int width, int height, std::span<const double> heights, const PlanetConfig& config)
    : width_(width), height_(height) {
    if (width < 8 || width > 512 || height < 5 || height > 257 || heights.size() != std::size_t(width * height)
        || !std::isfinite(config.radius) || config.radius <= 0.0
        || !std::ranges::all_of(heights, [](double value) { return std::isfinite(value); }))
        throw std::invalid_argument("Invalid climate atlas dimensions or terrain");
    std::vector<double> bed(heights.begin(), heights.end());
    unifyPoles(bed, width, height);
    const auto ocean = oceanMask(bed, width, height);
    for (auto& value : bed) value = std::max(0.0, value);
    const auto count = bed.size();
    cells_.resize(count);
    std::vector<Interpolation> upstream(count);
    std::vector<double> loss(count), evaporation(count), humidity(count, 0.4), next(count), rain(count), accumulated(count);
    const auto seed = subsystemSeed(config.seed, WorldSubsystem::Climate);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const auto i = std::size_t(y * width + x);
            const auto direction = gridDirection(x, y, width, height);
            auto& cell = cells_[i];
            cell.temperature = 1.0 - std::abs(direction.y) * 1.15 + proceduralNoise(direction * 2.5, seed + 7) * 0.12;
            cell.wind = prevailingWind(direction, config);
            cell.ocean = ocean[i];
            upstream[i] = coordinates(glm::normalize(direction - cell.wind * (1800.0 / config.radius)), width, height);
            const double rise = std::max(0.0, bed[i] - interpolate(bed, upstream[i]));
            const double warmth = std::clamp(cell.temperature - std::max(0.0, bed[i] - 400.0) / 4200.0, 0.0, 1.0);
            const double convection = 0.018 + 0.055 * std::exp(-direction.y * direction.y * 18.0) * warmth;
            loss[i] = 1.0 - (1.0 - convection) * std::exp(-rise / 1100.0);
            evaporation[i] = ocean[i] * (0.10 + 0.16 * warmth);
        }
    }
    constexpr int steps = 96, averaging = 16;
    for (int step = 0; step < steps; ++step) {
        for (std::size_t i = 0; i < count; ++i) {
            double arriving = interpolate(humidity, upstream[i]);
            arriving += (1.0 - arriving) * evaporation[i];
            rain[i] = arriving * loss[i];
            next[i] = arriving - rain[i];
        }
        unifyPoles(next, width, height);
        unifyPoles(rain, width, height);
        if (step >= steps - averaging)
            for (std::size_t i = 0; i < count; ++i) accumulated[i] += rain[i] / averaging;
        humidity.swap(next);
    }
    for (std::size_t i = 0; i < count; ++i) {
        auto& cell = cells_[i];
        cell.humidity = humidity[i];
        cell.rainfall = std::clamp(accumulated[i] / 0.12, 0.0, 1.0);
        const double surfaceTemperature = cell.temperature - std::max(0.0, bed[i] - 400.0) / 4200.0;
        const double demand = 0.018 + std::clamp(surfaceTemperature, 0.0, 1.0) * 0.035;
        cell.moisture = accumulated[i] / (accumulated[i] + demand);
    }
}

ClimateFieldSample ClimateAtlas::sample(glm::dvec3 direction, double elevation) const {
    direction = glm::normalize(direction);
    const auto at = coordinates(direction, width_, height_);
    ClimateFieldSample result;
    const std::array<double, 4> weight{(1.0 - at.weight.x) * (1.0 - at.weight.y), at.weight.x * (1.0 - at.weight.y),
        (1.0 - at.weight.x) * at.weight.y, at.weight.x * at.weight.y};
    for (std::size_t i = 0; i < weight.size(); ++i) {
        const auto& cell = cells_[at.index[i]];
        result.temperature += cell.temperature * weight[i];
        result.humidity += cell.humidity * weight[i];
        result.moisture += cell.moisture * weight[i];
        result.rainfall += cell.rainfall * weight[i];
        result.ocean += cell.ocean * weight[i];
        result.wind += cell.wind * weight[i];
    }
    result.wind -= direction * glm::dot(result.wind, direction);
    result.temperature -= std::max(0.0, elevation - 400.0) / 4200.0;
    return result;
}

ClimateFieldSample sampleClimateField(glm::dvec3 direction, double elevation, const PlanetConfig& config) {
    if (!std::isfinite(config.radius) || config.radius <= 0.0) throw std::invalid_argument("Invalid climate planet radius");
    static thread_local std::unique_ptr<ClimateAtlas> cached;
    static thread_local PlanetConfig cachedConfig;
    if (!cached || cachedConfig.seed != config.seed || cachedConfig.radius != config.radius) {
        std::vector<double> heights;
        heights.reserve(kClimateWidth * kClimateHeight);
        for (int y = 0; y < kClimateHeight; ++y)
            for (int x = 0; x < kClimateWidth; ++x)
                heights.push_back(baseTerrainElevation(gridDirection(x, y, kClimateWidth, kClimateHeight), config));
        cached = std::make_unique<ClimateAtlas>(kClimateWidth, kClimateHeight, heights, config);
        cachedConfig = config;
    }
    return cached->sample(direction, elevation);
}

glm::vec4 terrainClimate(glm::dvec3 direction, double wetness, const PlanetConfig& config) {
    const auto climate = sampleClimateField(direction, 0.0, config);
    return glm::vec4(climate.temperature, climate.moisture, climate.rainfall, std::clamp(wetness, 0.0, 1.0));
}

}
