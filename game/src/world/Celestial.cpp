#include "world/Celestial.h"
#include "world/TerrainDensity.h"
#include <glm/gtc/quaternion.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>

namespace fits {
namespace {

constexpr double kPi = 3.14159265358979323846;

double craterProfile(double d, double rimRadius, double depth) {
    const double r = d / rimRadius;
    if (r >= 1.45) return 0.0;
    const double bowl = r < 1.0 ? (r * r - 1.0) * depth : 0.0;
    const double rim = std::exp(-std::pow((r - 1.02) / 0.18, 2.0)) * depth * 0.32;
    return bowl + rim;
}

glm::dvec3 poleAxis() { return {0.0, 1.0, 0.0}; }

glm::dvec3 spinAboutPole(glm::dvec3 vector, double angle) {
    const glm::dvec3 pole = poleAxis();
    const double c = std::cos(angle);
    const double s = std::sin(angle);
    const glm::dvec3 radial = pole * glm::dot(vector, pole);
    const glm::dvec3 planar = vector - radial;
    return radial + planar * c + glm::cross(pole, planar) * s;
}

glm::dvec3 toCrust(glm::dvec3 inertial, double sidereal) { return spinAboutPole(inertial, -sidereal); }

glm::dvec3 toInertial(glm::dvec3 crust, double sidereal) { return spinAboutPole(crust, sidereal); }

double gravitationalParameter(double surfaceGravity, double radius) { return surfaceGravity * radius * radius; }

void requireSeparated(const PlanetConfig& earth, const MoonConfig& moon, const SolarSystemConfig& system) {
    const double earthCompanion = system.companionSeparation - earth.radius - system.companionRadius;
    const double earthMoon = moon.orbitRadius - earth.radius - moon.radius;
    const double moonCompanion = std::abs(moon.orbitRadius - system.companionSeparation) - moon.radius - system.companionRadius;
    const double sunClearance = system.earthOrbitRadius - system.sunRadius - system.companionSeparation - moon.orbitRadius;
    if (earth.radius <= 0 || system.companionRadius <= 0 || system.companionSeparation <= 0 || moon.radius <= 0 || moon.orbitRadius <= 0
        || system.sunRadius <= 0 || system.earthOrbitRadius <= 0 || system.solarDaySeconds <= 0 || system.companionSiderealSeconds <= 0
        || system.sunGravitationalParameter <= 0 || earthCompanion < 500'000.0 || earthMoon < 100'000.0 || moonCompanion < 500'000.0
        || sunClearance <= 0.0 || !std::isfinite(earthCompanion))
        throw std::invalid_argument("Celestial orbits intersect or are not finite");
}

PlanetMesh buildDisplacedMesh(double radius, int patchesPerEdge, int segments, float cavity,
    const auto& elevation, const auto& normalAt) {
    if (patchesPerEdge < 1 || patchesPerEdge > 16 || segments < 2 || segments > 64 || radius <= 0)
        throw std::invalid_argument("Invalid body mesh dimensions");
    PlanetMesh mesh;
    const int patchCount = 6 * patchesPerEdge * patchesPerEdge;
    mesh.vertices.reserve(std::size_t(patchCount) * (segments + 1) * (segments + 1));
    mesh.indices.reserve(std::size_t(patchCount) * segments * segments * 6);
    for (int face = 0; face < 6; ++face) {
        for (int py = 0; py < patchesPerEdge; ++py) {
            for (int px = 0; px < patchesPerEdge; ++px) {
                const double u0 = -1.0 + 2.0 * px / patchesPerEdge;
                const double v0 = -1.0 + 2.0 * py / patchesPerEdge;
                const double width = 2.0 / patchesPerEdge;
                TerrainPatch patch{cubeDirection(face, u0 + width * 0.5, v0 + width * 0.5) * radius,
                    std::uint32_t(mesh.indices.size()), std::uint32_t(segments * segments * 6)};
                const auto base = std::uint32_t(mesh.vertices.size());
                for (int y = 0; y <= segments; ++y) {
                    for (int x = 0; x <= segments; ++x) {
                        const double u = u0 + width * x / segments;
                        const double v = v0 + width * y / segments;
                        const auto dir = cubeDirection(face, u, v);
                        const auto pos = dir * (radius + elevation(dir));
                        mesh.vertices.push_back({glm::vec3(pos - patch.origin), glm::vec3(normalAt(dir)),
                            float(elevation(dir)), cavity});
                    }
                }
                for (int y = 0; y < segments; ++y) {
                    for (int x = 0; x < segments; ++x) {
                        const auto a = base + std::uint32_t(y * (segments + 1) + x);
                        const auto b = a + 1;
                        const auto c = a + std::uint32_t(segments + 1);
                        const auto d = c + 1;
                        mesh.indices.insert(mesh.indices.end(), {a, b, c, b, d, c});
                    }
                }
                mesh.patches.push_back(patch);
            }
        }
    }
    return mesh;
}

glm::dvec3 finiteNormal(glm::dvec3 direction, double radius, const auto& positionAt) {
    direction = glm::normalize(direction);
    const auto tangent = glm::normalize(glm::cross(direction, std::abs(direction.y) < 0.9 ? glm::dvec3(0, 1, 0) : glm::dvec3(1, 0, 0)));
    const auto bitangent = glm::cross(direction, tangent);
    const double epsilon = 2.0 / radius;
    const auto du = positionAt(direction + tangent * epsilon) - positionAt(direction - tangent * epsilon);
    const auto dv = positionAt(direction + bitangent * epsilon) - positionAt(direction - bitangent * epsilon);
    return glm::normalize(glm::cross(du, dv));
}

}

double keplerPeriod(double semiMajorAxis, double gravitationalParameter) {
    if (semiMajorAxis <= 0 || gravitationalParameter <= 0) throw std::invalid_argument("Kepler inputs must be positive");
    return 2.0 * kPi * std::sqrt(semiMajorAxis * semiMajorAxis * semiMajorAxis / gravitationalParameter);
}

double moonElevation(glm::dvec3 direction, const MoonConfig& config) {
    direction = glm::normalize(direction);
    const double highlands = proceduralNoise(direction * 2.8, config.seed + 11) * 1800.0
        + proceduralNoise(direction * 7.5, config.seed + 23) * 650.0
        + proceduralNoise(direction * 24.0, config.seed + 37) * 180.0
        + proceduralNoise(direction * 75.0, config.seed + 53) * 42.0;
    const double mariaMask = glm::smoothstep(-0.2, 0.35, proceduralNoise(direction * 1.65, config.seed + 71));
    double height = glm::mix(-450.0 + highlands * 0.25, highlands, mariaMask);

    const std::array<std::pair<glm::dvec3, glm::dvec2>, 8> craters{{
        {glm::normalize(glm::dvec3(0.0, -1.0, 0.04)), {0.12, 2400.0}},
        {glm::normalize(glm::dvec3(0.32, 0.18, -0.93)), {0.22, 2900.0}},
        {glm::normalize(glm::dvec3(-0.45, -0.28, -0.85)), {0.18, 2300.0}},
        {glm::normalize(glm::dvec3(0.12, -0.52, -0.84)), {0.14, 1900.0}},
        {glm::normalize(glm::dvec3(-0.22, 0.44, -0.87)), {0.16, 2100.0}},
        {glm::normalize(glm::dvec3(0.58, -0.14, -0.80)), {0.11, 1500.0}},
        {glm::normalize(glm::dvec3(-0.12, 0.08, -0.99)), {0.09, 1350.0}},
        {glm::normalize(glm::dvec3(0.26, 0.62, -0.74)), {0.15, 1800.0}},
    }};
    for (const auto& [center, params] : craters) {
        const double angle = std::acos(std::clamp(glm::dot(direction, center), -1.0, 1.0));
        height += craterProfile(angle, params.x, params.y);
    }
    const double microCraters = 1.0 - std::abs(proceduralNoise(direction * 48.0, config.seed + 89) * 2.0 - 1.0);
    height -= glm::smoothstep(0.62, 0.92, microCraters) * 190.0;
    return height;
}

glm::dvec3 moonSurfacePosition(glm::dvec3 direction, const MoonConfig& config) {
    direction = glm::normalize(direction);
    return direction * (config.radius + moonElevation(direction, config));
}

glm::dvec3 moonSurfaceNormal(glm::dvec3 direction, const MoonConfig& config) {
    return finiteNormal(direction, config.radius, [&](glm::dvec3 sample) { return moonSurfacePosition(sample, config); });
}

PlanetMesh buildMoonMesh(const MoonConfig& config, int patchesPerEdge, int segments) {
    return buildDisplacedMesh(config.radius, patchesPerEdge, segments, -1.0f,
        [&](glm::dvec3 dir) { return moonElevation(dir, config); },
        [&](glm::dvec3 dir) { return moonSurfaceNormal(dir, config); });
}

double companionElevation(glm::dvec3 direction, const SolarSystemConfig& config) {
    direction = glm::normalize(direction);
    const double continents = proceduralNoise(direction * 2.2, config.companionSeed) * 2400.0
        + proceduralNoise(direction * 6.4, config.companionSeed + 17) * 780.0
        + proceduralNoise(direction * 17.0, config.companionSeed + 29) * 180.0;
    const double ocean = glm::smoothstep(-0.2, 0.45, proceduralNoise(direction * 1.35, config.companionSeed + 41));
    double height = glm::mix(-1600.0, continents, ocean);
    height += direction.y * direction.y * 1100.0;
    return height;
}

glm::dvec3 companionSurfacePosition(glm::dvec3 direction, const SolarSystemConfig& config) {
    direction = glm::normalize(direction);
    return direction * (config.companionRadius + companionElevation(direction, config));
}

glm::dvec3 companionSurfaceNormal(glm::dvec3 direction, const SolarSystemConfig& config) {
    return finiteNormal(direction, config.companionRadius, [&](glm::dvec3 sample) { return companionSurfacePosition(sample, config); });
}

PlanetMesh buildCompanionMesh(const SolarSystemConfig& config, int patchesPerEdge, int segments) {
    return buildDisplacedMesh(config.companionRadius, patchesPerEdge, segments, -2.0f,
        [&](glm::dvec3 dir) { return companionElevation(dir, config); },
        [&](glm::dvec3 dir) { return companionSurfaceNormal(dir, config); });
}

CelestialState evaluateSystem(const PlanetConfig& earth, double universeSeconds, const MoonConfig& moon, const SolarSystemConfig& system) {
    if (!std::isfinite(universeSeconds)) throw std::invalid_argument("Universe time must be finite");
    requireSeparated(earth, moon, system);
    const auto site = makeCaveSite(earth);
    const glm::dvec3 pole = poleAxis();
    glm::dvec3 siteEquator = site.up - pole * glm::dot(site.up, pole);
    if (glm::dot(siteEquator, siteEquator) < 1e-10) siteEquator = glm::dvec3(0, 0, 1);
    siteEquator = glm::normalize(siteEquator);
    const glm::dvec3 meridianEast = glm::normalize(glm::cross(pole, siteEquator));

    const double year = keplerPeriod(system.earthOrbitRadius, system.sunGravitationalParameter);
    const double siderealRate = 2.0 * kPi * (1.0 / system.solarDaySeconds + 1.0 / year);
    const double sidereal = siderealRate * universeSeconds;
    const double theta = 2.0 * kPi * universeSeconds / year;
    const double declination = std::asin(std::clamp(std::sin(system.obliquityRadians) * std::sin(theta), -1.0, 1.0));
    const double cosDeclination = std::cos(declination);
    const glm::dvec3 sunInertial = meridianEast * (std::sin(theta) * cosDeclination)
        + pole * std::sin(declination)
        + siteEquator * (std::cos(theta) * cosDeclination);
    const glm::dvec3 sunCrust = glm::normalize(toCrust(sunInertial, sidereal));

    const double scenicTime = universeSecondsForSolarHours(17.35);
    const double scenicSidereal = siderealRate * scenicTime;
    const glm::dvec3 east = glm::normalize(glm::cross(pole, site.up));
    const glm::dvec3 north = glm::normalize(glm::cross(east, site.up));
    const glm::dvec2 valleyAxis(-0.8848, 0.4659);
    const glm::dvec3 valley = glm::normalize(east * valleyAxis.x + north * valleyAxis.y);
    const double elevation = system.scenicElevationRadians;
    const glm::dvec3 desired = glm::normalize(valley * std::cos(elevation) + site.up * std::sin(elevation));

    const glm::dvec3 orbitEast = toInertial(desired, scenicSidereal);
    glm::dvec3 orbitNorth = glm::cross(pole, orbitEast);
    if (glm::dot(orbitNorth, orbitNorth) < 1e-10) orbitNorth = glm::cross(glm::dvec3(1, 0, 0), orbitEast);
    orbitNorth = glm::normalize(orbitNorth);
    const glm::dvec3 orbitPole = glm::normalize(glm::cross(orbitEast, orbitNorth));
    const double binaryPeriod = keplerPeriod(system.companionSeparation,
        gravitationalParameter(earth.surfaceGravity, earth.radius) + gravitationalParameter(system.companionGravity, system.companionRadius));
    const double anomaly = 2.0 * kPi * (universeSeconds - scenicTime) / binaryPeriod;
    const glm::dvec3 companionInertial = (orbitEast * std::cos(anomaly) + orbitNorth * std::sin(anomaly)) * system.companionSeparation;
    const glm::dvec3 companionCrust = toCrust(companionInertial, sidereal);

    const double moonPeriod = keplerPeriod(moon.orbitRadius, gravitationalParameter(earth.surfaceGravity, earth.radius));
    const double moonAngle = 2.0 * kPi * universeSeconds / moonPeriod;
    const double inclination = moon.orbitInclinationRadians;
    const glm::dvec3 moonInertial = (meridianEast * std::cos(moonAngle)
        + (pole * std::sin(inclination) + siteEquator * std::cos(inclination)) * std::sin(moonAngle)) * moon.orbitRadius;
    const glm::dvec3 moonCrust = toCrust(moonInertial, sidereal);

    const double spin = 2.0 * kPi * universeSeconds / system.companionSiderealSeconds;
    const glm::dvec3 spunNorth = orbitPole;
    const glm::dvec3 spunForward = orbitEast * std::cos(spin) + orbitNorth * std::sin(spin);
    const glm::dvec3 spunEast = glm::normalize(glm::cross(spunNorth, spunForward));
    const glm::dmat3 inertialBasis(spunEast, spunNorth, glm::normalize(spunForward));
    const glm::dvec3 crustX = toCrust(inertialBasis[0], sidereal);
    const glm::dvec3 crustY = toCrust(inertialBasis[1], sidereal);
    const glm::dvec3 crustZ = toCrust(inertialBasis[2], sidereal);
    const glm::dquat rotation = glm::normalize(glm::quat_cast(glm::dmat3(crustX, crustY, crustZ)));

    CelestialState state;
    state.sunDirection = sunCrust;
    state.sunPosition = sunCrust * system.earthOrbitRadius;
    state.sunRadius = system.sunRadius;
    state.moonPosition = moonCrust;
    state.moonDirection = glm::normalize(moonCrust);
    state.moonRadius = moon.radius;
    state.moonPhase = 0.5 * (1.0 - glm::dot(state.moonDirection, sunCrust));
    state.moonSpin = moonAngle;
    state.companionPosition = companionCrust;
    state.companionDirection = glm::normalize(companionCrust);
    state.companionRadius = system.companionRadius;
    state.companionPhase = 0.5 * (1.0 - glm::dot(state.companionDirection, sunCrust));
    state.companionSpin = spin;
    state.companionRotation = glm::dvec4(rotation.x, rotation.y, rotation.z, rotation.w);
    state.solarHours = solarHoursFromUniverse(universeSeconds);
    state.universeSeconds = universeSeconds;
    return state;
}

CelestialState evaluateCelestial(const PlanetConfig& earth, double solarHours, const MoonConfig& moon) {
    if (!std::isfinite(solarHours)) throw std::invalid_argument("Invalid celestial configuration");
    return evaluateSystem(earth, universeSecondsForSolarHours(solarHours), moon);
}

glm::dvec3 combinedGravityAt(glm::dvec3 worldPosition, const PlanetConfig& earth, const CelestialState& celestial, const MoonConfig& moon, const SolarSystemConfig& system) {
    const auto pull = [](glm::dvec3 position, glm::dvec3 center, double gravitationalParameter) {
        const glm::dvec3 offset = position - center;
        const double distanceSquared = glm::dot(offset, offset);
        if (distanceSquared < 1.0) return glm::dvec3(0.0);
        const double distance = std::sqrt(distanceSquared);
        return -(offset / distance) * (gravitationalParameter / distanceSquared);
    };
    const glm::dvec3 gEarth = gravityAt(worldPosition, earth);
    const glm::dvec3 gMoon = pull(worldPosition, celestial.moonPosition, gravitationalParameter(moon.surfaceGravity, moon.radius));
    const glm::dvec3 gCompanion = pull(worldPosition, celestial.companionPosition, gravitationalParameter(system.companionGravity, system.companionRadius));
    const glm::dvec3 gSun = pull(worldPosition, celestial.sunPosition, system.sunGravitationalParameter);
    return gEarth + gMoon + gCompanion + gSun;
}

}
