#include "world/Geology.h"
#include "world/Biome.h"
#include "world/SurfaceMorphology.h"
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <future>
#include <set>

using Catch::Approx;

namespace {

std::array<double, 10> fields(const fits::GeologySample& sample) {
    return {sample.boundary, sample.compression, sample.extension, sample.fracture, sample.volcanism,
        sample.hardness, sample.spires, sample.redbeds, sample.basins, fits::geologicalMicroAmplitude(sample)};
}

void requireContinuous(glm::dvec3 a, glm::dvec3 b, const fits::PlanetConfig& planet) {
    const auto first = fits::sampleGeology(a, planet);
    const auto second = fits::sampleGeology(b, planet);
    const auto x = fields(first), y = fields(second);
    for (std::size_t i = 0; i < x.size(); ++i) REQUIRE(std::abs(x[i] - y[i]) < 1e-4);
    for (std::size_t i = 0; i < first.rockWeights.size(); ++i)
        REQUIRE(std::abs(first.rockWeights[i] - second.rockWeights[i]) < 1e-4);
    REQUIRE(std::abs(fits::geologicalReliefDelta(a, 1200, first, planet)
        - fits::geologicalReliefDelta(b, 1200, second, planet)) < 0.01);
}

}

TEST_CASE("Geological plates mix bounded rock and deformation fields over the whole sphere") {
    const fits::PlanetConfig planet;
    std::set<int> plates;
    double compression = 0, extension = 0, volcanic = 0;
    std::array<double, std::size_t(fits::RockType::Count)> rocks{};
    for (int face = 0; face < 6; ++face) {
        for (int y = 0; y <= 8; ++y) {
            for (int x = 0; x <= 8; ++x) {
                const auto dir = fits::cubeDirection(face, -1.0 + x * 0.25, -1.0 + y * 0.25);
                const auto sample = fits::sampleGeology(dir, planet);
                REQUIRE(sample.plate >= 0);
                REQUIRE(sample.plate < 16);
                plates.insert(sample.plate);
                double sum = 0;
                for (std::size_t i = 0; i < rocks.size(); ++i) {
                    REQUIRE(sample.rockWeights[i] >= 0);
                    REQUIRE(sample.rockWeights[i] <= 1);
                    sum += sample.rockWeights[i];
                    rocks[i] = std::max(rocks[i], sample.rockWeights[i]);
                }
                REQUIRE(sum == Approx(1.0).margin(1e-12));
                const auto continuous = fields(sample);
                for (std::size_t i = 0; i < continuous.size() - 1; ++i) {
                    REQUIRE(std::isfinite(continuous[i]));
                    REQUIRE(continuous[i] >= 0);
                    REQUIRE(continuous[i] <= 1);
                }
                REQUIRE(continuous.back() >= 0.30);
                REQUIRE(continuous.back() <= 1.40);
                REQUIRE(sample.compression * sample.extension == 0.0);
                compression = std::max(compression, sample.compression);
                extension = std::max(extension, sample.extension);
                volcanic = std::max(volcanic, sample.volcanism);
            }
        }
    }
    REQUIRE(plates.size() == 16);
    for (const auto rock : rocks) REQUIRE(rock > 0.5);
    REQUIRE(compression > 0.2);
    REQUIRE(extension > 0.2);
    REQUIRE(volcanic > 0.2);
}

TEST_CASE("Geology is seed deterministic across worker threads and cache replacement") {
    const fits::PlanetConfig planet;
    const auto direction = glm::normalize(glm::dvec3(0.5, 0.2, -0.8));
    const auto first = fits::sampleGeology(direction, planet);
    auto other = planet;
    other.seed ^= 0x39AE15u;
    const auto changed = fits::sampleGeology(direction, other);
    REQUIRE(fields(changed) != fields(first));
    REQUIRE(changed.rockWeights != first.rockWeights);
    const auto restored = fits::sampleGeology(direction, planet);
    REQUIRE(fields(restored) == fields(first));
    REQUIRE(restored.rockWeights == first.rockWeights);
    auto worker = std::async(std::launch::async, [&] { return fits::sampleGeology(direction, planet); });
    const auto threaded = worker.get();
    REQUIRE(fields(threaded) == fields(first));
    REQUIRE(threaded.rockWeights == first.rockWeights);
    REQUIRE(threaded.plate == first.plate);
}

TEST_CASE("Geology stays continuous across plate boundaries cube seams and poles") {
    const fits::PlanetConfig planet;
    int transitions = 0;
    auto direction = [](double angle) { return glm::normalize(glm::dvec3(std::cos(angle), 0.21, std::sin(angle))); };
    for (int i = 0; i < 256; ++i) {
        double left = i * 6.283185307179586 / 256;
        double right = (i + 1) * 6.283185307179586 / 256;
        const int plate = fits::sampleGeology(direction(left), planet).plate;
        if (fits::sampleGeology(direction(right), planet).plate == plate) continue;
        for (int j = 0; j < 32; ++j) {
            const double middle = (left + right) * 0.5;
            if (fits::sampleGeology(direction(middle), planet).plate == plate) left = middle;
            else right = middle;
        }
        requireContinuous(direction(left), direction(right), planet);
        ++transitions;
    }
    REQUIRE(transitions >= 4);
    for (const auto seam : {glm::dvec3(1, 1, 0.3), glm::dvec3(-1, 0.3, 1), glm::dvec3(0.3, -1, -1),
             glm::dvec3(0, 1, 0), glm::dvec3(0, -1, 0)}) {
        requireContinuous(glm::normalize(seam + glm::dvec3(1e-8, 0, 0)),
            glm::normalize(seam - glm::dvec3(1e-8, 0, 0)), planet);
    }
}

TEST_CASE("Geological relief follows deformation and rock instead of ecological weights") {
    const fits::PlanetConfig planet;
    fits::GeologySample neutral;
    auto compressed = neutral, extended = neutral, pillars = neutral, basin = neutral;
    compressed.compression = 1;
    extended.extension = 1;
    pillars.spires = 1;
    basin.basins = 1;
    double mountain = 0, rift = 0, tallest = 0;
    for (int i = 0; i < 256; ++i) {
        const auto dir = fits::cubeDirection(i % 6, -0.95 + (i % 16) * 0.12, -0.95 + (i / 16) * 0.12);
        REQUIRE(fits::geologicalReliefDelta(dir, 1200, neutral, planet) == 0);
        const double uplift = fits::geologicalReliefDelta(dir, 1200, compressed, planet);
        const double opening = fits::geologicalReliefDelta(dir, 1200, extended, planet);
        REQUIRE(uplift >= 0);
        REQUIRE(opening <= 0);
        mountain = std::max(mountain, uplift);
        rift = std::min(rift, opening);
        tallest = std::max(tallest, fits::geologicalReliefDelta(dir, 280, pillars, planet));
        REQUIRE(fits::geologicalReliefDelta(dir, 2300, pillars, planet) == 0);
        REQUIRE(fits::geologicalReliefDelta(dir, 48, basin, planet) < 0);
    }
    REQUIRE(mountain > 200);
    REQUIRE(rift < -50);
    REQUIRE(tallest > 120);
    auto soft = neutral, hard = neutral;
    soft.hardness = 0.45;
    hard.hardness = 0.95;
    REQUIRE(fits::geologicalMicroAmplitude(hard) > fits::geologicalMicroAmplitude(soft));
}

TEST_CASE("Geological relief has no seabed uplift or threshold step near the coast") {
    const fits::PlanetConfig planet;
    fits::GeologySample strongest;
    strongest.compression = strongest.extension = strongest.spires = strongest.volcanism = strongest.basins = strongest.hardness = 1;
    for (int i = 0; i < 24; ++i) {
        const auto dir = fits::cubeDirection(i % 6, -0.9 + i * 0.07, 0.2);
        for (double height : {-30.0, -16.001, -15.999, 0.0})
            REQUIRE(fits::geologicalReliefDelta(dir, height, strongest, planet) == 0);
        REQUIRE(std::abs(fits::geologicalReliefDelta(dir, 0.001, strongest, planet)) < 1e-6);
        for (double threshold : {0.0, 40.0, 80.0, 150.0, 200.0, 300.0, 900.0, 1000.0, 1800.0}) {
            const double a = fits::geologicalReliefDelta(dir, threshold - 0.0001, strongest, planet);
            const double b = fits::geologicalReliefDelta(dir, threshold + 0.0001, strongest, planet);
            REQUIRE(std::abs(a - b) < 0.01);
        }
    }
}

TEST_CASE("Surface chunks carry the same geological provinces as biome classification at every LOD") {
    const fits::PlanetConfig planet;
    const auto tile = fits::tileAtDirection(glm::normalize(glm::dvec3(-0.5, 0.3, -1)), 10);
    const auto coarse = fits::buildTerrainChunk(planet, {tile, 0, false, 8});
    const auto fine = fits::buildTerrainChunk(planet, {tile, 0, false, 16});
    for (int y = 0; y <= 8; ++y) {
        for (int x = 0; x <= 8; ++x) {
            const auto dir = fits::tileDirection(tile, x / 8.0, y / 8.0);
            const auto province = fits::geologyProvinces(fits::sampleGeology(dir, planet));
            const auto drivers = fits::sampleBiomeDrivers(dir, fits::terrainElevation(dir, planet), planet);
            REQUIRE(province == glm::vec4(drivers.spireProvince, drivers.ashProvince, drivers.redProvince, drivers.mirrorProvince));
            const auto& a = coarse.vertices[std::size_t(y * 9 + x)];
            const auto& b = fine.vertices[std::size_t(y * 2 * 17 + x * 2)];
            REQUIRE(a.geology == province);
            REQUIRE(a.geology == b.geology);
            REQUIRE(a.bedrock == fits::geologyRocks(fits::sampleGeology(dir, planet)));
            REQUIRE(a.bedrock == b.bedrock);
            REQUIRE(a.morphology == fits::terrainMorphology(dir, planet));
            REQUIRE(a.morphology == b.morphology);
            REQUIRE(a.position == b.position);
            REQUIRE(a.elevation == b.elevation);
        }
    }
}

TEST_CASE("Jointed geological relief leaves coast valley floors and the cave unchanged") {
    const fits::PlanetConfig planet;
    auto geology = fits::sampleGeology(glm::normalize(glm::dvec3(-0.5, 0.3, -1)), planet);
    geology.hardness = 1;
    const auto direction = glm::normalize(glm::dvec3(-0.5, 0.3, -1));
    for (double height : {-42.0, 0.0, 80.0, 180.0})
        REQUIRE(fits::geologicalMesoRelief(direction, height, geology, planet) == 0);
    REQUIRE(fits::geologicalMesoRelief(fits::terrainReferenceDirection(planet), 1800, geology, planet) == 0);
    const auto up = fits::terrainReferenceDirection(planet);
    const auto east = glm::normalize(glm::cross(glm::dvec3(0, 1, 0), up));
    for (double distance : {380.0, 950.0}) {
        const auto a = glm::normalize(up * planet.radius + east * (distance - 1e-6));
        const auto b = glm::normalize(up * planet.radius + east * (distance + 1e-6));
        REQUIRE(std::abs(fits::geologicalMesoRelief(a, 1800, geology, planet) - fits::geologicalMesoRelief(b, 1800, geology, planet)) < 0.001);
    }
}

TEST_CASE("Jointed relief is seeded bounded and continuous at cube seams") {
    const fits::PlanetConfig planet;
    double low = 0, high = 0;
    glm::dvec3 strongest(0, 0, 1);
    double strongestRelief = 0;
    for (int i = 0; i < 20; ++i) {
        const auto direction = fits::cubeDirection(i % 6, -0.8 + i * 0.075, 0.3);
        const auto geology = fits::sampleGeology(direction, planet);
        const double relief = fits::geologicalMesoRelief(direction, 1800, geology, planet);
        REQUIRE(relief == fits::geologicalMesoRelief(direction, 1800, geology, planet));
        REQUIRE(std::abs(relief) <= 202.0);
        low = std::min(low, relief); high = std::max(high, relief);
        if (std::abs(relief) > strongestRelief) { strongest = direction; strongestRelief = std::abs(relief); }
        const auto near = glm::normalize(direction + glm::dvec3(1e-9, 0, 0));
        REQUIRE(std::abs(relief - fits::geologicalMesoRelief(near, 1800, geology, planet)) < 0.01);
    }
    REQUIRE(low < -5);
    REQUIRE(high - low > 10);
    const auto direction = strongest;
    const auto geology = fits::sampleGeology(direction, planet);
    auto other = planet; ++other.seed;
    REQUIRE(std::abs(fits::geologicalMesoRelief(direction, 1800, geology, planet) - fits::geologicalMesoRelief(direction, 1800, geology, other)) > 0.01);
}

TEST_CASE("Cliff relief cache keeps seed radius and worker results independent") {
    const fits::PlanetConfig planet;
    const auto direction = glm::normalize(glm::dvec3(-0.08782850, 0.44394811, 0.89173776));
    const auto geology = fits::sampleGeology(direction, planet);
    const auto sample = [&](const fits::PlanetConfig& config) {
        return fits::geologicalMesoRelief(direction, 1800, geology, config);
    };
    const double original = sample(planet);
    auto other = planet;
    other.seed += 7;
    sample(other);
    other = planet;
    other.radius *= 1.25;
    sample(other);
    REQUIRE(sample(planet) == original);
    auto worker = std::async(std::launch::async, [&] { return sample(planet); });
    REQUIRE(worker.get() == original);
}

TEST_CASE("Rock fracture gaps remain continuous through their spatial cache cell boundaries") {
    constexpr std::uint32_t seed = 4550;
    for (int axis = 0; axis < 3; ++axis) {
        for (int cell = -12; cell <= 12; ++cell) {
            glm::dvec3 point(317.1, -681.7, 431.3);
            point[axis] = cell * 180.0;
            auto a = point, b = point;
            a[axis] -= 1e-6; b[axis] += 1e-6;
            const double left = fits::geologicalFractureGap(a, seed);
            const double right = fits::geologicalFractureGap(b, seed);
            REQUIRE(std::isfinite(left));
            REQUIRE(left >= 0);
            REQUIRE(left < 400);
            REQUIRE(std::abs(left - right) < 1e-4);
        }
    }
    const glm::dvec3 point(640123.7, -31785.5, 19827.1);
    const double expected = fits::geologicalFractureGap(point, seed);
    REQUIRE(std::abs(expected - fits::geologicalFractureGap(point, seed + 1)) > 0.01);
    REQUIRE(fits::geologicalFractureGap(point, seed) == expected);
    auto worker = std::async(std::launch::async, [&] { return fits::geologicalFractureGap(point, seed); });
    REQUIRE(worker.get() == expected);
}
