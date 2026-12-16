#include "world/WaterSurface.h"
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/geometric.hpp>

TEST_CASE("Water reflection mirrors distant mountains and clips submerged geometry with reversed depth") {
    auto projection = glm::perspectiveRH_ZO(glm::radians(65.0f), 1.6f, 60000000.0f, 0.1f);
    projection[1][1] *= -1.0f;
    const glm::dvec3 camera(0.0, 3.0, 0.0);
    const auto reflection = fits::makeWaterReflectionView(projection, camera, glm::dvec3(0.0), glm::dvec3(0.0, 1.0, 0.0));
    REQUIRE(reflection.has_value());
    for (const double distance : {10.0, 4000.0, 12000.0}) {
        const glm::vec4 mountain(0.0f, float(distance * 0.15 - camera.y), -float(distance), 1.0f);
        const glm::vec4 mirrored(mountain.x, -mountain.y - 6.0f, mountain.z, 1.0f);
        const auto clip = reflection->viewProjection * mountain;
        const auto expected = projection * mirrored;
        REQUIRE(clip.x / clip.w == Catch::Approx(expected.x / expected.w).margin(1e-5));
        REQUIRE(clip.y / clip.w == Catch::Approx(expected.y / expected.w).margin(1e-5));
        REQUIRE(clip.z >= 0.0f);
        REQUIRE(clip.z <= clip.w);
    }
    const auto submerged = reflection->viewProjection * glm::vec4(0.0f, -4.0f, -20.0f, 1.0f);
    REQUIRE(submerged.z > submerged.w);
    const auto surface = reflection->viewProjection * glm::vec4(0.0f, -3.0f, -20.0f, 1.0f);
    REQUIRE(surface.z / surface.w == Catch::Approx(1.0f).margin(1e-5));
}

TEST_CASE("Water reflection keeps camera-relative precision and rejects underwater cameras") {
    auto projection = glm::perspectiveRH_ZO(glm::radians(65.0f), 1.6f, 60000000.0f, 0.1f);
    const glm::dvec3 offset(149597870700.0, 640000.0, -149597870700.0);
    const auto local = fits::makeWaterReflectionView(projection, {0.0, 3.0, 0.0}, {0.0, 0.0, 0.0}, {0.0, 1.0, 0.0});
    const auto distant = fits::makeWaterReflectionView(projection, offset + glm::dvec3(0.0, 3.0, 0.0), offset, {0.0, 1.0, 0.0});
    REQUIRE(local.has_value());
    REQUIRE(distant.has_value());
    for (int column = 0; column < 4; ++column)
        for (int row = 0; row < 4; ++row)
            REQUIRE(local->viewProjection[column][row] == Catch::Approx(distant->viewProjection[column][row]).margin(1e-6));
    REQUIRE_FALSE(fits::makeWaterReflectionView(projection, {0.0, -0.5, 0.0}, {0.0, 0.0, 0.0}, {0.0, 1.0, 0.0}));
}

TEST_CASE("Water shoreline ends at its intersection with sloping ground") {
    const std::array<fits::WaterSurfaceVertex, 3> triangle{{
        {{0.0, 0.0, 0.0}, 2.0}, {{4.0, 0.0, 0.0}, -2.0}, {{0.0, 0.0, 4.0}, 2.0}
    }};
    const auto clipped = fits::clipWaterSurface(triangle);
    REQUIRE(clipped.count == 4);
    int shoreVertices = 0;
    for (std::size_t i = 0; i < clipped.count; ++i) {
        const auto& vertex = clipped.vertices[i];
        REQUIRE(vertex.position.x <= 2.0);
        REQUIRE(vertex.depth >= 0.0);
        REQUIRE(vertex.position.y == 0.0);
        if (vertex.depth == 0.0) {
            ++shoreVertices;
            REQUIRE(vertex.position.x == Catch::Approx(2.0));
        }
    }
    REQUIRE(shoreVertices == 2);
}

TEST_CASE("Dry and submerged water triangles preserve their coverage") {
    std::array<fits::WaterSurfaceVertex, 3> triangle{{
        {{0.0, 0.0, 0.0}, -1.0}, {{1.0, 0.0, 0.0}, -1.0}, {{0.0, 0.0, 1.0}, 0.0}
    }};
    REQUIRE(fits::clipWaterSurface(triangle).count == 0);
    for (auto& vertex : triangle) vertex.depth = 2.0;
    const auto wet = fits::clipWaterSurface(triangle);
    REQUIRE(wet.count == 3);
    for (std::size_t i = 0; i < wet.count; ++i) {
        REQUIRE(wet.vertices[i].position == triangle[i].position);
        REQUIRE(wet.vertices[i].depth == 2.0);
    }
    triangle[0].depth = 0.0;
    triangle[1].depth = -1.0;
    const auto wedge = fits::clipWaterSurface(triangle);
    REQUIRE(wedge.count <= 4);
    for (std::size_t i = 0; i < wedge.count; ++i) REQUIRE(wedge.vertices[i].depth >= 0.0);
}

TEST_CASE("Generated water stays below its wet surface heights at a steep dry bank") {
    std::array<fits::WaterSurfaceVertex, 3> triangle{{
        {{0.0, 2.0, 0.0}, 2.0}, {{40.0, 100.0, 0.0}, -0.01}, {{0.0, 2.0, 40.0}, 2.0}
    }};
    auto clipped = fits::clipGeneratedWaterSurface(triangle);
    REQUIRE(clipped.count == 4);
    for (std::size_t i = 0; i < clipped.count; ++i) {
        REQUIRE(clipped.vertices[i].position.y == Catch::Approx(2.0));
        REQUIRE(clipped.vertices[i].position.x <= 0.8 + 1e-8);
        REQUIRE(clipped.vertices[i].depth >= 0.0);
    }
    triangle[2].position.y = 4.0;
    clipped = fits::clipGeneratedWaterSurface(triangle);
    for (std::size_t i = 0; i < clipped.count; ++i) {
        REQUIRE(clipped.vertices[i].position.y >= 2.0);
        REQUIRE(clipped.vertices[i].position.y <= 4.0);
    }
    bool sharedEdge = false;
    for (std::size_t i = 0; i < clipped.count; ++i) {
        if (clipped.vertices[i].position.z != 0.0 || clipped.vertices[i].position.x == 0.0) continue;
        sharedEdge = true;
        REQUIRE(clipped.vertices[i].position.x == Catch::Approx(0.8));
        REQUIRE(clipped.vertices[i].position.y == Catch::Approx(2.0));
    }
    REQUIRE(sharedEdge);
    triangle[2].depth = -1.0;
    clipped = fits::clipGeneratedWaterSurface(triangle);
    sharedEdge = false;
    for (std::size_t i = 0; i < clipped.count; ++i) {
        if (clipped.vertices[i].position.z != 0.0 || clipped.vertices[i].position.x == 0.0) continue;
        sharedEdge = true;
        REQUIRE(clipped.vertices[i].position.x == Catch::Approx(0.8));
        REQUIRE(clipped.vertices[i].position.y == Catch::Approx(2.0));
    }
    REQUIRE(sharedEdge);
    for (auto& vertex : triangle) vertex.depth = -1.0;
    REQUIRE(fits::clipGeneratedWaterSurface(triangle).count == 0);
}

TEST_CASE("Steep stream reaches are not rendered as upright water sheets") {
    std::array<fits::WaterSurfaceVertex, 3> triangle{{
        {{0.0, 0.0, 0.0}, 2.0}, {{40.0, 20.0, 0.0}, 2.0}, {{0.0, 0.0, 40.0}, 2.0}
    }};
    REQUIRE(fits::clipGeneratedWaterSurface(triangle).count == 0);
    triangle[1].position.y = 1.0;
    REQUIRE(fits::clipGeneratedWaterSurface(triangle).count == 3);
}
