#include "world/Camera.h"
#include "world/TerrainDensity.h"
#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

TEST_CASE("Camera presets and movement remain outside the planet") {
    const fits::PlanetConfig planet;
    fits::Camera camera(planet);
    REQUIRE(camera.altitude(planet) > planet.radius);
    camera.reset(planet, true);
    REQUIRE(glm::length(camera.position) - glm::length(fits::surfacePosition(camera.position, planet)) == Catch::Approx(300.0));
    REQUIRE(fits::terrainElevation(camera.position, planet) > 0.0);
    for (int i = 0; i < 2000; ++i) camera.move({0, 0, 1}, 0.05, true, planet);
    REQUIRE(glm::length(camera.position) >= glm::length(fits::surfacePosition(camera.position, planet)) + 49.9);
}

TEST_CASE("Camera rotation stays normalized and speed is time-based") {
    const fits::PlanetConfig planet;
    fits::Camera camera(planet);
    for (int i = 0; i < 1000; ++i) camera.look(0.01, -0.002);
    REQUIRE(glm::length(camera.orientation) == Catch::Approx(1.0));
    const auto before = camera.position;
    camera.move({1, 0, 0}, 0, false, planet);
    REQUIRE(glm::length(camera.position - before) < 1e-6);
    camera.move({1, 0, 0}, 0.01, false, planet);
    REQUIRE(glm::length(camera.position - before) > 0);
}

TEST_CASE("Camera projection maps visible geometry into reversed depth range") {
    const fits::PlanetConfig planet;
    fits::Camera camera(planet);
    const auto forward = camera.orientation * glm::dvec3(0, 0, -1);
    const auto vp = camera.viewProjection(16.0f / 9.0f, planet);
    const auto nearPoint = vp * glm::vec4(glm::vec3(forward * 2'000.0), 1.0f);
    const auto farPoint = vp * glm::vec4(glm::vec3(forward * 2'000'000.0), 1.0f);
    REQUIRE(nearPoint.z / nearPoint.w > farPoint.z / farPoint.w);
    REQUIRE(nearPoint.z / nearPoint.w < 1.0f);
    REQUIRE(farPoint.z / farPoint.w > 0.0f);
}

TEST_CASE("Cave inspection starts in air and moves underground without surface snapping") {
    const fits::PlanetConfig planet;
    const fits::TerrainDensity field(planet);
    fits::Camera camera(planet);
    camera.resetCave(planet);
    REQUIRE(camera.inspection);
    REQUIRE(field.sample(camera.position) < 0);
    camera.resetCave(planet, true);
    REQUIRE(field.sample(camera.position) < 0);
    const auto before = camera.position;
    camera.move({0, 0, 1}, 0.01, false, planet);
    REQUIRE(glm::length(camera.position - before) == Catch::Approx(0.06).margin(1e-6));
    REQUIRE(field.sample(camera.position) < 0);
    REQUIRE(glm::length(camera.position) < glm::length(fits::surfacePosition(camera.position, planet)));
    const auto forward = camera.orientation * glm::dvec3(0, 0, -1);
    const auto clip = camera.viewProjection(1.5f, planet) * glm::vec4(glm::vec3(forward), 1.0f);
    REQUIRE(clip.z / clip.w > 0.0f);
    REQUIRE(clip.z / clip.w < 1.0f);
    camera.reset(planet);
    REQUIRE_FALSE(camera.inspection);
}

TEST_CASE("Camera focal length and angular diameter obey full-frame optics") {
    const fits::PlanetConfig planet;
    fits::Camera camera(planet);
    camera.setFocalLength(24.0);
    const double fov24 = camera.verticalFovDegrees();
    camera.setFocalLength(200.0);
    const double fov200 = camera.verticalFovDegrees();
    REQUIRE(fov24 > 50.0);
    REQUIRE(fov200 < 10.0);
    REQUIRE(fov200 > 6.0);
    const double earthFromMoon = glm::degrees(fits::Camera::angularDiameterRadians(6371.0, 384400.0));
    REQUIRE(earthFromMoon == Catch::Approx(1.90).margin(0.05));
}
