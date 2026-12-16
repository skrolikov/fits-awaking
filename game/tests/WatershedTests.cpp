#include "world/Watershed.h"
#include "world/WorldGeneration.h"
#include "world/Climate.h"
#include "world/TerrainDensity.h"
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <vector>

using Catch::Approx;

TEST_CASE("Drainage fills a lake to its outlet and routes every cell without cycles") {
    constexpr int size = 9;
    std::vector<double> heights(size * size, 12.0);
    for (int y = 2; y <= 6; ++y)
        for (int x = 2; x <= 6; ++x) heights[std::size_t(y * size + x)] = 1.0;
    heights[std::size_t(4 * size + 7)] = 4.0;
    heights[std::size_t(4 * size + 8)] = 0.0;
    fits::Watershed basin(size, 10.0, heights);
    REQUIRE(basin.cell(4, 4).spill == Approx(4.0));
    REQUIRE_FALSE(basin.cell(4, 4).ocean);
    REQUIRE(basin.cell(8, 4).ocean);
    double outletRunoff = 0;
    for (int i = 0; i < size * size; ++i) {
        auto current = i;
        int steps = 0;
        while (basin.cells()[std::size_t(current)].downstream >= 0) {
            const auto& cell = basin.cells()[std::size_t(current)];
            const auto& next = basin.cells()[std::size_t(cell.downstream)];
            REQUIRE(next.spill <= cell.spill);
            REQUIRE(std::abs(current % size - cell.downstream % size) <= 1);
            REQUIRE(std::abs(current / size - cell.downstream / size) <= 1);
            current = cell.downstream;
            REQUIRE(++steps < size * size);
        }
        REQUIRE((current % size == 0 || current / size == 0 || current % size == size - 1 || current / size == size - 1));
        if (basin.cells()[std::size_t(i)].downstream < 0) outletRunoff += basin.cells()[std::size_t(i)].runoffArea;
    }
    REQUIRE(outletRunoff == Approx(size * size * 100.0));
}

TEST_CASE("Drainage distinguishes an inland depression from connected ocean") {
    constexpr int size = 9;
    std::vector<double> heights(size * size, -8.0);
    for (int y = 2; y <= 6; ++y)
        for (int x = 2; x <= 6; ++x) heights[std::size_t(y * size + x)] = 6.0;
    heights[std::size_t(4 * size + 4)] = -25.0;
    fits::Watershed basin(size, 40.0, heights);
    REQUIRE(basin.cell(0, 4).ocean);
    REQUIRE_FALSE(basin.cell(4, 4).ocean);
    REQUIRE(basin.cell(4, 4).spill == Approx(6.0));
}

TEST_CASE("Drainage conserves rainfall weighted area on slopes and flat plateaus") {
    constexpr int size = 17;
    for (bool flat : {false, true}) {
        std::vector<double> heights(size * size, 3.0);
        std::vector<double> rainfall(size * size);
        for (int y = 0; y < size; ++y) {
            for (int x = 0; x < size; ++x) {
                if (!flat) heights[std::size_t(y * size + x)] = 3.0 + x * 2.0;
                rainfall[std::size_t(y * size + x)] = (x + y) % 5 * 0.25;
            }
        }
        fits::Watershed basin(size, 20.0, heights, rainfall);
        fits::Watershed again(size, 20.0, heights, rainfall);
        double outflow = 0;
        for (std::size_t i = 0; i < heights.size(); ++i) {
            const auto& cell = basin.cells()[i];
            REQUIRE(cell.spill == Approx(cell.bed));
            REQUIRE(cell.downstream == again.cells()[i].downstream);
            REQUIRE(cell.runoffArea == again.cells()[i].runoffArea);
            if (cell.downstream < 0) outflow += cell.runoffArea;
        }
        REQUIRE(outflow == Approx(std::accumulate(rainfall.begin(), rainfall.end(), 0.0) * 400.0));
    }
    std::vector<double> heights(size * size, 3.0), dry(size * size, 0.0);
    fits::Watershed desert(size, 20.0, heights, dry);
    for (const auto& cell : desert.cells()) REQUIRE(cell.runoffArea == 0.0);
    REQUIRE_THROWS(fits::Watershed(1, 20.0, heights));
    REQUIRE_THROWS(fits::Watershed(size, 0.0, heights));
    heights[10] = std::numeric_limits<double>::quiet_NaN();
    REQUIRE_THROWS(fits::Watershed(size, 20.0, heights));
}

TEST_CASE("The generated region shares terrain water and density across chunk resolutions") {
    const fits::PlanetConfig planet;
    const auto region = fits::generationRegion(planet);
    const fits::TerrainDensity density(planet);
    int rivers = 0, lakes = 0;
    for (int y = 16; y <= 112; y += 3) {
        for (int x = 16; x <= 112; x += 3) {
            const glm::dvec2 local = glm::dvec2(x - region.size / 2, y - region.size / 2) * region.cellMeters;
            const auto dir = region.direction(local, planet);
            REQUIRE(glm::length(region.local(dir, planet) - local) < 1e-8);
            const auto sample = fits::sampleGeneratedTerrain(dir, planet);
            REQUIRE(std::isfinite(sample.elevation));
            REQUIRE(sample.elevation <= fits::baseTerrainElevation(dir, planet) + sample.sediment + 1e-7);
            REQUIRE(fits::terrainElevation(dir, planet) == sample.elevation);
            if (sample.waterDepth > 0.0) {
                REQUIRE(sample.hasWaterSurface);
                REQUIRE(sample.waterBoundary == sample.waterDepth);
            } else if (sample.hasWaterSurface) {
                REQUIRE(sample.waterBoundary <= 0.0);
            }
            if (sample.waterDepth > 0.5) {
                REQUIRE(sample.waterElevation == Approx(sample.elevation + sample.waterDepth));
                const auto climate = fits::sampleClimate(dir, sample.elevation, 0.0, planet);
                REQUIRE(climate.forestDensity == 0.0);
                REQUIRE(climate.grassCover == 0.0);
                const auto surface = fits::surfacePosition(dir, planet);
                REQUIRE(std::abs(density.sample(surface)) < 1e-7);
                if (sample.river > 0.1) ++rivers;
                else ++lakes;
            }
        }
    }
    REQUIRE(rivers > 0);
    REQUIRE(lakes > 0);
    const auto cave = density.site().up;
    REQUIRE(fits::terrainElevation(cave, planet) == fits::baseTerrainElevation(cave, planet));
    const auto outside = region.direction({12000.0, 0.0}, planet);
    REQUIRE(fits::terrainElevation(outside, planet) == fits::baseTerrainElevation(outside, planet));
    const auto dir = region.direction({0, 0}, planet);
    const auto tile = fits::tileAtDirection(dir, 12);
    const auto coarse = fits::buildTerrainChunk(planet, {tile, 0, false, 8});
    const auto fine = fits::buildTerrainChunk(planet, {tile, 0, false, 16});
    for (int y = 0; y <= 8; ++y) {
        for (int x = 0; x <= 8; ++x) {
            const auto& a = coarse.vertices[std::size_t(y * 9 + x)];
            const auto& b = fine.vertices[std::size_t(y * 2 * 17 + x * 2)];
            REQUIRE(a.position == b.position);
            REQUIRE(a.elevation == b.elevation);
        }
    }
}

TEST_CASE("Generated drainage joins continuously across survey cells and region boundaries") {
    const fits::PlanetConfig planet;
    const auto region = fits::generationRegion(planet);
    for (int y = 24; y <= 104; y += 4) {
        for (int x = 24; x <= 104; x += 4) {
            for (const auto offset : {glm::dvec2(0.0, 0.37), glm::dvec2(0.37, 0.0)}) {
                const auto point = (glm::dvec2(x, y) + offset - double(region.size / 2)) * region.cellMeters;
                const auto delta = offset.x == 0.0 ? glm::dvec2(0.0001, 0.0) : glm::dvec2(0.0, 0.0001);
                const auto a = fits::sampleGeneratedTerrain(region.direction(point - delta, planet), planet);
                const auto b = fits::sampleGeneratedTerrain(region.direction(point + delta, planet), planet);
                CAPTURE(x, y, offset.x, offset.y, a.elevation, b.elevation, a.waterDepth, b.waterDepth);
                REQUIRE(std::abs(a.elevation - b.elevation) < 0.01);
                REQUIRE(std::abs(a.waterDepth - b.waterDepth) < 0.01);
            }
        }
    }
    const double extent = region.size / 2 * region.cellMeters;
    for (const auto edge : {glm::dvec2(extent, 0), glm::dvec2(-extent, 0), glm::dvec2(0, extent), glm::dvec2(0, -extent)}) {
        const auto dir = region.direction(edge, planet);
        const auto sample = fits::sampleGeneratedTerrain(dir, planet);
        REQUIRE(sample.elevation == Approx(fits::baseTerrainElevation(dir, planet)).margin(1e-8));
        REQUIRE(sample.waterDepth < 1e-8);
    }
}
