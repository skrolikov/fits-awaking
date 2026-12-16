#include "world/Geology.h"
#include "world/WorldSeed.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <deque>
#include <map>
#include <tuple>

namespace fits {

namespace {

constexpr int plateCount = 16;

struct Plate {
    glm::dvec3 center{};
    glm::dvec3 motion{};
    RockType rock = RockType::Crystalline;
};

std::uint32_t scramble(std::uint32_t value) {
    value = (value ^ (value >> 16)) * 0x7FEB352Du;
    value = (value ^ (value >> 15)) * 0x846CA68Bu;
    return value ^ (value >> 16);
}

double random(std::uint32_t seed, std::uint32_t salt) {
    return double(scramble(seed ^ (salt * 0x9E3779B9u))) / double(UINT32_MAX);
}

const std::array<Plate, plateCount>& plates(std::uint32_t seed) {
    static thread_local std::array<Plate, plateCount> cached;
    static thread_local std::uint32_t cachedSeed = 0;
    static thread_local bool ready = false;
    if (ready && cachedSeed == seed) return cached;
    for (int i = 0; i < plateCount; ++i) {
        const double latitude = 1.0 - 2.0 * (i + 0.5) / plateCount;
        const double phase = i * 2.399963229728653 + random(seed, 1) * 6.283185307179586;
        const double radius = std::sqrt(1.0 - latitude * latitude);
        auto& plate = cached[std::size_t(i)];
        const auto salt = std::uint32_t(i * 11 + 10);
        const glm::dvec3 jitter(random(seed, salt) - 0.5, random(seed, salt + 1) - 0.5, random(seed, salt + 2) - 0.5);
        plate.center = glm::normalize(glm::dvec3(std::cos(phase) * radius, latitude, std::sin(phase) * radius) + jitter * 0.20);
        const glm::dvec3 pole = std::abs(plate.center.y) < 0.9 ? glm::dvec3(0, 1, 0) : glm::dvec3(1, 0, 0);
        const auto east = glm::normalize(glm::cross(pole, plate.center));
        const auto north = glm::cross(plate.center, east);
        const double heading = random(seed, salt + 3) * 6.283185307179586;
        plate.motion = (east * std::cos(heading) + north * std::sin(heading)) * (0.5 + random(seed, salt + 4) * 0.5);
        plate.rock = RockType(scramble(seed + salt + 5) % std::uint32_t(RockType::Count));
    }
    cachedSeed = seed;
    ready = true;
    return cached;
}

}

GeologySample sampleGeology(glm::dvec3 direction, const PlanetConfig& config) {
    direction = glm::normalize(direction);
    const auto& cells = plates(subsystemSeed(config.seed, WorldSubsystem::Geology));
    GeologySample result;
    double total = 0, squared = 0, convergence = 0;
    double nearest = std::numeric_limits<double>::infinity();
    for (int i = 0; i < plateCount; ++i) {
        const auto& plate = cells[std::size_t(i)];
        const double cosine = std::clamp(glm::dot(direction, plate.center), -1.0, 1.0);
        const double distance = 1.0 - cosine;
        const double weight = 1.0 / (0.0001 + distance * distance * distance * distance);
        total += weight;
        squared += weight * weight;
        result.rockWeights[std::size_t(plate.rock)] += weight;
        convergence += weight * glm::dot(plate.motion, direction) * cosine;
        if (distance < nearest) { nearest = distance; result.plate = i; }
    }
    for (auto& weight : result.rockWeights) weight /= total;
    result.boundary = glm::smoothstep(0.18, 0.65, 1.0 - squared / (total * total));
    result.compression = result.boundary * glm::smoothstep(0.0, 0.16, convergence / total);
    result.extension = result.boundary * glm::smoothstep(0.0, 0.16, -convergence / total);
    result.fracture = std::clamp(result.boundary * (0.30 + 0.70 * std::max(result.compression, result.extension)), 0.0, 1.0);
    const double crystal = result.rockWeights[std::size_t(RockType::Crystalline)];
    const double sediment = result.rockWeights[std::size_t(RockType::Sedimentary)];
    const double volcanic = result.rockWeights[std::size_t(RockType::Volcanic)];
    const double carbonate = result.rockWeights[std::size_t(RockType::Carbonate)];
    result.volcanism = std::clamp(volcanic * (0.35 + 0.65 * result.compression) + result.extension * 0.25, 0.0, 1.0);
    result.hardness = crystal * 0.95 + sediment * 0.45 + volcanic * 0.80 + carbonate * 0.60;
    result.spires = glm::smoothstep(0.35, 0.80, crystal) * glm::smoothstep(0.05, 0.55, result.fracture);
    result.redbeds = sediment;
    result.basins = (sediment + carbonate * 0.5) * (1.0 - result.fracture * 0.7);
    return result;
}

glm::vec4 geologyProvinces(const GeologySample& geology) {
    return glm::vec4(geology.spires, geology.volcanism, geology.redbeds, geology.basins);
}

glm::vec4 geologyRocks(const GeologySample& geology) {
    return {float(geology.rockWeights[0]), float(geology.rockWeights[1]),
        float(geology.rockWeights[2]), float(geology.rockWeights[3])};
}

double geologicalMicroAmplitude(const GeologySample& geology) {
    return std::clamp(0.25 + geology.hardness * 0.90 + geology.fracture * 0.30, 0.30, 1.40);
}

namespace {

struct MacroReliefGuide {
    double weight = 0;
    glm::dvec3 uphill{};
};

MacroReliefGuide macroReliefGuide(glm::dvec3 direction, const PlanetConfig& config) {
    using Node = std::tuple<int, int, int>;
    struct Cache {
        std::uint32_t seed = 0;
        double radius = 0;
        std::map<Node, MacroReliefGuide> values;
        std::deque<Node> order;
    };
    static thread_local Cache cache;
    if (cache.seed != config.seed || cache.radius != config.radius) {
        cache = {};
        cache.seed = config.seed;
        cache.radius = config.radius;
    }
    const double cell = std::min(256.0, config.radius / 8.0);
    const auto position = direction * (config.radius / cell);
    const auto base = glm::floor(position);
    const auto fraction = position - base;
    const auto weights = fraction * fraction * (3.0 - 2.0 * fraction);
    MacroReliefGuide result;
    for (int z = 0; z < 2; ++z) for (int y = 0; y < 2; ++y) for (int x = 0; x < 2; ++x) {
        const double weight = (x ? weights.x : 1.0 - weights.x) * (y ? weights.y : 1.0 - weights.y)
            * (z ? weights.z : 1.0 - weights.z);
        if (weight == 0) continue;
        const Node node{int(base.x) + x, int(base.y) + y, int(base.z) + z};
        auto found = cache.values.find(node);
        if (found == cache.values.end()) {
            const auto up = glm::normalize(base + glm::dvec3(x, y, z));
            const auto east = glm::normalize(glm::cross(std::abs(up.y) < 0.95 ? glm::dvec3(0, 1, 0) : glm::dvec3(1, 0, 0), up));
            const auto north = glm::cross(up, east);
            const double step = cell * 0.25;
            const auto offset = [&](glm::dvec3 axis, double sign) {
                return macroElevation(glm::normalize(up + axis * (sign * step / config.radius)), config);
            };
            const double dx = (offset(east, 1) - offset(east, -1)) / (2.0 * step);
            const double dy = (offset(north, 1) - offset(north, -1)) / (2.0 * step);
            const double slope = 1.0 - 1.0 / std::sqrt(1.0 + dx * dx + dy * dy);
            if (cache.values.size() >= 8192) {
                cache.values.erase(cache.order.front());
                cache.order.pop_front();
            }
            cache.order.push_back(node);
            found = cache.values.emplace(node, MacroReliefGuide{glm::smoothstep(0.01, 0.10, slope), east * dx + north * dy}).first;
        }
        result.weight += found->second.weight * weight;
        result.uphill += found->second.uphill * weight;
    }
    return result;
}

double facetedNoise(glm::dvec3 position, std::uint32_t seed) {
    const auto cell = glm::floor(position);
    const auto fraction = position - cell;
    std::array<int, 3> order{0, 1, 2};
    std::sort(order.begin(), order.end(), [&](int a, int b) { return fraction[a] > fraction[b]; });
    auto corner = cell;
    double previous = 1.0, result = 0;
    for (int i = 0; i < 3; ++i) {
        const double weight = previous - fraction[order[std::size_t(i)]];
        result += proceduralLatticeValue(glm::ivec3(corner), seed) * weight;
        previous = fraction[order[std::size_t(i)]];
        corner[order[std::size_t(i)]] += 1.0;
    }
    return result + proceduralLatticeValue(glm::ivec3(corner), seed) * previous;
}

double fractureGap(glm::dvec3 position, std::uint32_t seed) {
    using Node = std::tuple<int, int, int>;
    struct Cache {
        std::uint32_t seed = 0;
        std::map<Node, std::array<glm::dvec3, 125>> values;
        std::deque<Node> order;
    };
    static thread_local Cache cache;
    if (cache.seed != seed) { cache = {}; cache.seed = seed; }
    const auto base = glm::floor(position);
    const Node node{int(base.x), int(base.y), int(base.z)};
    auto found = cache.values.find(node);
    if (found == cache.values.end()) {
        std::array<glm::dvec3, 125> sites;
        int index = 0;
        for (int ring = 1; ring <= 2; ++ring)
        for (int z = -ring; z <= ring; ++z) for (int y = -ring; y <= ring; ++y) for (int x = -ring; x <= ring; ++x) {
            if (ring == 2 && std::max({std::abs(x), std::abs(y), std::abs(z)}) <= 1) continue;
            const auto cell = glm::ivec3(base) + glm::ivec3(x, y, z);
            const auto h = scramble(std::uint32_t(cell.x) * 0x165667b1u ^ std::uint32_t(cell.y) * 0x85ebca77u
                ^ std::uint32_t(cell.z) * 0xc2b2ae35u ^ seed);
            sites[std::size_t(index++)] = glm::dvec3(cell) + glm::dvec3(
                0.15 + 0.70 * random(h, 1), 0.15 + 0.70 * random(h, 2), 0.15 + 0.70 * random(h, 3));
        }
        if (cache.values.size() >= 512) {
            cache.values.erase(cache.order.front());
            cache.order.pop_front();
        }
        cache.order.push_back(node);
        found = cache.values.emplace(node, std::move(sites)).first;
    }
    double first = std::numeric_limits<double>::infinity(), second = first;
    const auto fraction = position - base;
    const double outside = 1.15 + std::min({fraction.x, fraction.y, fraction.z, 1.0 - fraction.x, 1.0 - fraction.y, 1.0 - fraction.z});
    for (std::size_t i = 0; i < found->second.size(); ++i) {
        if (i == 27 && second < outside * outside) break;
        const auto& site = found->second[i];
        const double x = position.x - site.x, y = position.y - site.y, z = position.z - site.z;
        const double squared = x * x + y * y + z * z;
        if (squared < first) { second = first; first = squared; }
        else if (squared < second) second = squared;
    }
    return std::sqrt(second) - std::sqrt(first);
}

}

double geologicalCliffWeight(glm::dvec3 direction, const PlanetConfig& config) {
    return macroReliefGuide(glm::normalize(direction), config).weight;
}

double geologicalFractureGap(glm::dvec3 position, std::uint32_t seed) {
    return fractureGap(position / 180.0, seed + 181u) * 180.0;
}

double geologicalMesoRelief(glm::dvec3 direction, double elevation, const GeologySample& geology, const PlanetConfig& config) {
    const double mountain = glm::smoothstep(180.0, 1250.0, elevation);
    if (mountain == 0.0) return 0;
    direction = glm::normalize(direction);
    const double caveDistance = glm::length(direction - terrainReferenceDirection(config)) * config.radius;
    const double guard = glm::smoothstep(380.0, 950.0, caveDistance);
    if (guard == 0.0) return 0;
    const auto guide = macroReliefGuide(direction, config);
    const double exposure = guide.weight;
    if (exposure <= 0.0) return 0;
    const glm::dmat3 orientation(glm::dvec3(0.36, -0.48, 0.8), glm::dvec3(0.8, 0.6, 0), glm::dvec3(-0.48, 0.64, 0.6));
    const auto position = orientation * (direction * config.radius);
    const auto seed = subsystemSeed(config.seed, WorldSubsystem::Rocks);
    const double coarse = facetedNoise(position / 500.0, seed + 161u);
    const double middle = facetedNoise(position / 150.0, seed + 163u);
    const double fine = facetedNoise(position / 45.0, seed + 167u);
    const double warp = proceduralNoise(position / 740.0, seed + 179u);
    const auto warped = position + glm::dvec3(warp * 38.0, coarse * 24.0, middle * 19.0);
    const double weathering = glm::smoothstep(-0.10, 0.50, warp);
    double fracture = 0;
    if (weathering > 0.0) {
        const double gap = geologicalFractureGap(warped, seed);
        const double broken = 1.0 - glm::smoothstep(4.0, 48.0, gap);
        fracture = broken * (7.0 + 11.0 * geology.hardness) * weathering;
    }
    const auto uphill = orientation * (guide.uphill / std::max(glm::length(guide.uphill), 0.10));
    const auto channelPosition = warped / 210.0;
    const auto elongation = uphill * (180.0 / 210.0);
    const double drainage = proceduralNoise(channelPosition, seed + 191u) * 0.5
        + (proceduralNoise(channelPosition + elongation, seed + 191u)
            + proceduralNoise(channelPosition - elongation, seed + 191u)) * 0.25;
    const double channel = 1.0 - glm::smoothstep(0.03, 0.24, std::abs(drainage + middle * 0.10));
    const double incision = channel * (15.0 + 19.0 * (1.0 - geology.hardness)) * (0.4 + 0.6 * weathering);
    return (coarse * 75.0 + middle * 24.0 + fine * 4.0 - fracture - incision)
        * mountain * guard * exposure * (0.4 + 0.6 * geology.hardness);
}

double geologicalReliefDelta(glm::dvec3 direction, double elevation, const GeologySample& geology, const PlanetConfig& config) {
    const double inland = glm::smoothstep(0.0, 80.0, elevation);
    if (inland == 0.0) return 0.0;
    direction = glm::normalize(direction);
    const auto shape = subsystemSeed(config.seed, WorldSubsystem::TerrainShape);
    const auto rocks = subsystemSeed(config.seed, WorldSubsystem::Rocks);
    const double fold = 1.0 - std::abs(proceduralNoise(direction * 92.0, shape + 11));
    const double fault = 1.0 - glm::smoothstep(0.0, 0.04, std::abs(proceduralNoise(direction * 52.0, shape + 17)));
    const double pillar = 1.0 - std::abs(proceduralNoise(direction * 48.0, rocks + 23));
    const double cone = std::max(0.0, proceduralNoise(direction * 9.0, shape + 31));
    const double mountain = glm::smoothstep(150.0, 1000.0, elevation);
    const double lowland = glm::smoothstep(40.0, 200.0, elevation) * (1.0 - glm::smoothstep(900.0, 1800.0, elevation));
    const double basin = 1.0 - glm::smoothstep(25.0, 180.0, std::abs(elevation - 10.0));
    double delta = geology.compression * std::pow(fold, 4.0) * 350.0 * mountain;
    delta -= geology.extension * fault * 110.0 * glm::smoothstep(40.0, 300.0, elevation);
    delta += geology.spires * std::pow(pillar, 6.0) * 280.0 * lowland;
    delta += geology.volcanism * cone * cone * 500.0;
    delta -= geology.basins * basin * std::clamp(elevation - 8.0, 0.0, 50.0) * 0.65;
    delta += proceduralNoise(direction * 24.0, rocks + 37) * 10.0 * geology.hardness;
    return delta * inland;
}

}
