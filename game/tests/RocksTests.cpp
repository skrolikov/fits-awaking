#include "world/Rocks.h"
#include "world/GroundSampler.h"
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <array>
#include <cmath>
#include <map>
#include <set>
#include <tuple>

namespace {

using Point = std::tuple<int, int, int>;
Point key(glm::vec3 p) {
    return {int(std::lround(p.x * 1e6f)), int(std::lround(p.y * 1e6f)), int(std::lround(p.z * 1e6f))};
}

std::vector<std::shared_ptr<const fits::TerrainChunk>> ground(const fits::PlanetConfig& planet, fits::TileId tile, int segments) {
    std::set<fits::TileId> tiles{tile};
    for (int edge = 0; edge < 4; ++edge) tiles.insert(fits::adjacentTile(tile, fits::TileEdge(edge)));
    std::vector<std::shared_ptr<const fits::TerrainChunk>> result;
    for (const auto& cell : tiles) result.push_back(std::make_shared<const fits::TerrainChunk>(fits::buildTerrainChunk(planet, {cell, 0, false, segments})));
    return result;
}

}

TEST_CASE("Fractured rock shapes are closed outward convex solids with unit face normals") {
    for (int type = 0; type < 4; ++type) {
        for (std::uint32_t seed : {0u, 4550u, ~0u}) {
            const auto mesh = fits::buildRockShape(seed, type);
            REQUIRE(mesh.vertices.size() >= 16);
            REQUIRE(mesh.indices.size() >= 36);
            std::map<std::pair<Point, Point>, int> edges;
            for (std::size_t i = 0; i < mesh.indices.size(); i += 3) {
                const auto& a = mesh.vertices.at(mesh.indices[i]);
                const auto& b = mesh.vertices.at(mesh.indices[i + 1]);
                const auto& c = mesh.vertices.at(mesh.indices[i + 2]);
                const auto cross = glm::cross(b.position - a.position, c.position - a.position);
                REQUIRE(glm::length(cross) > 1e-7f);
                REQUIRE(glm::dot(cross, a.normal) > 0);
                REQUIRE(glm::dot(a.position, a.normal) > 0);
                for (const auto& vertex : {a, b, c}) REQUIRE(glm::length(vertex.normal) == Catch::Approx(1).margin(1e-6));
                const std::array points{key(a.position), key(b.position), key(c.position)};
                for (int edge = 0; edge < 3; ++edge) {
                    auto first = points[std::size_t(edge)], second = points[std::size_t((edge + 1) % 3)];
                    if (second < first) std::swap(first, second);
                    ++edges[{first, second}];
                }
            }
            for (const auto& [edge, count] : edges) REQUIRE(count == 2);
        }
    }
}

TEST_CASE("Rock shape variants are seeded and materially different") {
    const auto first = fits::buildRockShape(4550, 0);
    const auto again = fits::buildRockShape(4550, 0);
    const auto other = fits::buildRockShape(4551, 0);
    REQUIRE(first.indices == again.indices);
    REQUIRE(first.vertices.size() == again.vertices.size());
    for (std::size_t i = 0; i < first.vertices.size(); ++i) REQUIRE(first.vertices[i].position == again.vertices[i].position);
    REQUIRE(glm::length(first.vertices.front().position - other.vertices.front().position) > 0.001f);
}

TEST_CASE("Rock placement keeps stable identities across terrain resolutions and embeds bounded geometry") {
    const fits::PlanetConfig planet;
    const auto direction = glm::normalize(glm::dvec3(0.78247564, -0.33819668, 0.52283351));
    const auto tile = fits::tileAtDirection(direction, 13);
    const auto camera = fits::surfacePosition(direction, planet) + direction * 3.0;
    const auto coarse = ground(planet, tile, 8);
    const auto fine = ground(planet, tile, 16);
    const auto a = fits::buildRockField(planet, camera, coarse);
    const auto b = fits::buildRockField(planet, camera, fine);
    REQUIRE(a);
    REQUIRE(b);
    REQUIRE_FALSE(a->placements.empty());
    REQUIRE(a->placements.size() == b->placements.size());
    REQUIRE(a->mesh.vertices.size() * sizeof(fits::RockVertex) + a->mesh.indices.size() * sizeof(std::uint32_t) <= 2 * 1024 * 1024);
    fits::GroundSampler sampler(fine, planet);
    std::set<std::uint64_t> ids;
    for (std::size_t i = 0; i < b->placements.size(); ++i) {
        const auto& rock = b->placements[i];
        REQUIRE(a->placements[i].id == rock.id);
        REQUIRE(ids.insert(rock.id).second);
        REQUIRE(glm::dot(rock.ground - rock.center, glm::normalize(rock.ground)) > rock.size * 0.05);
        const auto point = sampler.sample(glm::normalize(rock.ground));
        REQUIRE(point);
        REQUIRE(glm::length(point->position - rock.ground) < 0.05);
        REQUIRE(glm::length(glm::normalize(rock.ground) - fits::terrainReferenceDirection(planet)) * planet.radius >= 100.0);
    }
    for (const auto& vertex : b->mesh.vertices) {
        REQUIRE(std::isfinite(glm::length(vertex.position)));
        REQUIRE(glm::length(vertex.normal) == Catch::Approx(1).margin(1e-5));
        REQUIRE(vertex.bedrock.x + vertex.bedrock.y + vertex.bedrock.z + vertex.bedrock.w == Catch::Approx(1).margin(1e-5));
    }
}

TEST_CASE("Decorative rock fields stop in orbit underground and cancelled requests") {
    const fits::PlanetConfig planet;
    const auto direction = glm::normalize(glm::dvec3(-0.5, 0.3, -1));
    const auto chunks = ground(planet, fits::tileAtDirection(direction, 13), 4);
    REQUIRE(fits::buildRockField(planet, direction * planet.radius * 2.0, chunks)->placements.empty());
    REQUIRE(fits::buildRockField(planet, fits::surfacePosition(direction, planet) - direction * 10.0, chunks)->placements.empty());
    std::stop_source stop;
    stop.request_stop();
    REQUIRE_FALSE(fits::buildRockField(planet, fits::surfacePosition(direction, planet), chunks, stop.get_token()));
}
