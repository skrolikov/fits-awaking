#include "world/SurfaceMorphology.h"
#include <algorithm>
#include <cmath>
#include <deque>
#include <stdexcept>
#include <unordered_map>

namespace fits {
namespace {

double smooth(double low, double high, double value) {
    const double t = std::clamp((value - low) / (high - low), 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

glm::dvec2 ringDirection(int index) {
    const double angle = index * 0.7853981633974483;
    return {std::cos(angle), std::sin(angle)};
}

struct Node {
    int x, y, z;
    bool operator==(const Node&) const = default;
};

struct NodeHash {
    std::size_t operator()(const Node& node) const {
        return std::size_t(std::uint32_t(node.x) * 73856093u ^ std::uint32_t(node.y) * 19349663u ^ std::uint32_t(node.z) * 83492791u);
    }
};

struct MorphologyCache {
    std::uint32_t seed = 0;
    double radius = 0;
    std::unordered_map<Node, glm::vec4, NodeHash> samples;
    std::deque<Node> order;
};

glm::vec4 nodeSample(Node node, double cellMeters, const PlanetConfig& config, MorphologyCache& cache) {
    if (const auto found = cache.samples.find(node); found != cache.samples.end()) return found->second;
    const auto up = glm::normalize(glm::dvec3(node.x, node.y, node.z));
    const auto east = glm::normalize(glm::cross(std::abs(up.y) < 0.95 ? glm::dvec3(0, 1, 0) : glm::dvec3(1, 0, 0), up));
    const auto north = glm::cross(up, east);
    SurfaceNeighborhood neighborhood;
    neighborhood.nearMeters = cellMeters * 0.5;
    neighborhood.farMeters = cellMeters;
    neighborhood.center = terrainElevation(up, config);
    for (int i = 0; i < 8; ++i) {
        const auto axis = ringDirection(i);
        const auto tangent = east * axis.x + north * axis.y;
        neighborhood.nearHeights[std::size_t(i)] = terrainElevation(glm::normalize(up + tangent * (neighborhood.nearMeters / config.radius)), config);
        neighborhood.farHeights[std::size_t(i)] = terrainElevation(glm::normalize(up + tangent * (neighborhood.farMeters / config.radius)), config);
    }
    const auto shape = analyzeSurfaceNeighborhood(neighborhood);
    const glm::vec4 value(shape.concavity, shape.talus, shape.roughness, shape.slope);
    if (cache.samples.size() >= 16384) {
        cache.samples.erase(cache.order.front());
        cache.order.pop_front();
    }
    cache.samples.emplace(node, value);
    cache.order.push_back(node);
    return value;
}

}

SurfaceMorphology analyzeSurfaceNeighborhood(const SurfaceNeighborhood& neighborhood) {
    if (!(neighborhood.nearMeters > 0) || !(neighborhood.farMeters > neighborhood.nearMeters))
        throw std::invalid_argument("Invalid surface neighborhood spacing");
    glm::dvec2 gradient(0);
    double mean = 0;
    for (int i = 0; i < 8; ++i) {
        const double height = neighborhood.nearHeights[std::size_t(i)] - neighborhood.center;
        gradient += ringDirection(i) * height / (4.0 * neighborhood.nearMeters);
        mean += height / 8.0;
    }
    const double slope = 1.0 - 1.0 / std::sqrt(1.0 + glm::dot(gradient, gradient));
    double variance = 0, talus = 0;
    for (int i = 0; i < 8; ++i) {
        const double height = neighborhood.nearHeights[std::size_t(i)] - neighborhood.center;
        const double residual = height - glm::dot(gradient, ringDirection(i)) * neighborhood.nearMeters;
        variance += residual * residual / 8.0;
        const double lowerGrade = height / neighborhood.nearMeters;
        const double upperGrade = (neighborhood.farHeights[std::size_t(i)] - neighborhood.nearHeights[std::size_t(i)])
            / (neighborhood.farMeters - neighborhood.nearMeters);
        const double source = smooth(0.55, 1.20, upperGrade) * smooth(0.15, 0.60, upperGrade - lowerGrade);
        talus = std::max(talus, source * (1.0 - smooth(0.15, 0.75, lowerGrade)));
    }
    return {float(std::clamp(mean / (neighborhood.nearMeters * 0.12), -1.0, 1.0)),
        float(talus * (1.0 - smooth(0.30, 0.65, slope))),
        float(std::clamp(std::sqrt(variance) / (neighborhood.nearMeters * 0.18), 0.0, 1.0)), float(slope)};
}

SurfaceMorphology sampleSurfaceMorphology(glm::dvec3 direction, const PlanetConfig& config) {
    if (!(config.radius > 0) || !(glm::dot(direction, direction) > 0))
        throw std::invalid_argument("Invalid morphology coordinates");
    static thread_local MorphologyCache cache;
    if (cache.radius != config.radius || cache.seed != config.seed) {
        cache.samples.clear();
        cache.order.clear();
        cache.radius = config.radius;
        cache.seed = config.seed;
    }
    const double cellMeters = std::min(128.0, config.radius / 8.0);
    const auto position = glm::normalize(direction) * (config.radius / cellMeters);
    const auto base = glm::floor(position);
    const auto fraction = position - base;
    glm::dvec4 result(0);
    for (int z = 0; z < 2; ++z) {
        for (int y = 0; y < 2; ++y) {
            for (int x = 0; x < 2; ++x) {
                const double weight = (x ? fraction.x : 1.0 - fraction.x)
                    * (y ? fraction.y : 1.0 - fraction.y) * (z ? fraction.z : 1.0 - fraction.z);
                if (weight <= 0) continue;
                result += glm::dvec4(nodeSample({int(base.x) + x, int(base.y) + y, int(base.z) + z}, cellMeters, config, cache)) * weight;
            }
        }
    }
    return {float(result.x), float(result.y), float(result.z), float(result.w)};
}

glm::vec4 terrainMorphology(glm::dvec3 direction, const PlanetConfig& config) {
    const auto shape = sampleSurfaceMorphology(direction, config);
    return {shape.concavity, shape.talus, shape.roughness, 1.0f};
}

}
