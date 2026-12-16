#include "world/TerrainDensity.h"
#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include <algorithm>
#include <cmath>
#include <map>
#include <limits>

TEST_CASE("Microterrain is seeded bounded geometry rather than a color-only effect") {
    fits::PlanetConfig config;
    const auto site = fits::makeCaveSite(config);
    const auto direction = site.up;
    const double detail = fits::microElevation(direction, config);
    REQUIRE(std::abs(detail) > 0.001);
    REQUIRE(std::abs(detail) <= 16.0);
    REQUIRE(fits::terrainElevation(direction, config) != fits::macroElevation(direction, config));
    REQUIRE(fits::microElevation(direction, config) == detail);
    config.seed += 1;
    REQUIRE(fits::microElevation(direction, config) != detail);
}

TEST_CASE("Density contains connected air passage under solid terrain with an open entrance") {
    const fits::PlanetConfig config;
    const fits::TerrainDensity field(config);
    const auto& path = field.passage();
    REQUIRE(field.sample(path.front()) < 0);
    for (std::size_t segment = 1; segment < path.size(); ++segment) {
        for (int i = 0; i <= 20; ++i) REQUIRE(field.sample(glm::mix(path[segment - 1], path[segment], i / 20.0)) < 0);
    }
    const auto chamber = path.back();
    REQUIRE(glm::length(chamber) < glm::length(fits::surfacePosition(chamber, config)));
    REQUIRE(field.sample(chamber) < 0);
    REQUIRE(field.sample(chamber - field.site().up * 22.0) > 0);
    const auto ground = field.site().surfacePoint({70, 0, 50}, config);
    REQUIRE(field.sample(ground + field.site().up * 8.0) < 0);
    REQUIRE(field.sample(ground - field.site().up * 8.0) > 0);
}

TEST_CASE("Caves do not modify the tile boundary and density normals point into air") {
    const fits::PlanetConfig config;
    const fits::TerrainDensity field(config);
    const auto tile = field.site().tile;
    for (int edge = 0; edge < 4; ++edge) {
        for (int i = 0; i <= 16; ++i) {
            const double t = i / 16.0;
            const auto dir = fits::tileDirection(tile, edge == 0 ? 0 : edge == 1 ? 1 : t, edge == 2 ? 0 : edge == 3 ? 1 : t);
            const auto ground = fits::surfacePosition(dir, config);
            for (double offset : {-50.0, -10.0, 10.0}) REQUIRE(field.sample(ground + dir * offset) == Catch::Approx(-offset).margin(1e-6));
        }
    }
    const auto point = field.site().surfacePoint({70, 0, 50}, config);
    const auto normal = field.normal(point);
    REQUIRE(glm::length(normal) == Catch::Approx(1.0));
    REQUIRE(field.sample(point + normal) < field.sample(point - normal));
}

TEST_CASE("Volume mesh stays oriented and closed inside all sixteen boundary stitch masks") {
    const fits::PlanetConfig config;
    const fits::TerrainDensity field(config);
    const auto tile = field.site().tile;
    for (std::uint8_t mask = 0; mask < 16; ++mask) {
        INFO("stitch mask: " << int(mask));
        const auto chunk = fits::buildVolumeChunk(config, {tile, mask, true}, 16, mask == 0 ? 64 : 32);
        REQUIRE_FALSE(chunk.indices.empty());
        REQUIRE(chunk.vertices.size() < 150000);
        std::map<std::pair<std::uint32_t, std::uint32_t>, std::pair<int, int>> edges;
        std::size_t ceilingVertices = 0;
        for (const auto& vertex : chunk.vertices) {
            REQUIRE(std::isfinite(glm::length(vertex.position)));
            REQUIRE(glm::length(vertex.normal) == Catch::Approx(1.0).margin(1e-5));
            if (vertex.cavity > 0.8f && glm::dot(glm::dvec3(vertex.normal), field.site().up) < -0.4) ++ceilingVertices;
        }
        for (std::size_t i = 0; i < chunk.indices.size(); i += 3) {
            for (int edge = 0; edge < 3; ++edge) {
                const auto a = chunk.indices[i + edge], b = chunk.indices[i + (edge + 1) % 3];
                REQUIRE(a < chunk.vertices.size());
                REQUIRE(b < chunk.vertices.size());
                auto& counts = edges[std::minmax(a, b)];
                ++counts.first;
                counts.second += a < b ? 1 : -1;
            }
        }
        std::vector<std::pair<glm::dvec3, glm::dvec3>> perimeter;
        for (int side = 0; side < 4; ++side) {
            const int divisions = (mask & (1u << side)) ? 8 : 16;
            const auto pointAt = [&](int i) {
                const double t = double(i) / divisions;
                return fits::surfacePosition(fits::tileDirection(tile, side == 0 ? 0 : side == 1 ? 1 : t,
                    side == 2 ? 0 : side == 3 ? 1 : t), config);
            };
            for (int i = 0; i < divisions; ++i) perimeter.emplace_back(pointAt(i), pointAt(i + 1));
        }
        std::size_t boundaryEdges = 0;
        for (const auto& [edge, counts] : edges) {
            const auto [uses, orientation] = counts;
            REQUIRE(uses <= 2);
            if (uses == 2) { REQUIRE(orientation == 0); continue; }
            ++boundaryEdges;
            for (const auto vertex : {edge.first, edge.second}) {
                const auto world = chunk.origin + glm::dvec3(chunk.vertices[vertex].position);
                double distance = std::numeric_limits<double>::max();
                for (const auto& [a, b] : perimeter) {
                    const auto ab = b - a;
                    const double t = std::clamp(glm::dot(world - a, ab) / glm::dot(ab, ab), 0.0, 1.0);
                    distance = std::min(distance, glm::length(world - a - ab * t));
                }
                REQUIRE(distance < 0.001);
            }
        }
        REQUIRE(ceilingVertices > 20);
        REQUIRE(boundaryEdges > 0);
    }
}

TEST_CASE("The extracted cave mesh does not block the connected passage centerline") {
    const fits::PlanetConfig config;
    const fits::TerrainDensity field(config);
    const auto chunk = fits::buildVolumeChunk(config, {field.site().tile, 0, true});
    for (std::size_t segment = 1; segment < field.passage().size(); ++segment) {
        const auto start = field.passage()[segment - 1] - chunk.origin;
        const auto direction = field.passage()[segment] - field.passage()[segment - 1];
        for (std::size_t i = 0; i < chunk.indices.size(); i += 3) {
            const auto a = glm::dvec3(chunk.vertices[chunk.indices[i]].position);
            const auto ab = glm::dvec3(chunk.vertices[chunk.indices[i + 1]].position) - a;
            const auto ac = glm::dvec3(chunk.vertices[chunk.indices[i + 2]].position) - a;
            const auto p = glm::cross(direction, ac);
            const double determinant = glm::dot(ab, p);
            if (std::abs(determinant) < 1e-10) continue;
            const auto offset = start - a;
            const double u = glm::dot(offset, p) / determinant;
            if (u < 0 || u > 1) continue;
            const auto q = glm::cross(offset, ab);
            const double v = glm::dot(direction, q) / determinant;
            if (v < 0 || u + v > 1) continue;
            const double t = glm::dot(ac, q) / determinant;
            REQUIRE_FALSE((t > 1e-5 && t < 1.0 - 1e-5));
        }
    }
}

TEST_CASE("LOD preserves exactly one whole volume tile near the cave") {
    const fits::PlanetConfig config;
    const fits::TerrainDensity field(config);
    const auto selected = fits::selectTerrain(config, field.passage()[2]);
    REQUIRE(std::count_if(selected.begin(), selected.end(), [](const auto& key) { return key.volume; }) == 1);
    REQUIRE(std::any_of(selected.begin(), selected.end(), [&](const auto& key) { return key.volume && key.tile == field.site().tile; }));
    REQUIRE(selected.size() <= fits::LodSettings{}.maxChunks);
}
