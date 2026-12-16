#include "world/Atmosphere.h"
#include "world/ClimateField.h"
#include <algorithm>
#include <cmath>

namespace fits {
namespace {

constexpr double kPi = 3.14159265358979323846;

std::uint32_t mixHash(std::uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

double unitHash(std::uint32_t x) {
    return (mixHash(x) & 0xFFFFFFu) / double(0x1000000);
}

glm::dvec3 rotateLongitude(glm::dvec3 direction, double radians) {
    const double c = std::cos(radians);
    const double s = std::sin(radians);
    return {direction.x * c - direction.z * s, direction.y, direction.x * s + direction.z * c};
}

struct Tangent {
    glm::dvec3 east{};
    glm::dvec3 north{};
    bool valid = false;
};

Tangent tangentFrame(glm::dvec3 direction) {
    Tangent frame;
    frame.east = glm::cross(direction, glm::dvec3(0, 1, 0));
    if (glm::dot(frame.east, frame.east) < 1e-10) return frame;
    frame.east = glm::normalize(frame.east);
    frame.north = glm::normalize(glm::cross(frame.east, direction));
    frame.valid = true;
    return frame;
}

double surfacePressureAt(const SynopticSystem* systems, glm::dvec3 direction, const PlanetConfig& config) {
    double pressure = 1013.0;
    for (int i = 0; i < kSynopticSystems; ++i) {
        const double separation = std::acos(std::clamp(glm::dot(direction, systems[i].direction), -1.0, 1.0)) * config.radius;
        const double reach = std::max(systems[i].radiusMeters, 1.0);
        const double weight = std::exp(-std::pow(separation / reach, 2.0));
        pressure += systems[i].pressureDeltaHpa * weight;
    }
    return std::clamp(pressure, 940.0, 1050.0);
}

double windwardLift(glm::dvec3 direction, glm::dvec3 wind, double surface, const PlanetConfig& config, const Tangent& frame) {
    if (!frame.valid || glm::dot(wind, wind) < 0.25) return 0;
    const glm::dvec3 horizontal = wind - direction * glm::dot(wind, direction);
    if (glm::dot(horizontal, horizontal) < 0.25) return 0;
    const glm::dvec3 flow = glm::normalize(horizontal);
    constexpr double step = 400.0;
    const double ahead = baseTerrainElevation(glm::normalize(direction * config.radius + flow * step), config);
    return std::clamp((ahead - surface) / step / 0.35, 0.0, 1.0);
}

}

std::array<SynopticSystem, kSynopticSystems> synopticSystems(const PlanetConfig& config, double timeSeconds) {
    std::array<SynopticSystem, kSynopticSystems> systems{};
    for (int i = 0; i < kSynopticSystems; ++i) {
        const auto seed = config.seed + std::uint32_t(i) * 131u + 17u;
        const bool convective = i < 3;
        const double latitudeBand = convective ? 0.55 : 0.82;
        const double latitude = std::asin(unitHash(seed + 3u) * 2.0 - 1.0) * latitudeBand;
        const double longitude = convective
            ? i * (2.0 * kPi / 3.0) + (unitHash(seed + 9u) - 0.5) * 0.45
            : unitHash(seed + 9u) * 2.0 * kPi;
        const double wobble = std::sin(timeSeconds * 2.2e-5 + unitHash(seed + 11u) * 2.0 * kPi) * 0.06;
        const double latitudeNow = std::clamp(latitude + wobble, -1.25, 1.25);
        SynopticSystem& system = systems[i];
        system.angularSpeed = (0.55e-5 + unitHash(seed + 15u) * 1.15e-5) * (0.3 + 0.7 * std::cos(latitude) * std::cos(latitude));
        const double longitudeNow = longitude + system.angularSpeed * timeSeconds;
        system.direction = glm::normalize(glm::dvec3(
            std::cos(latitudeNow) * std::cos(longitudeNow),
            std::sin(latitudeNow),
            std::cos(latitudeNow) * std::sin(longitudeNow)));
        system.radiusMeters = convective ? 340000.0 + unitHash(seed + 21u) * 180000.0 : 180000.0 + unitHash(seed + 21u) * 260000.0;
        const bool cyclone = convective || unitHash(seed + 27u) < 0.62;
        const double amplitude = convective ? 30.0 + unitHash(seed + 33u) * 14.0 : 16.0 + unitHash(seed + 33u) * 30.0;
        system.pressureDeltaHpa = cyclone ? -amplitude : amplitude * 0.65;
        system.moistureAnomaly = convective ? 0.48 + unitHash(seed + 39u) * 0.16 : cyclone ? 0.2 + unitHash(seed + 39u) * 0.38 : -0.32;
        system.temperatureDeltaC = convective ? 3.0 + unitHash(seed + 45u) * 4.0 : cyclone ? -5.0 + unitHash(seed + 45u) * 3.0 : 3.5;
        if (!convective && cyclone && unitHash(seed + 51u) > 0.5) system.temperatureDeltaC = 1.5 + unitHash(seed + 57u) * 5.0;
        system.id = i;
    }
    return systems;
}

AtmosphereSample sampleAtmosphere(const PlanetConfig& config, glm::dvec3 worldPosition, double timeSeconds, AtmosphereLod lod) {
    if (glm::dot(worldPosition, worldPosition) < 1.0) worldPosition = glm::dvec3(0, config.radius, 0);
    const glm::dvec3 direction = glm::normalize(worldPosition);
    const double surface = baseTerrainElevation(direction, config);
    const auto frame = tangentFrame(direction);
    const auto climate = sampleClimateField(direction, surface, config);
    const auto systems = synopticSystems(config, timeSeconds);
    const double surfacePressure = surfacePressureAt(systems.data(), direction, config);

    AtmosphereSample sample;
    const double comfort = std::clamp(climate.temperature, -0.35, 1.15);
    sample.temperatureC = -20.0 + comfort * 50.0;
    sample.humidity = std::clamp(climate.humidity, 0.0, 1.0);
    glm::dvec3 wind = climate.wind;
    for (const auto& system : systems) {
        const double separation = std::acos(std::clamp(glm::dot(direction, system.direction), -1.0, 1.0)) * config.radius;
        const double reach = std::max(system.radiusMeters, 1.0);
        const double weight = std::exp(-std::pow(separation / reach, 2.0));
        const double deck = std::exp(-std::pow(separation / (reach * 1.85), 2.0));
        sample.temperatureC += system.temperatureDeltaC * weight;
        sample.humidity = std::clamp(sample.humidity + system.moistureAnomaly * deck, 0.02, 0.98);
        glm::dvec3 toward = system.direction - direction * glm::dot(system.direction, direction);
        if (glm::dot(toward, toward) < 1e-8 || weight < 1e-4) continue;
        toward = glm::normalize(toward);
        const glm::dvec3 swirl = glm::cross(direction, toward);
        const double coriolis = direction.y >= 0.0 ? 1.0 : -1.0;
        const double cyclone = system.pressureDeltaHpa < 0.0 ? 1.0 : -1.0;
        const double speed = std::min(34.0, std::abs(system.pressureDeltaHpa) * 0.62) * weight;
        wind += swirl * speed * coriolis * cyclone;
    }
    wind -= direction * glm::dot(wind, direction);
    sample.wind = wind;

    const double patternSpeed = 1.0e-5;
    const glm::dvec3 pattern = rotateLongitude(direction, -patternSpeed * timeSeconds);
    const double convergence = std::clamp((1013.0 - surfacePressure) / 42.0, 0.0, 1.0);
    const double saturation = glm::smoothstep(0.48, 0.84, sample.humidity);
    double synopticCloud = std::clamp(saturation * (0.2 + 0.8 * convergence), 0.0, 1.0);
    if (lod == AtmosphereLod::Local) synopticCloud = std::clamp(synopticCloud + windwardLift(direction, wind, surface, config, frame) * sample.humidity * 0.45, 0.0, 1.0);
    double cloud = synopticCloud;
    if (lod != AtmosphereLod::Planet) {
        const double scale = lod == AtmosphereLod::Regional ? 22.0 : 150.0;
        const double detail = proceduralNoise(pattern * scale, config.seed + 9100u) * 0.5 + 0.5;
        const double fringe = lod == AtmosphereLod::Regional ? 0.06 : 0.12;
        cloud = std::clamp(synopticCloud * (0.72 + 0.38 * detail) + (1.0 - synopticCloud) * detail * fringe, 0.0, 1.0);
    }
    sample.cloudWater = cloud;
    sample.cloudBaseMeters = 320.0 + (1.0 - sample.humidity) * 2400.0;
    sample.cloudTopMeters = sample.cloudBaseMeters + 700.0 + cloud * 3600.0;
    sample.precipitationMmPerHour = cloud > 0.55 ? (cloud - 0.55) / 0.45 * (6.0 + convergence * 26.0) : 0.0;
    sample.snowFraction = 1.0 - glm::smoothstep(-2.0, 2.0, sample.temperatureC);
    const double convective = glm::smoothstep(8.0, 22.0, sample.temperatureC) * glm::smoothstep(0.62, 0.9, synopticCloud) * convergence;
    sample.electricalActivity = convective;
    if (lod != AtmosphereLod::Planet) {
        const double cell = proceduralNoise(pattern * 36.0, config.seed + 4400u) * 0.5 + 0.5;
        sample.electricalActivity = std::clamp(convective * (0.45 + 0.9 * cell), 0.0, 1.0);
    }

    sample.altitudeMeters = glm::length(worldPosition) - config.radius - surface;
    const double height = std::clamp(sample.altitudeMeters, -500.0, 80000.0);
    sample.pressureHpa = surfacePressure * std::exp(-std::max(0.0, height) / 8500.0);
    const double intoBase = glm::smoothstep(sample.cloudBaseMeters, sample.cloudBaseMeters + 180.0, sample.altitudeMeters);
    const double outOfTop = 1.0 - glm::smoothstep(sample.cloudTopMeters - 220.0, sample.cloudTopMeters, sample.altitudeMeters);
    sample.localCloud = cloud * intoBase * outOfTop;
    const double underCloud = 1.0 - glm::smoothstep(sample.cloudBaseMeters - 80.0, sample.cloudBaseMeters + 120.0, sample.altitudeMeters);
    sample.localPrecipitation = sample.precipitationMmPerHour * std::max(underCloud, sample.localCloud);
    return sample;
}

void writeCloudCover(const PlanetConfig& config, double timeSeconds, std::uint8_t* pixels, int width, int height) {
    for (int y = 0; y < height; ++y) {
        const double latitude = ((y + 0.5) / height - 0.5) * kPi;
        for (int x = 0; x < width; ++x) {
            const double longitude = ((x + 0.5) / width - 0.5) * 2.0 * kPi;
            const glm::dvec3 direction(std::cos(latitude) * std::cos(longitude), std::sin(latitude), std::cos(latitude) * std::sin(longitude));
            const auto sample = sampleAtmosphere(config, direction * config.radius, timeSeconds, AtmosphereLod::Planet);
            pixels[y * width + x] = static_cast<std::uint8_t>(std::clamp(sample.cloudWater, 0.0, 1.0) * 255.0);
        }
    }
}

std::vector<LightningStrike> collectLightning(const PlanetConfig& config, glm::dvec3 observer, double timeSeconds,
    double radiusMeters, double lookbackSeconds) {
    std::vector<LightningStrike> strikes;
    if (lookbackSeconds <= 0) return strikes;
    const auto now = synopticSystems(config, timeSeconds);
    for (const auto& system : now) {
        const auto core = sampleAtmosphere(config, system.direction * config.radius, timeSeconds, AtmosphereLod::Planet);
        if (core.electricalActivity < 0.35) continue;
        const double reach = std::acos(std::clamp(glm::dot(glm::normalize(observer), system.direction), -1.0, 1.0)) * config.radius;
        if (reach > radiusMeters + system.radiusMeters) continue;
        const double interval = std::clamp(90.0 - core.electricalActivity * 84.0, 6.0, 90.0);
        const int latest = static_cast<int>(std::floor(timeSeconds / interval));
        const int earliest = static_cast<int>(std::floor((timeSeconds - lookbackSeconds) / interval));
        const int first = std::max(earliest, latest - 63);
        for (int bucket = latest; bucket >= first; --bucket) {
            const auto key = mixHash(config.seed + std::uint32_t(system.id) * 977u + 13u) ^ mixHash(static_cast<std::uint32_t>(bucket) * 0x9E3779B9u);
            if (unitHash(key) > core.electricalActivity) continue;
            const double when = (bucket + unitHash(key ^ 0xA5A5u)) * interval;
            if (when < timeSeconds - lookbackSeconds || when > timeSeconds) continue;
            const auto placed = synopticSystems(config, when)[system.id];
            const auto frame = tangentFrame(placed.direction);
            if (!frame.valid) continue;
            const double angle = unitHash(key ^ 0x51u) * 2.0 * kPi;
            const double distance = std::sqrt(unitHash(key ^ 0x93u)) * placed.radiusMeters * 0.7;
            const glm::dvec3 offset = (frame.east * std::cos(angle) + frame.north * std::sin(angle)) * distance;
            const glm::dvec3 strikeDirection = glm::normalize(placed.direction * config.radius + offset);
            const auto column = sampleAtmosphere(config, strikeDirection * config.radius, when, AtmosphereLod::Planet);
            const double flashHeight = 0.5 * (column.cloudBaseMeters + column.cloudTopMeters);
            LightningStrike strike;
            strike.position = strikeDirection * (config.radius + baseTerrainElevation(strikeDirection, config) + flashHeight);
            strike.timeSeconds = when;
            strike.energy = float(0.35 + 0.65 * unitHash(key ^ 0xC3u));
            strike.systemId = system.id;
            strikes.push_back(strike);
        }
    }
    std::sort(strikes.begin(), strikes.end(), [](const LightningStrike& a, const LightningStrike& b) { return a.timeSeconds > b.timeSeconds; });
    if (strikes.size() > 24) strikes.resize(24);
    return strikes;
}

double thunderDelaySeconds(double distanceMeters) {
    return std::max(0.0, distanceMeters) / kSpeedOfSound;
}

std::vector<ThunderCue> thunderCues(glm::dvec3 observer, double timeSeconds, const std::vector<LightningStrike>& strikes) {
    std::vector<ThunderCue> cues;
    cues.reserve(strikes.size());
    for (const auto& strike : strikes) {
        ThunderCue cue;
        cue.strike = strike;
        cue.distanceMeters = glm::length(strike.position - observer);
        cue.delaySeconds = thunderDelaySeconds(cue.distanceMeters);
        cue.soundTime = strike.timeSeconds + cue.delaySeconds;
        const double sinceFlash = timeSeconds - strike.timeSeconds;
        cue.flashVisible = sinceFlash >= 0.0 && sinceFlash <= 0.45;
        cue.thunderAudible = cue.distanceMeters < 60000.0 && timeSeconds >= cue.soundTime && timeSeconds < cue.soundTime + 8.0;
        cues.push_back(cue);
    }
    return cues;
}

}
