#pragma once

#include "world/Planet.h"
#include <array>
#include <cstdint>
#include <vector>

namespace fits {

constexpr int kSynopticSystems = 8;
constexpr int kCloudCoverWidth = 128;
constexpr int kCloudCoverHeight = 64;
constexpr double kSpeedOfSound = 343.0;

enum class AtmosphereLod : std::uint8_t { Planet = 0, Regional = 1, Local = 2 };

struct SynopticSystem {
    glm::dvec3 direction{};
    double radiusMeters = 0;
    double angularSpeed = 0;
    double pressureDeltaHpa = 0;
    double moistureAnomaly = 0;
    double temperatureDeltaC = 0;
    int id = 0;
};

struct AtmosphereSample {
    double temperatureC = 15;
    double humidity = 0.5;
    double pressureHpa = 1013;
    glm::dvec3 wind{};
    double cloudWater = 0;
    double cloudBaseMeters = 1400;
    double cloudTopMeters = 2800;
    double precipitationMmPerHour = 0;
    double snowFraction = 0;
    double electricalActivity = 0;
    double localCloud = 0;
    double localPrecipitation = 0;
    double altitudeMeters = 0;
};

struct LightningStrike {
    glm::dvec3 position{};
    double timeSeconds = 0;
    float energy = 0;
    int systemId = -1;
};

struct ThunderCue {
    LightningStrike strike{};
    double distanceMeters = 0;
    double delaySeconds = 0;
    double soundTime = 0;
    bool flashVisible = false;
    bool thunderAudible = false;
};

std::array<SynopticSystem, kSynopticSystems> synopticSystems(const PlanetConfig& config, double timeSeconds);
AtmosphereSample sampleAtmosphere(const PlanetConfig& config, glm::dvec3 worldPosition, double timeSeconds, AtmosphereLod lod);
void writeCloudCover(const PlanetConfig& config, double timeSeconds, std::uint8_t* pixels, int width, int height);
std::vector<LightningStrike> collectLightning(const PlanetConfig& config, glm::dvec3 observer, double timeSeconds, double radiusMeters, double lookbackSeconds);
std::vector<ThunderCue> thunderCues(glm::dvec3 observer, double timeSeconds, const std::vector<LightningStrike>& strikes);
double thunderDelaySeconds(double distanceMeters);

}
