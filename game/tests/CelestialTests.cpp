#include "world/Celestial.h"
#include "world/TerrainDensity.h"
#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include <algorithm>
#include <cmath>

TEST_CASE("Celestial mechanics places Sun and Moon consistently and computes lunar gravity") {
    const fits::PlanetConfig earth;
    const fits::MoonConfig moon;
    const auto sunset = fits::evaluateCelestial(earth, 17.35, moon);
    const auto noon = fits::evaluateCelestial(earth, 12.0, moon);
    const auto night = fits::evaluateCelestial(earth, 0.0, moon);

    REQUIRE(glm::length(sunset.sunDirection) == Catch::Approx(1.0));
    REQUIRE(glm::length(sunset.moonDirection) == Catch::Approx(1.0));
    REQUIRE(glm::length(sunset.moonPosition) == Catch::Approx(moon.orbitRadius));
    REQUIRE(sunset.moonPhase >= 0.0);
    REQUIRE(sunset.moonPhase <= 1.0);

    const auto siteUp = fits::makeCaveSite(earth).up;
    REQUIRE(glm::dot(noon.sunDirection, siteUp) > glm::dot(sunset.sunDirection, siteUp));
    REQUIRE(glm::dot(sunset.sunDirection, siteUp) > 0.02);
    REQUIRE(glm::dot(sunset.sunDirection, siteUp) < 0.35);
    REQUIRE(glm::dot(night.sunDirection, siteUp) < -0.2);

    const auto lunarSurface = sunset.moonPosition - sunset.moonDirection * moon.radius;
    const auto gLunar = fits::combinedGravityAt(lunarSurface, earth, sunset, moon);
    REQUIRE(glm::length(gLunar) == Catch::Approx(moon.surfaceGravity).margin(0.10));
    REQUIRE(glm::dot(glm::normalize(gLunar), sunset.moonDirection) == Catch::Approx(1.0).margin(0.01));
}

TEST_CASE("Moon mesh has Shackleton south crater and outward triangles") {
    const fits::MoonConfig moon;
    const double southPole = fits::moonElevation({0, -1, 0}, moon);
    const double rim = fits::moonElevation(glm::normalize(glm::dvec3(0.12, -0.99, 0.04)), moon);
    REQUIRE(southPole < rim - 500.0);

    const auto mesh = fits::buildMoonMesh(moon, 2, 8);
    REQUIRE(mesh.patches.size() == 24);
    for (const auto& patch : mesh.patches) {
        for (std::uint32_t i = patch.firstIndex; i < patch.firstIndex + patch.indexCount; i += 3) {
            const auto a = glm::dvec3(mesh.vertices[mesh.indices[i]].position);
            const auto b = glm::dvec3(mesh.vertices[mesh.indices[i + 1]].position);
            const auto c = glm::dvec3(mesh.vertices[mesh.indices[i + 2]].position);
            REQUIRE(glm::dot(glm::cross(b - a, c - a), a + patch.origin) > 0);
            REQUIRE(mesh.vertices[mesh.indices[i]].cavity == Catch::Approx(-1.0f));
        }
    }
}

TEST_CASE("Earth solar day is 24 real hours and the Sun is a body") {
    const fits::PlanetConfig earth;
    const fits::SolarSystemConfig system;
    const auto siteUp = fits::makeCaveSite(earth).up;
    const auto noon = fits::evaluateSystem(earth, 0.0);
    const auto nextNoon = fits::evaluateSystem(earth, system.solarDaySeconds);
    const auto midnight = fits::evaluateSystem(earth, system.solarDaySeconds * 0.5);
    REQUIRE(glm::dot(noon.sunDirection, nextNoon.sunDirection) > 0.999);
    REQUIRE(glm::dot(noon.sunDirection, siteUp) > glm::dot(midnight.sunDirection, siteUp));
    REQUIRE(glm::dot(midnight.sunDirection, siteUp) < -0.2);
    REQUIRE(noon.solarHours == Catch::Approx(12.0).margin(1e-6));
    REQUIRE(fits::solarHoursFromUniverse(system.solarDaySeconds) == Catch::Approx(12.0).margin(1e-6));

    REQUIRE(glm::length(noon.sunPosition) == Catch::Approx(system.earthOrbitRadius).epsilon(1e-6));
    REQUIRE(glm::dot(glm::normalize(noon.sunPosition), noon.sunDirection) == Catch::Approx(1.0));
    const double sunAngularRadius = std::asin(system.sunRadius / glm::length(noon.sunPosition));
    REQUIRE(glm::degrees(sunAngularRadius) == Catch::Approx(0.266).margin(0.01));

    const double year = fits::keplerPeriod(system.earthOrbitRadius, system.sunGravitationalParameter);
    const auto solstice = fits::evaluateSystem(earth, year * 0.25);
    REQUIRE(std::abs(glm::dot(solstice.sunDirection, glm::dvec3(0, 1, 0))) > 0.3);
    REQUIRE(std::abs(glm::dot(noon.sunDirection, glm::dvec3(0, 1, 0))) < 0.05);
}

TEST_CASE("Companion looks huge from Earth, stays clear of every body, and spins") {
    const fits::PlanetConfig earth;
    const fits::MoonConfig moon;
    const fits::SolarSystemConfig system;
    const auto site = fits::makeCaveSite(earth);
    const auto sunset = fits::evaluateCelestial(earth, 17.35, moon);
    const glm::dvec3 surface = site.up * earth.radius;
    const double distance = glm::length(sunset.companionPosition - surface);
    const double diameter = 2.0 * std::asin(system.companionRadius / distance);
    REQUIRE(system.companionRadius < earth.radius);
    REQUIRE(glm::degrees(diameter) > 24.0);
    const glm::dvec3 toward = glm::normalize(sunset.companionPosition - surface);
    const double apparent = std::asin(std::clamp(glm::dot(toward, site.up), -1.0, 1.0));
    REQUIRE(apparent > glm::radians(10.0));
    REQUIRE(apparent < glm::radians(28.0));
    const double elevation = std::asin(std::clamp(glm::dot(sunset.companionDirection, site.up), -1.0, 1.0));
    REQUIRE(elevation > glm::radians(8.0));
    REQUIRE(elevation < glm::radians(50.0));
    const double sunSeparation = std::acos(std::clamp(glm::dot(sunset.companionDirection, sunset.sunDirection), -1.0, 1.0));
    REQUIRE(sunSeparation > glm::radians(4.0));

    const double groundGap = system.companionSeparation - earth.radius - system.companionRadius;
    const double moonGap = std::abs(moon.orbitRadius - system.companionSeparation) - moon.radius - system.companionRadius;
    REQUIRE(groundGap > 500'000.0);
    REQUIRE(moonGap > 500'000.0);
    REQUIRE(system.companionSeparation > 2.44 * earth.radius);

    const double year = fits::keplerPeriod(system.earthOrbitRadius, system.sunGravitationalParameter);
    for (int sample = 0; sample < 360; ++sample) {
        const double t = year * (double(sample) / 360.0);
        const auto state = fits::evaluateSystem(earth, t, moon, system);
        REQUIRE(glm::length(state.companionPosition) == Catch::Approx(system.companionSeparation).epsilon(1e-5));
        REQUIRE(glm::length(state.moonPosition) == Catch::Approx(moon.orbitRadius).epsilon(1e-5));
        REQUIRE(glm::length(state.sunPosition) == Catch::Approx(system.earthOrbitRadius).epsilon(1e-5));
        REQUIRE(glm::length(state.moonPosition - state.companionPosition) > moon.radius + system.companionRadius + 500'000.0);
        REQUIRE(glm::length(state.sunPosition) > system.sunRadius + earth.radius);
    }

    const auto spun = fits::evaluateSystem(earth, system.companionSiderealSeconds);
    const auto origin = fits::evaluateSystem(earth, 0.0);
    REQUIRE(spun.companionSpin - origin.companionSpin == Catch::Approx(6.283185307179586).margin(1e-4));
    const glm::dvec3 axis = fits::rotateBody(sunset.companionRotation, glm::dvec3(0, 1, 0));
    const glm::dvec3 east = fits::rotateBody(sunset.companionRotation, glm::dvec3(1, 0, 0));
    const glm::dvec3 north = fits::rotateBody(sunset.companionRotation, glm::dvec3(0, 0, 1));
    REQUIRE(glm::length(axis) == Catch::Approx(1.0));
    REQUIRE(glm::dot(axis, east) == Catch::Approx(0.0).margin(1e-6));
    REQUIRE(glm::dot(glm::cross(east, axis), north) == Catch::Approx(1.0).margin(1e-5));
    const auto later = fits::evaluateSystem(earth, 3600.0);
    const auto halfTurn = fits::evaluateSystem(earth, 12.0 * 3600.0);
    REQUIRE(glm::dot(sunset.companionDirection, later.companionDirection) < 0.95);
    REQUIRE(glm::dot(origin.moonDirection, halfTurn.moonDirection) < 0.999);

    const double sameDay = fits::retargetSolarHours(sunset.universeSeconds, 17.35);
    REQUIRE(sameDay == Catch::Approx(sunset.universeSeconds).margin(1e-4));
    const double noonSameDay = fits::retargetSolarHours(sunset.universeSeconds, 12.0);
    REQUIRE(fits::solarHoursFromUniverse(noonSameDay) == Catch::Approx(12.0).margin(1e-6));
}
