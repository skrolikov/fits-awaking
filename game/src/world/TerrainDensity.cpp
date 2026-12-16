#include "world/TerrainDensity.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace fits {

glm::dvec3 CaveSite::world(glm::dvec3 p) const { return origin + right * p.x + up * p.y + forward * p.z; }

glm::dvec3 CaveSite::local(glm::dvec3 p) const {
    const auto delta = p - origin;
    return {glm::dot(delta, right), glm::dot(delta, up), glm::dot(delta, forward)};
}

glm::dvec3 CaveSite::surfacePoint(glm::dvec3 offset, const PlanetConfig& config) const {
    const auto direction = glm::normalize(world({offset.x, 0, offset.z}));
    return surfacePosition(direction, config) + direction * offset.y;
}

CaveSite makeCaveSite(const PlanetConfig& config) {
    if (!std::isfinite(config.radius) || config.radius < 1000) throw std::invalid_argument("Cave prototype requires a planet radius of at least 1000m");
    glm::dvec3 direction(0, 0, 1);
    double score = -std::numeric_limits<double>::max();
    for (int y = -4; y <= 4; ++y) {
        for (int x = -4; x <= 4; ++x) {
            const auto candidate = glm::normalize(glm::dvec3(x * 0.2, y * 0.2, 1.0));
            const double value = -std::abs(macroElevation(candidate, config) - 1200.0);
            if (value > score) { score = value; direction = candidate; }
        }
    }
    const int level = std::clamp(int(std::ceil(std::log2(config.radius / 160.0))), 0, 16);
    const auto tile = tileAtDirection(direction, level);
    const auto up = tileDirection(tile);
    const auto right = glm::normalize(glm::cross(glm::dvec3(0, 1, 0), up));
    return {tile, surfacePosition(up, config), right, up, glm::cross(right, up)};
}

TerrainDensity::TerrainDensity(PlanetConfig config) : config_(config), site_(makeCaveSite(config)) {
    passage_ = {site_.surfacePoint({-35, 16, 0}, config), site_.surfacePoint({-12, -13, 0}, config),
        site_.surfacePoint({14, -20, 8}, config), site_.surfacePoint({35, -26, 0}, config)};
}

double TerrainDensity::sample(glm::dvec3 position) const {
    const double radius = glm::length(position);
    if (radius < 1e-6) return config_.radius;
    return applyCaves(position, glm::length(surfacePosition(position / radius, config_)) - radius);
}

double TerrainDensity::applyCaves(glm::dvec3 position, double groundDensity) const {
    const auto local = site_.local(position);
    if (std::abs(local.x) > 75 || std::abs(local.y) > 100 || std::abs(local.z) > 70) return groundDensity;
    double cavity = glm::length(position - passage_.back()) - 13.0;
    for (std::size_t i = 1; i < passage_.size(); ++i) {
        const auto segment = passage_[i] - passage_[i - 1];
        const double t = std::clamp(glm::dot(position - passage_[i - 1], segment) / glm::dot(segment, segment), 0.0, 1.0);
        cavity = std::min(cavity, glm::length(position - passage_[i - 1] - segment * t) - 8.0);
    }
    cavity += proceduralNoise(local / 4.0, config_.seed + 501) * 0.7 + proceduralNoise(local / 1.5, config_.seed + 502) * 0.25;
    return std::min(groundDensity, cavity);
}

glm::dvec3 TerrainDensity::normal(glm::dvec3 position) const {
    constexpr double h = 0.25;
    const glm::dvec3 gradient(sample(position + glm::dvec3(h, 0, 0)) - sample(position - glm::dvec3(h, 0, 0)),
        sample(position + glm::dvec3(0, h, 0)) - sample(position - glm::dvec3(0, h, 0)),
        sample(position + glm::dvec3(0, 0, h)) - sample(position - glm::dvec3(0, 0, h)));
    return glm::length(gradient) > 1e-12 ? -glm::normalize(gradient) : glm::normalize(position);
}

}
