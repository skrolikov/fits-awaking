#pragma once

#include "world/Planet.h"
#include <glm/gtc/quaternion.hpp>
#include <cmath>
#include <cstdint>

namespace fits {

struct MoonConfig {
    double radius = 174'000.0;
    double surfaceGravity = 1.62;
    double orbitRadius = 9'600'000.0;
    double orbitInclinationRadians = 0.0898;
    std::uint32_t seed = 4551;
};

struct SolarSystemConfig {
    double sunRadius = 696'000'000.0;
    double sunGravitationalParameter = 1.32712440018e20;
    double earthOrbitRadius = 149'597'870'700.0;
    double solarDaySeconds = 86'400.0;
    double obliquityRadians = 0.409092804;
    double companionRadius = 420'000.0;
    double companionGravity = 9.81 * 420'000.0 / 640'000.0;
    double companionSeparation = 1'800'000.0;
    double companionSiderealSeconds = 11.0 * 3'600.0;
    double scenicElevationRadians = 0.59690260;
    std::uint32_t companionSeed = 4552;
};

struct CelestialState {
    glm::dvec3 sunDirection{0, 0, 1};
    glm::dvec3 sunPosition{0, 0, 149'597'870'700.0};
    double sunRadius = 696'000'000.0;
    glm::dvec3 moonPosition{0, 0, 9'600'000.0};
    glm::dvec3 moonDirection{0, 0, 1};
    double moonRadius = 174'000.0;
    double moonPhase = 0.5;
    double moonSpin = 0;
    glm::dvec3 companionPosition{0, 0, 1'800'000.0};
    glm::dvec3 companionDirection{0, 0, 1};
    double companionRadius = 420'000.0;
    double companionPhase = 0.5;
    double companionSpin = 0;
    glm::dvec4 companionRotation{0, 0, 0, 1};
    double solarHours = 17.35;
    double universeSeconds = 0;
};

inline double solarHoursFromUniverse(double seconds) {
    double hours = std::fmod(12.0 + seconds / 3600.0, 24.0);
    if (hours < 0.0) hours += 24.0;
    return hours;
}

inline double universeSecondsForSolarHours(double hours) {
    double wrapped = std::fmod(hours, 24.0);
    if (wrapped < 0.0) wrapped += 24.0;
    return (wrapped - 12.0) * 3600.0;
}

inline double retargetSolarHours(double universeSeconds, double hours) {
    double wrapped = std::fmod(hours, 24.0);
    if (wrapped < 0.0) wrapped += 24.0;
    const double sinceMidnight = universeSeconds + 12.0 * 3600.0;
    const double day = std::floor(sinceMidnight / 86400.0);
    return day * 86400.0 + wrapped * 3600.0 - 12.0 * 3600.0;
}

inline glm::dvec3 rotateBody(glm::dvec4 rotation, glm::dvec3 offset) {
    const glm::dquat quaternion(rotation.w, rotation.x, rotation.y, rotation.z);
    return quaternion * offset;
}

double keplerPeriod(double semiMajorAxis, double gravitationalParameter);
double moonElevation(glm::dvec3 direction, const MoonConfig& config = {});
glm::dvec3 moonSurfacePosition(glm::dvec3 direction, const MoonConfig& config = {});
glm::dvec3 moonSurfaceNormal(glm::dvec3 direction, const MoonConfig& config = {});
PlanetMesh buildMoonMesh(const MoonConfig& config = {}, int patchesPerEdge = 3, int segments = 20);
double companionElevation(glm::dvec3 direction, const SolarSystemConfig& config = {});
glm::dvec3 companionSurfacePosition(glm::dvec3 direction, const SolarSystemConfig& config = {});
glm::dvec3 companionSurfaceNormal(glm::dvec3 direction, const SolarSystemConfig& config = {});
PlanetMesh buildCompanionMesh(const SolarSystemConfig& config = {}, int patchesPerEdge = 4, int segments = 32);
CelestialState evaluateSystem(const PlanetConfig& earth, double universeSeconds, const MoonConfig& moon = {}, const SolarSystemConfig& system = {});
CelestialState evaluateCelestial(const PlanetConfig& earth, double solarHours, const MoonConfig& moon = {});
glm::dvec3 combinedGravityAt(glm::dvec3 worldPosition, const PlanetConfig& earth, const CelestialState& celestial, const MoonConfig& moon = {}, const SolarSystemConfig& system = {});

}
