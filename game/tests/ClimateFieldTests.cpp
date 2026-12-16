#include "world/ClimateField.h"
#include "world/Climate.h"
#include "world/WorldGeneration.h"
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <future>
#include <limits>
#include <vector>

using Catch::Approx;

namespace {

constexpr double pi = 3.14159265358979323846;

glm::dvec3 point(double x, double y, int width = 128, int height = 33) {
    const double longitude = (x / width - 0.5) * pi * 2.0;
    const double latitude = (y / (height - 1) - 0.5) * pi;
    return {std::cos(latitude) * std::cos(longitude), std::sin(latitude), std::cos(latitude) * std::sin(longitude)};
}

std::array<double, 8> values(const fits::ClimateFieldSample& sample) {
    return {sample.temperature, sample.humidity, sample.moisture, sample.rainfall, sample.ocean,
        sample.wind.x, sample.wind.y, sample.wind.z};
}

}

TEST_CASE("Ocean evaporation sustains climate moisture while dry continents lose their supply") {
    const fits::PlanetConfig planet;
    constexpr int width = 32, height = 17;
    const std::vector<double> ocean(width * height, -100.0), dry(width * height, 100.0);
    const fits::ClimateAtlas wet(width, height, ocean, planet), desert(width, height, dry, planet);
    for (int x = 0; x < width; x += 3) {
        const auto dir = point(x, height / 2, width, height);
        const auto a = wet.sample(dir, 0), b = desert.sample(dir, 0);
        REQUIRE(a.ocean == Approx(1));
        REQUIRE(b.ocean == 0);
        REQUIRE(a.humidity > b.humidity + 0.3);
        REQUIRE(a.rainfall > b.rainfall * 3.0);
        REQUIRE(a.moisture > b.moisture + 0.2);
        REQUIRE(wet.sample(dir, 3400).temperature < a.temperature - 0.7);
    }
}

TEST_CASE("A mountain barrier enhances windward rainfall and dries its lee") {
    const fits::PlanetConfig planet;
    constexpr int width = 128, height = 33;
    std::vector<double> flat(width * height, 100.0), ridge;
    for (int y = 0; y < height; ++y)
        for (int x = 96; x < width; ++x) flat[std::size_t(y * width + x)] = -500.0;
    ridge = flat;
    for (int y = 1; y < height - 1; ++y)
        for (int x = 82; x <= 95; ++x) ridge[std::size_t(y * width + x)] += 3500.0 * std::exp(-std::pow((x - 90.0) / 4.0, 2.0));
    const fits::ClimateAtlas plain(width, height, flat, planet), mountain(width, height, ridge, planet);
    const auto lee = point(80, 16);
    const auto before = plain.sample(lee, 100), after = mountain.sample(lee, 100);
    CAPTURE(before.humidity, after.humidity, before.moisture, after.moisture);
    REQUIRE(after.humidity < before.humidity * 0.8);
    REQUIRE(after.moisture < before.moisture * 0.8);
    double windward = 0, flatRain = 0, peakRatio = 0;
    for (int x = 91; x <= 95; ++x) {
        const double liftedRain = mountain.sample(point(x, 16), 0).rainfall;
        const double baselineRain = plain.sample(point(x, 16), 0).rainfall;
        windward += liftedRain;
        flatRain += baselineRain;
        peakRatio = std::max(peakRatio, liftedRain / baselineRain);
    }
    CAPTURE(windward, flatRain, peakRatio);
    REQUIRE(windward > flatRain);
    REQUIRE(peakRatio > 1.5);
}

TEST_CASE("The climate ocean wraps around longitude and excludes isolated below sea level basins") {
    constexpr int width = 32, height = 17;
    std::vector<double> bed(width * height, 500.0);
    for (int y = 3; y <= 13; ++y)
        for (int x = 0; x < width; ++x)
            if (x < 4 || x > 27) bed[std::size_t(y * width + x)] = -300.0;
    bed[std::size_t(8 * width + 16)] = -1000.0;
    const fits::ClimateAtlas atlas(width, height, bed, {});
    REQUIRE(atlas.sample(point(1, 8, width, height), 0).ocean == Approx(1));
    REQUIRE(atlas.sample(point(30, 8, width, height), 0).ocean == Approx(1));
    REQUIRE(atlas.sample(point(16, 8, width, height), 0).ocean == 0);
    REQUIRE(atlas.sample(point(17, 8, width, height), 0).ocean == 0);
}

TEST_CASE("Climate fields remain bounded tangent and continuous at grid lines seams and poles") {
    const fits::PlanetConfig planet;
    for (int face = 0; face < 6; ++face) {
        for (int y = 0; y <= 4; ++y) {
            for (int x = 0; x <= 4; ++x) {
                const auto dir = fits::cubeDirection(face, -1.0 + x * 0.5, -1.0 + y * 0.5);
                const auto climate = fits::sampleClimateField(dir, 0, planet);
                for (auto value : values(climate)) REQUIRE(std::isfinite(value));
                for (auto value : {climate.moisture, climate.humidity, climate.rainfall, climate.ocean}) {
                    REQUIRE(value >= 0.0);
                    REQUIRE(value <= 1.0 + 1e-12);
                }
                REQUIRE(std::abs(glm::dot(dir, climate.wind)) < 1e-10);
                REQUIRE(glm::length(climate.wind) < 15.0);
            }
        }
    }
    for (const auto dir : {glm::dvec3(-1, 0.3, 0), glm::dvec3(0, 1, 0), glm::dvec3(0, -1, 0),
             point(30, 24, fits::kClimateWidth, fits::kClimateHeight)}) {
        const auto a = values(fits::sampleClimateField(glm::normalize(dir + glm::dvec3(1e-8, 0, 1e-8)), 500, planet));
        const auto b = values(fits::sampleClimateField(glm::normalize(dir - glm::dvec3(1e-8, 0, 1e-8)), 500, planet));
        for (std::size_t i = 0; i < a.size(); ++i) REQUIRE(std::abs(a[i] - b[i]) < 1e-4);
    }
}

TEST_CASE("Climate atlas caches preserve seed radius and worker determinism") {
    const fits::PlanetConfig planet;
    const auto dir = glm::normalize(glm::dvec3(0.3, 0.1, -1));
    const auto first = values(fits::sampleClimateField(dir, 700, planet));
    auto other = planet;
    ++other.seed;
    REQUIRE(values(fits::sampleClimateField(dir, 700, other)) != first);
    other = planet;
    other.radius *= 0.5;
    REQUIRE(values(fits::sampleClimateField(dir, 700, other)) != first);
    REQUIRE(values(fits::sampleClimateField(dir, 700, planet)) == first);
    auto worker = std::async(std::launch::async, [&] { return values(fits::sampleClimateField(dir, 700, planet)); });
    REQUIRE(worker.get() == first);
}

TEST_CASE("Biomes foliage and different chunk LODs consume the same climate field") {
    const fits::PlanetConfig planet;
    const auto region = fits::generationRegion(planet);
    const auto tile = fits::tileAtDirection(region.direction({0, 0}, planet), 12);
    const auto coarse = fits::buildTerrainChunk(planet, {tile, 0, false, 8});
    const auto fine = fits::buildTerrainChunk(planet, {tile, 0, false, 16});
    for (int y = 0; y <= 8; ++y) {
        for (int x = 0; x <= 8; ++x) {
            const auto dir = fits::tileDirection(tile, x / 8.0, y / 8.0);
            const auto generated = fits::sampleGeneratedTerrain(dir, planet);
            const auto field = fits::sampleClimateField(dir, generated.elevation, planet);
            const auto biome = fits::sampleBiomeDrivers(dir, generated.elevation, planet);
            REQUIRE(biome.temperature == float(field.temperature));
            REQUIRE(biome.moisture == float(field.moisture));
            const auto climate = fits::sampleClimate(dir, generated.elevation, 0, planet);
            REQUIRE(climate.temperature == Approx(field.temperature).margin(1e-12));
            REQUIRE(climate.moisture + 1e-12 >= field.moisture);
            const auto& a = coarse.vertices[std::size_t(y * 9 + x)];
            const auto& b = fine.vertices[std::size_t(y * 2 * 17 + x * 2)];
            REQUIRE(a.climate == b.climate);
            REQUIRE(a.climate.x - float(std::max(0.0, generated.elevation - 400.0) / 4200.0) == Approx(field.temperature).margin(1e-6));
            REQUIRE(a.climate.y == float(field.moisture));
            REQUIRE(a.climate.z == float(field.rainfall));
            REQUIRE(a.climate.w == float(generated.wetness));
        }
    }
}

TEST_CASE("Climate atlases reject invalid surveys") {
    const fits::PlanetConfig planet;
    std::vector<double> bed(32 * 17, 100.0);
    REQUIRE_THROWS(fits::ClimateAtlas(1, 17, bed, planet));
    REQUIRE_THROWS(fits::ClimateAtlas(32, 1, bed, planet));
    REQUIRE_THROWS(fits::ClimateAtlas(32, 16, bed, planet));
    auto invalid = planet;
    invalid.radius = 0;
    REQUIRE_THROWS(fits::ClimateAtlas(32, 17, bed, invalid));
    bed[12] = std::numeric_limits<double>::quiet_NaN();
    REQUIRE_THROWS(fits::ClimateAtlas(32, 17, bed, planet));
}
