#include "world/Atmosphere.h"
#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include <algorithm>
#include <cmath>
#include <vector>

namespace {

glm::dvec3 ring(double longitude, double latitude) {
    return {std::cos(latitude) * std::cos(longitude), std::sin(latitude), std::cos(latitude) * std::sin(longitude)};
}

}

TEST_CASE("Atmosphere samples are deterministic and stay in physical ranges") {
    const fits::PlanetConfig planet;
    const glm::dvec3 position = ring(0.4, 0.2) * planet.radius;
    const auto first = fits::sampleAtmosphere(planet, position, 1200.0, fits::AtmosphereLod::Local);
    const auto second = fits::sampleAtmosphere(planet, position, 1200.0, fits::AtmosphereLod::Local);
    REQUIRE(first.temperatureC == second.temperatureC);
    REQUIRE(first.humidity == second.humidity);
    REQUIRE(first.pressureHpa == second.pressureHpa);
    REQUIRE(first.cloudWater == second.cloudWater);
    REQUIRE(first.wind == second.wind);
    REQUIRE(first.humidity >= 0.02);
    REQUIRE(first.humidity <= 0.98);
    REQUIRE(first.pressureHpa > 500);
    REQUIRE(first.pressureHpa < 1100);
    REQUIRE(first.cloudWater >= 0);
    REQUIRE(first.cloudWater <= 1);
    REQUIRE(first.electricalActivity >= 0);
    REQUIRE(first.electricalActivity <= 1);
    REQUIRE(glm::length(first.wind) < 80);
    REQUIRE(std::abs(glm::dot(glm::normalize(first.wind), glm::normalize(position))) < 0.02);
}

TEST_CASE("Finer atmosphere detail keeps the same cloud mass") {
    const fits::PlanetConfig planet;
    int dense = 0;
    int clear = 0;
    for (int i = 0; i < 24; ++i) {
        const glm::dvec3 position = ring(i * 0.47, std::sin(i * 0.7) * 0.8) * planet.radius;
        const auto coarse = fits::sampleAtmosphere(planet, position, 5000.0, fits::AtmosphereLod::Planet);
        const auto regional = fits::sampleAtmosphere(planet, position, 5000.0, fits::AtmosphereLod::Regional);
        const auto local = fits::sampleAtmosphere(planet, position, 5000.0, fits::AtmosphereLod::Local);
        if (coarse.cloudWater > 0.65) {
            REQUIRE(regional.cloudWater > 0.45);
            REQUIRE(local.cloudWater > 0.45);
            ++dense;
        }
        if (coarse.cloudWater < 0.08) {
            REQUIRE(regional.cloudWater < 0.22);
            ++clear;
        }
        if (coarse.electricalActivity > 0.4) REQUIRE(local.electricalActivity > 0.15);
    }
    REQUIRE(dense > 0);
    REQUIRE(clear > 0);
}

TEST_CASE("A cyclone keeps its identity as it travels") {
    const fits::PlanetConfig planet;
    constexpr double elapsed = 86400.0;
    const auto start = fits::synopticSystems(planet, 0);
    const auto laterSystems = fits::synopticSystems(planet, elapsed);
    int moved = 0;
    for (const auto& system : start) {
        if (system.pressureDeltaHpa > -18) continue;
        const auto& later = laterSystems[system.id];
        const double travelled = std::acos(std::clamp(glm::dot(system.direction, later.direction), -1.0, 1.0)) * planet.radius;
        if (travelled < 40000) continue;
        const auto coreLater = fits::sampleAtmosphere(planet, later.direction * planet.radius, elapsed, fits::AtmosphereLod::Planet);
        const auto abandoned = fits::sampleAtmosphere(planet, system.direction * planet.radius, elapsed, fits::AtmosphereLod::Planet);
        if (coreLater.pressureHpa < abandoned.pressureHpa - 1.0) ++moved;
    }
    REQUIRE(moved > 0);
}

TEST_CASE("Climate sets the background of the weather") {
    const fits::PlanetConfig planet;
    double equator = 0;
    double pole = 0;
    for (int i = 0; i < 10; ++i) {
        equator += fits::sampleAtmosphere(planet, ring(i * 0.5, 0.0) * planet.radius, 100.0, fits::AtmosphereLod::Planet).temperatureC;
        pole += fits::sampleAtmosphere(planet, ring(i * 0.5, 1.25) * planet.radius, 100.0, fits::AtmosphereLod::Planet).temperatureC;
    }
    REQUIRE(pole / 10.0 < equator / 10.0 - 10.0);
    const auto polar = fits::sampleAtmosphere(planet, ring(0.2, 1.3) * (planet.radius + 4000.0), 100.0, fits::AtmosphereLod::Planet);
    REQUIRE(polar.snowFraction > 0.5);
}

TEST_CASE("The same column is overhead and above the cloud") {
    const fits::PlanetConfig planet;
    const auto systems = fits::synopticSystems(planet, 800);
    const fits::SynopticSystem* storm = nullptr;
    for (const auto& system : systems)
        if (system.pressureDeltaHpa < -24 && (!storm || system.pressureDeltaHpa < storm->pressureDeltaHpa)) storm = &system;
    REQUIRE(storm != nullptr);
    const auto ground = fits::sampleAtmosphere(planet, storm->direction * planet.radius, 800, fits::AtmosphereLod::Planet);
    const glm::dvec3 above = storm->direction * (planet.radius + ground.cloudTopMeters + 800.0);
    const auto overhead = fits::sampleAtmosphere(planet, above, 800, fits::AtmosphereLod::Planet);
    REQUIRE(overhead.cloudWater == Catch::Approx(ground.cloudWater));
    REQUIRE(overhead.pressureHpa < ground.pressureHpa);
    REQUIRE(overhead.localCloud < 0.05);
    if (ground.precipitationMmPerHour > 0) {
        REQUIRE(ground.localPrecipitation > 0);
        REQUIRE(overhead.localPrecipitation == 0);
    }
}

TEST_CASE("Northern cyclones circulate") {
    const fits::PlanetConfig planet;
    const auto systems = fits::synopticSystems(planet, 0);
    int checked = 0;
    for (const auto& system : systems) {
        if (system.direction.y < 0.25 || system.pressureDeltaHpa > -18) continue;
        const double step = 0.18 * system.radiusMeters / planet.radius;
        const glm::dvec3 east(system.direction.x * std::cos(step) - system.direction.z * std::sin(step), system.direction.y,
            system.direction.x * std::sin(step) + system.direction.z * std::cos(step));
        const auto sample = fits::sampleAtmosphere(planet, glm::normalize(east) * planet.radius, 0, fits::AtmosphereLod::Planet);
        const glm::dvec3 radial = glm::normalize(east);
        glm::dvec3 eastAxis = glm::cross(radial, glm::dvec3(0, 1, 0));
        eastAxis = glm::normalize(eastAxis);
        const glm::dvec3 north = glm::normalize(glm::cross(eastAxis, radial));
        REQUIRE(glm::dot(sample.wind, north) > 2.0);
        ++checked;
    }
    REQUIRE(checked > 0);
}

TEST_CASE("Thunder waits out the distance") {
    const glm::dvec3 observer(0, 640000, 0);
    fits::LightningStrike strike;
    strike.position = observer + glm::dvec3(25000, 0, 0);
    strike.timeSeconds = 1000;
    strike.energy = 1;
    const auto flash = fits::thunderCues(observer, 1000, {strike});
    REQUIRE(flash.size() == 1);
    REQUIRE(flash[0].flashVisible);
    REQUIRE(flash[0].delaySeconds == Catch::Approx(25000.0 / 343.0).margin(0.02));
    REQUIRE_FALSE(flash[0].thunderAudible);
    const auto thunder = fits::thunderCues(observer, 1000.0 + 25000.0 / 343.0 + 0.2, {strike});
    REQUIRE(thunder[0].thunderAudible);
    REQUIRE_FALSE(thunder[0].flashVisible);
    REQUIRE(fits::thunderDelaySeconds(25000) == Catch::Approx(72.886).margin(0.01));
}

TEST_CASE("Lightning belongs to a storm cell and repeats") {
    const fits::PlanetConfig planet;
    const auto systems = fits::synopticSystems(planet, 10000);
    bool storm = false;
    for (const auto& system : systems) {
        const auto core = fits::sampleAtmosphere(planet, system.direction * planet.radius, 10000, fits::AtmosphereLod::Planet);
        if (core.electricalActivity > 0.45) storm = true;
    }
    REQUIRE(storm);
    const glm::dvec3 observer = systems[0].direction * planet.radius;
    const auto first = fits::collectLightning(planet, observer, 10000, 2.0e6, 600);
    const auto second = fits::collectLightning(planet, observer, 10000, 2.0e6, 600);
    REQUIRE_FALSE(first.empty());
    REQUIRE(first.size() == second.size());
    for (std::size_t i = 0; i < first.size(); ++i) {
        REQUIRE(first[i].timeSeconds == second[i].timeSeconds);
        REQUIRE(first[i].position == second[i].position);
        const auto& owner = systems[first[i].systemId];
        const double separation = std::acos(std::clamp(glm::dot(glm::normalize(first[i].position), owner.direction), -1.0, 1.0)) * planet.radius;
        REQUIRE(separation < owner.radiusMeters + 20000.0);
        const auto cue = fits::thunderCues(observer, first[i].timeSeconds, {first[i]});
        REQUIRE(cue[0].delaySeconds == Catch::Approx(cue[0].distanceMeters / 343.0).margin(0.01));
    }
}

TEST_CASE("Visible hemisphere carries a cloud deck") {
    const fits::PlanetConfig planet;
    const auto view = glm::normalize(glm::dvec3(0.4, 0.35, 1.0));
    int cloudy = 0;
    double peak = 0;
    for (int y = -6; y <= 6; ++y) {
        for (int x = -6; x <= 6; ++x) {
            const auto direction = glm::normalize(view + glm::dvec3(x, y, 0) * 0.12);
            const auto sample = fits::sampleAtmosphere(planet, direction * planet.radius, 1.0, fits::AtmosphereLod::Planet);
            peak = std::max(peak, sample.cloudWater);
            if (sample.cloudWater > 0.2) ++cloudy;
        }
    }
    REQUIRE(peak > 0.45);
    REQUIRE(cloudy > 8);
}

TEST_CASE("Orbit cloud cover is the planet column") {
    const fits::PlanetConfig planet;
    std::vector<std::uint8_t> cover(fits::kCloudCoverWidth * fits::kCloudCoverHeight);
    fits::writeCloudCover(planet, 2500, cover.data(), fits::kCloudCoverWidth, fits::kCloudCoverHeight);
    int maxIndex = 0;
    int minIndex = 0;
    for (int i = 0; i < int(cover.size()); ++i) {
        if (cover[i] > cover[maxIndex]) maxIndex = i;
        if (cover[i] < cover[minIndex]) minIndex = i;
    }
    REQUIRE(int(cover[maxIndex]) > int(cover[minIndex]) + 40);
    const auto pixelDirection = [&](int index) {
        const int x = index % fits::kCloudCoverWidth;
        const int y = index / fits::kCloudCoverWidth;
        const double latitude = ((y + 0.5) / fits::kCloudCoverHeight - 0.5) * 3.14159265358979323846;
        const double longitude = ((x + 0.5) / fits::kCloudCoverWidth - 0.5) * 2.0 * 3.14159265358979323846;
        return glm::dvec3(std::cos(latitude) * std::cos(longitude), std::sin(latitude), std::cos(latitude) * std::sin(longitude));
    };
    const auto bright = fits::sampleAtmosphere(planet, pixelDirection(maxIndex) * planet.radius, 2500, fits::AtmosphereLod::Planet);
    const auto dark = fits::sampleAtmosphere(planet, pixelDirection(minIndex) * planet.radius, 2500, fits::AtmosphereLod::Planet);
    REQUIRE(bright.cloudWater > dark.cloudWater);
    REQUIRE(int(cover[maxIndex]) == int(std::clamp(bright.cloudWater, 0.0, 1.0) * 255.0));
}
