#include "world/SurfaceMorphology.h"
#include "world/TerrainMaterial.h"
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <algorithm>
#include <cmath>
#include <future>

namespace {

template<class Height>
fits::SurfaceNeighborhood neighborhood(Height height) {
    fits::SurfaceNeighborhood result;
    result.center = height(0, 0);
    for (int i = 0; i < 8; ++i) {
        const double angle = i * 0.7853981633974483;
        result.nearHeights[std::size_t(i)] = height(std::cos(angle) * result.nearMeters, std::sin(angle) * result.nearMeters);
        result.farHeights[std::size_t(i)] = height(std::cos(angle) * result.farMeters, std::sin(angle) * result.farMeters);
    }
    return result;
}

void bounded(const fits::SurfaceMorphology& shape) {
    REQUIRE(std::isfinite(shape.concavity));
    REQUIRE(shape.concavity >= -1);
    REQUIRE(shape.concavity <= 1);
    for (float value : {shape.talus, shape.roughness, shape.slope}) {
        REQUIRE(std::isfinite(value));
        REQUIRE(value >= 0);
        REQUIRE(value <= 1);
    }
}

}

TEST_CASE("Surface morphology separates planar slopes hollows and exposed crests") {
    const auto plane = fits::analyzeSurfaceNeighborhood(neighborhood([](double x, double y) { return 150.0 + x * 0.4 - y * 0.7; }));
    REQUIRE(plane.concavity == Catch::Approx(0).margin(1e-6));
    REQUIRE(plane.roughness == Catch::Approx(0).margin(1e-6));
    REQUIRE(plane.talus == 0);
    REQUIRE(plane.slope == Catch::Approx(1.0 - 1.0 / std::sqrt(1.65)).margin(1e-6));
    const auto hollow = fits::analyzeSurfaceNeighborhood(neighborhood([](double x, double y) { return (x * x + y * y) / 2048.0; }));
    const auto crest = fits::analyzeSurfaceNeighborhood(neighborhood([](double x, double y) { return 1200.0 - (x * x + y * y) / 2048.0; }));
    REQUIRE(hollow.concavity > 0.2f);
    REQUIRE(crest.concavity < -0.2f);
    REQUIRE(hollow.concavity == Catch::Approx(-crest.concavity));
    REQUIRE(hollow.talus == 0);
    bounded(plane); bounded(hollow); bounded(crest);
}

TEST_CASE("Talus potential requires an uphill cliff above gentler receiving ground") {
    const auto foot = fits::analyzeSurfaceNeighborhood(neighborhood([](double x, double) { return std::max(0.0, x - 70.0) * 1.8; }));
    const auto rim = fits::analyzeSurfaceNeighborhood(neighborhood([](double x, double) { return -std::max(0.0, -x - 70.0) * 1.8; }));
    const auto plane = fits::analyzeSurfaceNeighborhood(neighborhood([](double x, double) { return x * 1.8; }));
    REQUIRE(foot.talus > 0.9f);
    REQUIRE(rim.talus == 0);
    REQUIRE(plane.talus == 0);
    bounded(foot); bounded(rim); bounded(plane);
}

TEST_CASE("Morphology changes loose cover locally without stripping ordinary fertile ground") {
    const float plain = fits::surfaceRegolithDepth(0.2f, 0.02f, 0, 0);
    REQUIRE(plain == Catch::Approx(0.2f));
    REQUIRE(fits::surfaceRegolithDepth(0.2f, 0.02f, 0.7f, 0) > plain);
    REQUIRE(fits::surfaceRegolithDepth(0.2f, 0.02f, -0.7f, 0) < plain);
    REQUIRE(fits::surfaceRegolithDepth(0.2f, 0.02f, 0, 1) > plain);
    REQUIRE(fits::surfaceRegolithDepth(0, 0.7f, 0.7f, 1) == 0);
    fits::SurfaceCoverInput input{};
    input.soilDepth = 0.4f; input.rockHeight = input.groundHeight = 0.5f;
    input.rockRelief = 0.35f; input.groundRelief = 0.04f;
    input.moisture = 0.6f; input.temperature = 0.6f; input.vegetation = 0.8f;
    const auto plainCover = fits::evaluateSurfaceCover(input);
    input.talus = 1;
    const auto debris = fits::evaluateSurfaceCover(input);
    REQUIRE(debris.gravel > plainCover.gravel + 0.4f);
    REQUIRE(debris.grass < plainCover.grass);
    REQUIRE(debris.grass + debris.moss + debris.soil + debris.gravel + debris.rock + debris.snow == Catch::Approx(1).margin(1e-6));
    input.cavity = 1;
    REQUIRE(fits::evaluateSurfaceCover(input).rock == 1);
}

TEST_CASE("Planet morphology is deterministic across threads seed changes and radius changes") {
    fits::PlanetConfig planet;
    const auto direction = glm::normalize(glm::dvec3(-0.5, 0.3, -1));
    const auto first = fits::terrainMorphology(direction, planet);
    auto worker = std::async(std::launch::async, [=] { return fits::terrainMorphology(direction, planet); });
    REQUIRE(first == worker.get());
    planet.seed += 97;
    const auto other = fits::terrainMorphology(direction, planet);
    REQUIRE(glm::length(first - other) > 1e-5f);
    planet.seed -= 97;
    REQUIRE(first == fits::terrainMorphology(direction, planet));
    planet.radius *= 0.8;
    const auto smaller = fits::terrainMorphology(direction, planet);
    planet.radius /= 0.8;
    REQUIRE(first == fits::terrainMorphology(direction, planet));
    REQUIRE(glm::length(first - smaller) > 1e-5f);
}

TEST_CASE("Morphology interpolation stays continuous at lattice cube seams and poles") {
    const fits::PlanetConfig planet;
    const std::array directions{glm::dvec3(0.25, 0.3, std::sqrt(1.0 - 0.25 * 0.25 - 0.3 * 0.3)),
        glm::normalize(glm::dvec3(1, 0.4, 1)), glm::dvec3(0, 1, 0), glm::dvec3(0, -1, 0)};
    for (const auto& direction : directions) {
        const auto first = fits::terrainMorphology(glm::normalize(direction + glm::dvec3(1e-8, 0, 0)), planet);
        const auto second = fits::terrainMorphology(glm::normalize(direction - glm::dvec3(1e-8, 0, 0)), planet);
        REQUIRE(glm::length(first - second) < 0.001f);
        bounded(fits::sampleSurfaceMorphology(direction, planet));
    }
}
