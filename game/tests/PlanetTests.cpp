#include "world/Planet.h"
#include "world/GroundSampler.h"
#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include <cmath>
#include <algorithm>
#include <array>
#include <set>
#include <map>

using Catch::Approx;

TEST_CASE("Cube-sphere faces have unit directions and matching edges") {
    for (int face = 0; face < 6; ++face) {
        REQUIRE(glm::length(fits::cubeDirection(face, 0.25, -0.5)) == Approx(1.0));
    }
    for (int i = 0; i <= 16; ++i) {
        const double t = -1.0 + i / 8.0;
        REQUIRE(glm::length(fits::cubeDirection(0, -1.0, t) - fits::cubeDirection(4, 1.0, t)) < 1e-12);
        REQUIRE(glm::length(fits::cubeDirection(0, t, 1.0) - fits::cubeDirection(2, 1.0, t)) < 1e-12);
    }
    REQUIRE_THROWS(fits::cubeDirection(6, 0, 0));
}

TEST_CASE("Camera-relative subtraction preserves local detail at astronomical distances") {
    const glm::dvec3 camera(149'600'000'000.0, -400'000'000.0, 12345.0);
    const auto result = fits::cameraRelative(camera + glm::dvec3(0.125, 0.25, -0.5), camera);
    REQUIRE(result.x == Approx(0.125f));
    REQUIRE(result.y == Approx(0.25f));
    REQUIRE(result.z == Approx(-0.5f));
}

TEST_CASE("Gravity points toward the center and follows inverse square falloff") {
    const fits::PlanetConfig planet;
    auto g = fits::gravityAt({planet.radius, 0, 0}, planet);
    REQUIRE(g.x == Approx(-planet.surfaceGravity));
    REQUIRE(g.y == Approx(0));
    g = fits::gravityAt({0, planet.radius * 2.0, 0}, planet);
    REQUIRE(g.y == Approx(-planet.surfaceGravity / 4.0));
    REQUIRE(glm::length(fits::gravityAt({0, 0, 0}, planet)) == 0.0);
}

TEST_CASE("Seeded terrain is repeatable and water stays at the reference radius") {
    fits::PlanetConfig planet;
    const auto direction = glm::normalize(glm::dvec3(1, 2, 3));
    const double height = fits::terrainElevation(direction, planet);
    REQUIRE(fits::terrainElevation(direction, planet) == height);
    REQUIRE(glm::length(fits::surfacePosition(direction, planet)) >= planet.radius - 42.0 - 1e-3);
    planet.seed += 1;
    REQUIRE(fits::terrainElevation(direction, planet) != height);
}

TEST_CASE("Planet patches have valid outward triangles and bounded local coordinates") {
    const fits::PlanetConfig planet;
    const auto mesh = fits::buildPlanetMesh(planet, 2, 8);
    REQUIRE(mesh.patches.size() == 24);
    REQUIRE(mesh.vertices.size() == 24 * 81);
    REQUIRE(mesh.indices.size() == 24 * 64 * 6);
    for (const auto& patch : mesh.patches) {
        for (std::uint32_t i = patch.firstIndex; i < patch.firstIndex + patch.indexCount; i += 3) {
            const auto ia = mesh.indices[i];
            const auto ib = mesh.indices[i + 1];
            const auto ic = mesh.indices[i + 2];
            REQUIRE(ia < mesh.vertices.size());
            REQUIRE(ib < mesh.vertices.size());
            REQUIRE(ic < mesh.vertices.size());
            const auto a = glm::dvec3(mesh.vertices[ia].position);
            const auto b = glm::dvec3(mesh.vertices[ib].position);
            const auto c = glm::dvec3(mesh.vertices[ic].position);
            REQUIRE(glm::dot(glm::cross(b - a, c - a), a + patch.origin) > 0);
            REQUIRE(glm::length(mesh.vertices[ia].normal) == Approx(1.0f).margin(1e-5f));
        }
    }
    REQUIRE_THROWS(fits::buildPlanetMesh(planet, 0, 8));
}

TEST_CASE("Quadtree tile lookup and neighbors agree across every cube edge") {
    for (int level = 0; level <= 4; ++level) {
        const auto count = 1u << level;
        for (int face = 0; face < 6; ++face) {
            for (std::uint32_t y = 0; y < count; ++y) {
                for (std::uint32_t x = 0; x < count; ++x) {
                    const fits::TileId tile{face, level, x, y};
                    REQUIRE(fits::tileAtDirection(fits::tileDirection(tile), level) == tile);
                    for (int edge = 0; edge < 4; ++edge) {
                        const auto neighbor = fits::adjacentTile(tile, fits::TileEdge(edge));
                        REQUIRE(neighbor != tile);
                        bool reciprocal = false;
                        for (int otherEdge = 0; otherEdge < 4; ++otherEdge)
                            reciprocal |= fits::adjacentTile(neighbor, fits::TileEdge(otherEdge)) == tile;
                        REQUIRE(reciprocal);
                    }
                }
            }
        }
    }
    REQUIRE_THROWS(fits::tileAtDirection({0, 0, 0}, 2));
    REQUIRE_THROWS(fits::tileDirection({0, -1, 0, 0}));
}

TEST_CASE("LOD refines near the surface while respecting its chunk budget") {
    const fits::PlanetConfig planet;
    const fits::LodSettings settings;
    const auto direction = glm::normalize(glm::dvec3(0.4, 0.35, 1.0));
    const auto far = fits::selectTerrain(planet, direction * planet.radius * 5.0, settings);
    const auto near = fits::selectTerrain(planet, fits::surfacePosition(direction, planet) + direction * 300.0, settings);
    const auto deepest = [](const auto& chunks) {
        int level = 0;
        for (const auto& chunk : chunks) level = std::max(level, chunk.tile.level);
        return level;
    };
    REQUIRE(deepest(near) > deepest(far));
    REQUIRE(deepest(near) >= 8);
    REQUIRE(near.size() <= settings.maxChunks);
    REQUIRE(far.size() <= settings.maxChunks);
    REQUIRE(near == fits::selectTerrain(planet, fits::surfacePosition(direction, planet) + direction * 300.0, settings));
    auto invalid = settings;
    invalid.maxChunks = 5;
    REQUIRE_THROWS(fits::selectTerrain(planet, direction * planet.radius, invalid));
}

TEST_CASE("Terrain resolution changes invalidate GPU cache keys without changing tile coverage") {
    const fits::PlanetConfig planet;
    fits::LodSettings settings;
    const auto direction = glm::normalize(glm::dvec3(0.4, 0.35, 1.0));
    const auto camera = fits::surfacePosition(direction, planet) + direction * 300.0;
    settings.segments = 16;
    const auto coarse = fits::selectTerrain(planet, camera, settings);
    settings.segments = 32;
    const auto fine = fits::selectTerrain(planet, camera, settings);
    REQUIRE(coarse.size() == fine.size());
    for (std::size_t i = 0; i < fine.size(); ++i) {
        REQUIRE(coarse[i].tile == fine[i].tile);
        REQUIRE(coarse[i] != fine[i]);
    }
    const auto coarseMesh = fits::buildTerrainChunk(planet, coarse.front());
    const auto fineMesh = fits::buildTerrainChunk(planet, fine.front());
    REQUIRE(fineMesh.vertices.size() > coarseMesh.vertices.size());
    REQUIRE_THROWS(fits::buildTerrainChunk(planet, fine.front(), 16));
}

TEST_CASE("Ground level LOD preserves nearby detail within the default budget") {
    const fits::PlanetConfig planet;
    const fits::LodSettings settings;
    for (const auto direction : {glm::normalize(glm::dvec3(0.4, 0.35, 1.0)),
             glm::normalize(glm::dvec3(1.0, 0.2, 0.3)), glm::normalize(glm::dvec3(-0.3, 0.6, 1.0))}) {
        const auto chunks = fits::selectTerrain(planet, fits::surfacePosition(direction, planet) + direction * 2.0, settings);
        int localLevel = 0;
        for (const auto& chunk : chunks) {
            if (fits::tileAtDirection(direction, chunk.tile.level) == chunk.tile)
                localLevel = chunk.tile.level;
        }
        REQUIRE(localLevel >= settings.maxLevel - 1);
        REQUIRE(chunks.size() <= settings.maxChunks);
    }
}

TEST_CASE("LOD covers all six faces without overlap and keeps neighbors within one level") {
    const fits::PlanetConfig planet;
    const fits::LodSettings settings;
    for (const auto direction : {glm::normalize(glm::dvec3(1, 0, 1)), glm::normalize(glm::dvec3(1, 1, 1)), glm::dvec3(0, -1, 0)}) {
        const auto chunks = fits::selectTerrain(planet, fits::surfacePosition(direction, planet) + direction * 300.0, settings);
        std::set<fits::TileId> leaves;
        std::array<double, 6> area{};
        for (const auto& chunk : chunks) {
            REQUIRE(leaves.insert(chunk.tile).second);
            area[chunk.tile.face] += std::ldexp(1.0, -2 * chunk.tile.level);
        }
        for (const auto value : area) REQUIRE(value == Approx(1.0));
        for (const auto& chunk : chunks) {
            auto parent = chunk.tile;
            while (parent.level > 0) {
                parent = {parent.face, parent.level - 1, parent.x / 2, parent.y / 2};
                REQUIRE_FALSE(leaves.contains(parent));
            }
            for (int edge = 0; edge < 4; ++edge) {
                auto neighbor = fits::adjacentTile(chunk.tile, fits::TileEdge(edge));
                while (!leaves.contains(neighbor) && neighbor.level > 0)
                    neighbor = {neighbor.face, neighbor.level - 1, neighbor.x / 2, neighbor.y / 2};
                if (leaves.contains(neighbor)) {
                    REQUIRE(chunk.tile.level - neighbor.level <= 1);
                    const bool stitched = (chunk.stitchMask & (1u << edge)) != 0;
                    REQUIRE(stitched == (chunk.tile.level > neighbor.level));
                }
            }
        }
    }
}

TEST_CASE("All sixteen LOD stitch patterns retain outward triangles and complete tile coverage") {
    const fits::PlanetConfig planet;
    constexpr int segments = 8;
    for (std::uint8_t mask = 0; mask < 16; ++mask) {
        const auto chunk = fits::buildTerrainChunk(planet, {{4, 3, 3, 4}, mask}, segments);
        double area = 0;
        for (std::size_t i = 0; i < chunk.indices.size(); i += 3) {
            const auto a = chunk.indices[i], b = chunk.indices[i + 1], c = chunk.indices[i + 2];
            REQUIRE(a < chunk.vertices.size());
            REQUIRE(b < chunk.vertices.size());
            REQUIRE(c < chunk.vertices.size());
            const auto uv = [](std::uint32_t index) { return glm::dvec2(index % (segments + 1), index / (segments + 1)); };
            const auto ab = uv(b) - uv(a), ac = uv(c) - uv(a);
            const double triangleArea = (ab.x * ac.y - ab.y * ac.x) * 0.5;
            REQUIRE(triangleArea > 0);
            area += triangleArea;
            const auto p = glm::dvec3(chunk.vertices[a].position);
            const auto q = glm::dvec3(chunk.vertices[b].position);
            const auto r = glm::dvec3(chunk.vertices[c].position);
            REQUIRE(glm::dot(glm::cross(q - p, r - p), p + chunk.origin) > 0);
        }
        REQUIRE(area == Approx(segments * segments));
    }
}

TEST_CASE("Adaptive terrain edges remain conforming and bounded for every stitch mask") {
    const fits::PlanetConfig planet;
    const auto direction = glm::normalize(glm::dvec3(0.7695555615, 0.2548656596, 0.5855149300));
    const auto tile = fits::tileAtDirection(direction, 11);
    constexpr int segments = 16;
    constexpr std::size_t baseCount = (segments + 1) * (segments + 1);
    for (std::uint8_t mask = 0; mask < 16; ++mask) {
        INFO("stitch mask " << int(mask));
        const auto chunk = fits::buildTerrainChunk(planet, {tile, mask, false, segments});
        REQUIRE(chunk.vertices.size() > baseCount);
        REQUIRE(chunk.vertices.size() <= baseCount + baseCount / 4);
        REQUIRE(chunk.indices.size() <= segments * segments * 6 + baseCount / 4 * 6);
        REQUIRE(chunk.surfaceCoordinates.size() == chunk.vertices.size());
        REQUIRE(chunk.cellIndexOffsets.size() == segments * segments + 1);
        REQUIRE(chunk.cellIndexOffsets.back() == chunk.indices.size());
        std::map<std::pair<std::uint32_t, std::uint32_t>, int> edges;
        double area = 0;
        for (std::size_t i = 0; i < chunk.indices.size(); i += 3) {
            const std::array ids{chunk.indices[i], chunk.indices[i + 1], chunk.indices[i + 2]};
            for (auto index : ids) REQUIRE(index < chunk.vertices.size());
            const auto ab = chunk.surfaceCoordinates[ids[1]] - chunk.surfaceCoordinates[ids[0]];
            const auto ac = chunk.surfaceCoordinates[ids[2]] - chunk.surfaceCoordinates[ids[0]];
            const double triangleArea = (ab.x * ac.y - ab.y * ac.x) * 0.5;
            REQUIRE(triangleArea > 0);
            area += triangleArea;
            const auto a = glm::dvec3(chunk.vertices[ids[0]].position);
            const auto b = glm::dvec3(chunk.vertices[ids[1]].position);
            const auto c = glm::dvec3(chunk.vertices[ids[2]].position);
            REQUIRE(glm::dot(glm::cross(b - a, c - a), chunk.origin + a) > 0);
            for (int edge = 0; edge < 3; ++edge) {
                const auto first = ids[std::size_t(edge)], second = ids[std::size_t((edge + 1) % 3)];
                ++edges[std::minmax(first, second)];
            }
        }
        REQUIRE(area == Approx(segments * segments));
        for (const auto& [edge, count] : edges) {
            REQUIRE(count <= 2);
            if (count == 2) continue;
            const auto a = chunk.surfaceCoordinates[edge.first], b = chunk.surfaceCoordinates[edge.second];
            INFO("open edge " << edge.first << " (" << a.x << "," << a.y << ") -> " << edge.second << " (" << b.x << "," << b.y << ")");
            REQUIRE(((a.x == 0 && b.x == 0) || (a.x == segments && b.x == segments)
                || (a.y == 0 && b.y == 0) || (a.y == segments && b.y == segments)));
        }
        for (std::size_t i = baseCount; i < chunk.vertices.size(); ++i) {
            const auto p = chunk.surfaceCoordinates[i];
            REQUIRE(p.x > 0);
            REQUIRE(p.x < segments);
            REQUIRE(p.y > 0);
            REQUIRE(p.y < segments);
        }
    }
}

TEST_CASE("Adaptive ground sampling follows uploaded triangles and reduces mountain surface error") {
    const fits::PlanetConfig planet;
    const auto direction = glm::normalize(glm::dvec3(0.7695555615, 0.2548656596, 0.5855149300));
    const auto tile = fits::tileAtDirection(direction, 11);
    constexpr int segments = 16;
    const auto mesh = std::make_shared<const fits::TerrainChunk>(fits::buildTerrainChunk(planet, {tile, 0, false, segments}));
    auto regular = std::make_shared<fits::TerrainChunk>(*mesh);
    regular->vertices.resize((segments + 1) * (segments + 1));
    regular->surfaceCoordinates.clear();
    regular->cellIndexOffsets.clear();
    regular->indices.clear();
    for (int y = 0; y < segments; ++y) for (int x = 0; x < segments; ++x) {
        const auto a = std::uint32_t(y * (segments + 1) + x), b = a + 1, c = a + segments + 1, d = c + 1;
        regular->indices.insert(regular->indices.end(), {a, b, c, b, d, c});
    }
    const std::array<std::shared_ptr<const fits::TerrainChunk>, 1> refinedChunks{mesh}, regularChunks{regular};
    const fits::GroundSampler refined(refinedChunks, planet), baseline(regularChunks, planet);
    double refinedError = 0, regularError = 0;
    for (int y = 0; y < segments; ++y) for (int x = 0; x < segments; ++x)
        for (double dy : {0.19, 0.53, 0.83}) for (double dx : {0.19, 0.53, 0.83}) {
            const auto dir = fits::tileDirection(tile, (x + dx) / segments, (y + dy) / segments);
            const double height = fits::terrainElevation(dir, planet);
            const auto a = refined.sample(dir), b = baseline.sample(dir);
            REQUIRE(a);
            REQUIRE(b);
            refinedError += std::abs(a->elevation - height);
            regularError += std::abs(b->elevation - height);
        }
    INFO("regular height error " << regularError << ", refined " << refinedError);
    REQUIRE(refinedError < regularError * 0.95);
    for (std::size_t i = (segments + 1) * (segments + 1); i < mesh->vertices.size(); ++i) {
        const auto uv = mesh->surfaceCoordinates[i];
        const auto sample = refined.sample(fits::tileDirection(tile, double(uv.x) / segments, double(uv.y) / segments));
        REQUIRE(sample);
        REQUIRE(glm::length(sample->position - (mesh->origin + glm::dvec3(mesh->vertices[i].position))) < 1e-4);
        REQUIRE(glm::length(sample->normal) == Approx(1).margin(1e-6));
    }
}

TEST_CASE("Rendered boundary vertices match their neighbors across cube faces and mixed LOD") {
    const fits::PlanetConfig planet;
    fits::LodSettings settings;
    settings.segments = 4;
    const auto direction = glm::normalize(glm::dvec3(1, 1, 1));
    const auto selected = fits::selectTerrain(planet, fits::surfacePosition(direction, planet) + direction * 300.0, settings);
    std::map<fits::TileId, fits::TerrainChunk> chunks;
    for (const auto key : selected) chunks.emplace(key.tile, fits::buildTerrainChunk(planet, key, settings.segments));
    std::size_t stitchedEdges = 0, crossFaceEdges = 0;
    for (const auto& [tile, chunk] : chunks) {
        const std::set<std::uint32_t> used(chunk.indices.begin(), chunk.indices.end());
        for (int edge = 0; edge < 4; ++edge) {
            auto neighbor = fits::adjacentTile(tile, fits::TileEdge(edge));
            while (!chunks.contains(neighbor) && neighbor.level > 0)
                neighbor = {neighbor.face, neighbor.level - 1, neighbor.x / 2, neighbor.y / 2};
            if (!chunks.contains(neighbor)) continue;
            const auto& other = chunks.at(neighbor);
            stitchedEdges += tile.level > neighbor.level;
            crossFaceEdges += tile.face != neighbor.face;
            for (int i = 0; i <= settings.segments; ++i) {
                const int x = edge == 0 ? 0 : edge == 1 ? settings.segments : i;
                const int y = edge == 2 ? 0 : edge == 3 ? settings.segments : i;
                const auto index = std::uint32_t(y * (settings.segments + 1) + x);
                if (!used.contains(index)) continue;
                const auto world = chunk.origin + glm::dvec3(chunk.vertices[index].position);
                bool match = false;
                for (const auto& vertex : other.vertices)
                    match |= glm::length(world - other.origin - glm::dvec3(vertex.position)) < 0.08;
                REQUIRE(match);
            }
        }
    }
    REQUIRE(stitchedEdges > 0);
    REQUIRE(crossFaceEdges > 0);
}
