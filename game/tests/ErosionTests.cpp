#include "world/Erosion.h"
#include "world/WorldGeneration.h"
#include "world/Watershed.h"
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <vector>

using Catch::Approx;

namespace {

double sum(const std::vector<double>& values) {
    return std::accumulate(values.begin(), values.end(), 0.0);
}

void requireBudget(const fits::ErosionResult& result, double cellMeters) {
    const double exported = result.exportedVolume / (cellMeters * cellMeters);
    const double tolerance = 1e-9 * std::max(1.0, sum(result.removed));
    REQUIRE(sum(result.heightDelta) + exported == Approx(0.0).margin(tolerance));
    REQUIRE(sum(result.removed) - sum(result.deposited) == Approx(exported).margin(tolerance));
    for (std::size_t i = 0; i < result.heights.size(); ++i) {
        REQUIRE(std::isfinite(result.heights[i]));
        REQUIRE(result.removed[i] >= 0.0);
        REQUIRE(result.deposited[i] >= 0.0);
        REQUIRE(result.sediment[i] >= 0.0);
        REQUIRE(result.sediment[i] + tolerance >= result.heightDelta[i]);
    }
}

}

TEST_CASE("Thermal erosion redistributes steep slopes without losing solid volume") {
    constexpr int size = 17;
    std::vector<double> bed(size * size, 100.0), dry(bed.size(), 0.0), rock(bed.size(), 0.5);
    bed[std::size_t(8 * size + 8)] = 180.0;
    fits::ErosionSettings settings;
    settings.iterations = 16;
    const auto result = fits::erodeTerrain(size, 10.0, bed, dry, rock, {}, settings);
    requireBudget(result, 10.0);
    REQUIRE(result.heights[std::size_t(8 * size + 8)] < 160.0);
    REQUIRE(result.sediment[std::size_t(8 * size + 7)] > 0.0);
    REQUIRE(result.exportedVolume == 0.0);
    for (int i = 0; i < size; ++i) {
        REQUIRE(result.heights[std::size_t(i)] == bed[std::size_t(i)]);
        REQUIRE(result.heights[std::size_t((size - 1) * size + i)] == bed[std::size_t((size - 1) * size + i)]);
        REQUIRE(result.heights[std::size_t(i * size)] == bed[std::size_t(i * size)]);
        REQUIRE(result.heights[std::size_t(i * size + size - 1)] == bed[std::size_t(i * size + size - 1)]);
    }
    settings.iterations = 0;
    const auto identity = fits::erodeTerrain(size, 10.0, bed, dry, rock, {}, settings);
    REQUIRE(identity.heights == bed);
    REQUIRE(sum(identity.heightDelta) == 0);
}

TEST_CASE("Converging thermal transfers respect the receivers deposition budget") {
    constexpr int size = 9;
    std::vector<double> bed(size * size, 100.0), dry(bed.size(), 0.0), rock(bed.size(), 0.5);
    bed[std::size_t(4 * size + 4)] = 0;
    fits::ErosionSettings settings;
    settings.iterations = 1;
    settings.maxStep = 1.0;
    const auto result = fits::erodeTerrain(size, 10.0, bed, dry, rock, {}, settings);
    requireBudget(result, 10.0);
    REQUIRE(result.deposited[std::size_t(4 * size + 4)] == Approx(settings.maxStep));
    for (std::size_t i = 0; i < bed.size(); ++i) {
        REQUIRE(result.deposited[i] <= settings.maxStep + 1e-12);
        REQUIRE(result.removed[i] <= settings.maxStep + 1e-12);
    }
}

TEST_CASE("Fluvial incision depends on rainfall and rock hardness and exports its load") {
    constexpr int size = 17;
    std::vector<double> bed(size * size), rain(bed.size(), 0.0), soft(bed.size(), 0.0), hard(bed.size(), 1.0);
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x) bed[std::size_t(y * size + x)] = 250.0 - y * 10.0 + std::abs(x - 8) * 3.0;
    fits::ErosionSettings settings;
    settings.thermalRate = 0;
    settings.iterations = 1;
    const auto dry = fits::erodeTerrain(size, 10.0, bed, rain, soft, {}, settings);
    REQUIRE(dry.heights == bed);
    rain[std::size_t(4 * size + 8)] = 1.0;
    const auto a = fits::erodeTerrain(size, 10.0, bed, rain, soft, {}, settings);
    const auto b = fits::erodeTerrain(size, 10.0, bed, rain, hard, {}, settings);
    requireBudget(a, 10.0);
    requireBudget(b, 10.0);
    REQUIRE(sum(a.removed) > sum(b.removed) * 1.5);
    REQUIRE(a.exportedVolume > 0);
    REQUIRE(b.exportedVolume > 0);
    const auto again = fits::erodeTerrain(size, 10.0, bed, rain, soft, {}, settings);
    REQUIRE(again.heights == a.heights);
    REQUIRE(again.sediment == a.sediment);
    REQUIRE(again.exportedVolume == a.exportedVolume);
}

TEST_CASE("River transport deposits sediment where a steep channel reaches gentler ground") {
    constexpr int size = 25;
    std::vector<double> bed(size * size), rain(bed.size(), 1.0), rock(bed.size(), 0.2);
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x)
            bed[std::size_t(y * size + x)] = (y < 12 ? 150.0 - y * 10.0 : 40.0 - (y - 12) * 0.1) + std::abs(x - 12) * 4.0;
    fits::ErosionSettings settings;
    settings.thermalRate = 0;
    const auto result = fits::erodeTerrain(size, 10.0, bed, rain, rock, {}, settings);
    requireBudget(result, 10.0);
    double downstreamSediment = 0;
    for (int y = 12; y < size - 1; ++y)
        for (int x = 8; x <= 16; ++x) downstreamSediment += result.sediment[std::size_t(y * size + x)];
    REQUIRE(sum(result.removed) > 0.0);
    REQUIRE(downstreamSediment > 1.0);
    REQUIRE(result.exportedVolume > 0.0);
}

TEST_CASE("Protected terrain cannot erode or accumulate deposits") {
    constexpr int size = 17;
    std::vector<double> bed(size * size), rain(bed.size(), 1.0), rock(bed.size(), 0.3), mobility(bed.size(), 1.0);
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            const auto i = std::size_t(y * size + x);
            bed[i] = 250.0 - y * 10.0 + std::abs(x - 8) * 4.0;
            if (x >= 7 && x <= 9 && y >= 7 && y <= 9) mobility[i] = 0.0;
        }
    }
    const auto result = fits::erodeTerrain(size, 10.0, bed, rain, rock, mobility);
    requireBudget(result, 10.0);
    for (std::size_t i = 0; i < bed.size(); ++i) {
        if (mobility[i] > 0.0) continue;
        REQUIRE(result.heights[i] == bed[i]);
        REQUIRE(result.removed[i] == 0.0);
        REQUIRE(result.deposited[i] == 0.0);
        REQUIRE(result.sediment[i] == 0.0);
    }
}

TEST_CASE("Watershed traversal always puts a downstream receiver before its source") {
    constexpr int size = 17;
    std::vector<double> bed(size * size, 20.0);
    bed[std::size_t(8 * size + 8)] = -10;
    const fits::Watershed basin(size, 10.0, bed);
    const auto order = basin.downstreamFirst();
    REQUIRE(order.size() == bed.size());
    std::vector<int> position(bed.size(), -1);
    for (std::size_t i = 0; i < order.size(); ++i) {
        REQUIRE(position[std::size_t(order[i])] == -1);
        position[std::size_t(order[i])] = int(i);
    }
    for (std::size_t i = 0; i < bed.size(); ++i) {
        const int next = basin.cells()[i].downstream;
        if (next >= 0) REQUIRE(position[std::size_t(next)] < position[i]);
    }
}

TEST_CASE("Regional erosion conserves its survey and protects the cave coast and outer boundary") {
    const fits::PlanetConfig planet;
    const auto region = fits::generationRegion(planet);
    const auto survey = fits::generateRegionalErosion(planet);
    requireBudget(survey, region.cellMeters);
    REQUIRE(*std::min_element(survey.heightDelta.begin(), survey.heightDelta.end()) < -0.01);
    REQUIRE(*std::max_element(survey.heightDelta.begin(), survey.heightDelta.end()) > 0.01);
    int protectedCave = 0;
    for (int y = 0; y < region.size; ++y) {
        for (int x = 0; x < region.size; ++x) {
            const auto i = std::size_t(y * region.size + x);
            const auto dir = region.direction(glm::dvec2(x - region.size / 2, y - region.size / 2) * region.cellMeters, planet);
            const double base = survey.heights[i] - survey.heightDelta[i];
            const bool cave = glm::length(dir - region.up) * planet.radius <= 380.0;
            if (cave) ++protectedCave;
            if (cave || base <= 0 || x == 0 || y == 0 || x == region.size - 1 || y == region.size - 1) {
                REQUIRE(survey.heightDelta[i] == 0.0);
                REQUIRE(survey.sediment[i] == 0.0);
            }
        }
    }
    REQUIRE(protectedCave > 0);
    const auto tile = fits::tileAtDirection(region.direction({0, 0}, planet), 12);
    const auto coarse = fits::buildTerrainChunk(planet, {tile, 0, false, 8});
    const auto fine = fits::buildTerrainChunk(planet, {tile, 0, false, 16});
    for (int y = 0; y <= 8; ++y) {
        for (int x = 0; x <= 8; ++x) {
            const auto& a = coarse.vertices[std::size_t(y * 9 + x)];
            const auto& b = fine.vertices[std::size_t(y * 2 * 17 + x * 2)];
            REQUIRE(a.erosion == b.erosion);
            const auto generated = fits::sampleGeneratedTerrain(fits::tileDirection(tile, x / 8.0, y / 8.0), planet);
            REQUIRE(a.erosion == glm::vec2(generated.eroded, generated.sediment));
        }
    }
}

TEST_CASE("Erosion rejects invalid inputs and unstable rates") {
    std::vector<double> bed(25, 20.0), rain(25, 1.0), rock(25, 0.5);
    REQUIRE_THROWS(fits::erodeTerrain(4, 10.0, bed, rain, rock));
    REQUIRE_THROWS(fits::erodeTerrain(5, 0.0, bed, rain, rock));
    auto settings = fits::ErosionSettings{};
    settings.thermalRate = 0.3;
    REQUIRE_THROWS(fits::erodeTerrain(5, 10.0, bed, rain, rock, {}, settings));
    settings = {};
    settings.iterations = -1;
    REQUIRE_THROWS(fits::erodeTerrain(5, 10.0, bed, rain, rock, {}, settings));
    rock[12] = 1.1;
    REQUIRE_THROWS(fits::erodeTerrain(5, 10.0, bed, rain, rock));
    rock[12] = 0.5;
    bed[12] = std::numeric_limits<double>::quiet_NaN();
    REQUIRE_THROWS(fits::erodeTerrain(5, 10.0, bed, rain, rock));
}
