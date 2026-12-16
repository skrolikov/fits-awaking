#include "world/Biome.h"
#include "world/Climate.h"
#include "world/TerrainMaterial.h"
#include "world/BiomeSurvey.h"
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <set>
#include <string>

using Catch::Approx;

namespace {

fits::BiomeDrivers driversFor(fits::BiomeId biome) {
    fits::BiomeDrivers drivers;
    const auto& definition = fits::biomeDefinition(biome);
    drivers.temperature = definition.temperature;
    drivers.moisture = definition.moisture;
    drivers.elevation = definition.elevation;
    drivers.rugged = definition.rugged;
    drivers.shore = 0;
    switch (biome) {
    case fits::BiomeId::Highlands:
        drivers.temperature = 0.2f;
        drivers.moisture = 0.45f;
        drivers.elevation = 2200;
        drivers.rugged = 0.86f;
        drivers.spireProvince = 1;
        break;
    case fits::BiomeId::Spires:
        drivers.temperature = 0.95f;
        drivers.moisture = 0.12f;
        drivers.elevation = 260;
        drivers.rugged = 0.24f;
        drivers.spireProvince = 1;
        break;
    case fits::BiomeId::Elderwood:
        drivers.temperature = 0.52f;
        drivers.moisture = 0.78f;
        drivers.elevation = 220;
        drivers.rugged = 0.30f;
        break;
    case fits::BiomeId::Frostlands:
        drivers.temperature = -0.12f;
        drivers.moisture = 0.40f;
        drivers.elevation = 380;
        drivers.rugged = 0.10f;
        break;
    case fits::BiomeId::Ashlands:
        drivers.temperature = 0.98f;
        drivers.moisture = 0.18f;
        drivers.elevation = 540;
        drivers.rugged = 0.50f;
        drivers.ashProvince = 1;
        break;
    case fits::BiomeId::Verdant:
        drivers.temperature = 0.96f;
        drivers.moisture = 0.88f;
        drivers.elevation = 170;
        drivers.rugged = 0.38f;
        break;
    case fits::BiomeId::Mire:
        drivers.temperature = 0.48f;
        drivers.moisture = 0.94f;
        drivers.elevation = 6;
        drivers.rugged = 0.08f;
        break;
    case fits::BiomeId::Redlands:
        drivers.temperature = 0.82f;
        drivers.moisture = 0.26f;
        drivers.elevation = 760;
        drivers.rugged = 0.72f;
        drivers.redProvince = 1;
        break;
    case fits::BiomeId::Sunfields:
        drivers.temperature = 0.68f;
        drivers.moisture = 0.40f;
        drivers.elevation = 150;
        drivers.rugged = 0.10f;
        break;
    case fits::BiomeId::Coast:
        drivers.temperature = 0.62f;
        drivers.moisture = 0.50f;
        drivers.elevation = 8;
        drivers.rugged = 0.30f;
        drivers.shore = 1;
        break;
    case fits::BiomeId::Mirrorlands:
        drivers.temperature = 0.74f;
        drivers.moisture = 0.08f;
        drivers.elevation = 10;
        drivers.rugged = 0.06f;
        drivers.mirrorProvince = 1;
        break;
    case fits::BiomeId::Karst: drivers.carbonate = 1; break;
    case fits::BiomeId::Saltmarsh: drivers.shore = 1; break;
    default:
        break;
    }
    return drivers;
}

}

TEST_CASE("Surface biomes resolve from climate and keep their cores distinct") {
    for (const auto biome : fits::kSurfaceBiomes) {
        const auto field = fits::resolveBiomes(driversFor(biome));
        REQUIRE_FALSE(field.openWater);
        float sum = 0;
        for (float weight : field.weights) {
            REQUIRE(weight >= 0);
            sum += weight;
        }
        REQUIRE(sum == Approx(1.0f).margin(1e-4f));
        REQUIRE(field.primary == biome);
        REQUIRE(field.weights[std::size_t(biome)] > 0.45f);
    }
}

TEST_CASE("The full biome catalog preserves identities and separates the underground domain") {
    REQUIRE(fits::kBiomeCount == 24);
    REQUIRE(fits::kSurfaceBiomes.size() == 23);
    REQUIRE(int(fits::BiomeId::Hollow) == 11);
    REQUIRE(int(fits::BiomeId::Mirrorlands) == 10);
    std::set<int> ids;
    std::set<std::string> names;
    for (const auto biome : fits::kSurfaceBiomes) {
        REQUIRE(biome != fits::BiomeId::Hollow);
        REQUIRE(ids.insert(int(biome)).second);
        const auto& definition = fits::biomeDefinition(biome);
        REQUIRE(definition.id == biome);
        REQUIRE(names.insert(definition.name).second);
        REQUIRE(definition.heightScale >= 0.15f);
        REQUIRE(definition.heightScale <= 1.5f);
        const auto field = fits::resolveBiomes(driversFor(biome));
        REQUIRE(field.weights[std::size_t(fits::BiomeId::Hollow)] == 0);
    }
}

TEST_CASE("Coastal marshes emerge continuously with available moisture") {
    auto drivers = driversFor(fits::BiomeId::Saltmarsh);
    float previous = 0;
    for (int i = 0; i <= 100; ++i) {
        drivers.moisture = i * 0.01f;
        const auto field = fits::resolveBiomes(drivers);
        const float marsh = field.weights[std::size_t(fits::BiomeId::Saltmarsh)];
        REQUIRE(marsh + 1e-6f >= previous);
        REQUIRE(marsh - previous < 0.05f);
        REQUIRE_FALSE(field.openWater);
        previous = marsh;
    }
    REQUIRE(previous > 0.8f);
}

TEST_CASE("Volcanic substrate can remain ashland in a cold climate and forest identity has no fixed altitude band") {
    auto volcanic = driversFor(fits::BiomeId::Ashlands);
    volcanic.temperature = 0.05f;
    volcanic.moisture = 0.25f;
    REQUIRE(fits::resolveBiomes(volcanic).primary == fits::BiomeId::Ashlands);
    auto forest = driversFor(fits::BiomeId::Elderwood);
    const auto low = fits::resolveBiomes(forest);
    forest.elevation = 2300;
    const auto high = fits::resolveBiomes(forest);
    REQUIRE(high.primary == fits::BiomeId::Elderwood);
    REQUIRE(high.weights == low.weights);
}

TEST_CASE("Biome vegetation profiles change canopy composition and height") {
    std::array<float, 7> even;
    even.fill(1.0f / 7.0f);
    auto vegetation = [&](fits::BiomeId biome) {
        fits::BiomeField field;
        field.weights[std::size_t(biome)] = 1;
        return fits::modulateVegetation(0.7, even, field, 0);
    };
    const auto taiga = vegetation(fits::BiomeId::Taiga);
    const auto scrub = vegetation(fits::BiomeId::Heathland);
    const auto rainforest = vegetation(fits::BiomeId::Rainforest);
    const auto desert = vegetation(fits::BiomeId::Dunes);
    REQUIRE(taiga.species[int(fits::TreeSpecies::Pine)] > 0.25f);
    REQUIRE(taiga.species[int(fits::TreeSpecies::Oak)] == 0);
    REQUIRE(scrub.species[int(fits::TreeSpecies::Bush)] == Approx(1));
    REQUIRE(rainforest.heightScale > taiga.heightScale);
    REQUIRE(scrub.heightScale < 0.3);
    REQUIRE(desert.forest < 0.01);
    REQUIRE(desert.grass < 0.03);
}

TEST_CASE("Biome survey validates dimensions and cancels without querying the planet") {
    const fits::PlanetConfig planet;
    REQUIRE_THROWS_AS(fits::surveyBiomes(planet, 7, 4), std::invalid_argument);
    std::stop_source stop;
    stop.request_stop();
    REQUIRE(fits::surveyBiomes(planet, 8, 4, stop.get_token()).primary.empty());
}

TEST_CASE("Uploaded ecological drivers reconstruct the same biome across mesh resolutions") {
    const fits::PlanetConfig planet;
    const auto tile = fits::tileAtDirection(glm::normalize(glm::dvec3(0.35, 0.2, 1.0)), 11);
    const auto coarse = fits::buildTerrainChunk(planet, {tile}, 4);
    const auto fine = fits::buildTerrainChunk(planet, {tile}, 8);
    for (int y = 0; y <= 4; ++y) for (int x = 0; x <= 4; ++x) {
        const auto& vertex = coarse.vertices[std::size_t(y * 5 + x)];
        const auto& other = fine.vertices[std::size_t(y * 2 * 9 + x * 2)];
        REQUIRE(vertex.biomeEnvironment == other.biomeEnvironment);
        fits::BiomeDrivers d;
        d.temperature = vertex.biomeEnvironment.x; d.moisture = vertex.biomeEnvironment.y;
        d.rugged = vertex.biomeEnvironment.z; d.shore = vertex.biomeEnvironment.w;
        d.elevation = vertex.elevation;
        d.spireProvince = vertex.geology.x; d.ashProvince = vertex.geology.y;
        d.redProvince = vertex.geology.z; d.mirrorProvince = vertex.geology.w;
        d.carbonate = vertex.bedrock.w; d.wetness = vertex.climate.w;
        const auto reconstructed = fits::resolveBiomes(d);
        REQUIRE(float(reconstructed.primary) == vertex.biomePrimary);
        REQUIRE(float(reconstructed.secondary) == vertex.biomeSecondary);
        REQUIRE(reconstructed.primaryShare == vertex.biomeShare);
    }
}

TEST_CASE("A dry province does not claim an existing mountain range") {
    auto drySummit = driversFor(fits::BiomeId::Spires);
    drySummit.elevation = 2300;
    drySummit.rugged = 0.84f;
    drySummit.spireProvince = 1;
    const auto field = fits::resolveBiomes(drySummit);
    REQUIRE(field.primary == fits::BiomeId::Highlands);
    REQUIRE(field.weights[std::size_t(fits::BiomeId::Spires)] < 0.08f);

}

TEST_CASE("Ocean and the hollow are separate from surface biomes") {
    fits::BiomeDrivers ocean;
    ocean.elevation = -120;
    ocean.shore = 0;
    const auto field = fits::resolveBiomes(ocean);
    REQUIRE(field.openWater);
    float sum = 0;
    for (float weight : field.weights) sum += weight;
    REQUIRE(sum == 0.0f);
    REQUIRE(fits::hollowDomain(0) == 0.0f);
    REQUIRE(fits::hollowDomain(12) > 0.0f);
    REQUIRE(fits::hollowDomain(40) == Approx(1.0f));
    REQUIRE(std::string(fits::biomeName(fits::BiomeId::Hollow)) == "The Hollow");
}

TEST_CASE("Vegetation follows biome compatibility and the authored valley keeps its forest") {
    std::array<float, 7> even{};
    even.fill(1.0f / 7.0f);
    fits::BiomeField spires;
    spires.weights[std::size_t(fits::BiomeId::Spires)] = 1;
    const auto desert = fits::modulateVegetation(0.8, even, spires, 0);
    REQUIRE(desert.forest < 0.05);
    REQUIRE(desert.grass < 0.1);
    REQUIRE(desert.species[std::size_t(fits::TreeSpecies::Oak)] == 0.0f);
    REQUIRE(desert.species[std::size_t(fits::TreeSpecies::Ash)] == 0.0f);
    REQUIRE(desert.species[std::size_t(fits::TreeSpecies::Bush)] == Approx(1.0f));

    const auto valley = fits::modulateVegetation(0.8, even, spires, 1);
    REQUIRE(valley.forest == Approx(0.8));
    REQUIRE(valley.grass == Approx(1.0));
    REQUIRE(valley.species[std::size_t(fits::TreeSpecies::Oak)] > 0.1f);

    fits::BiomeField elder;
    elder.weights[std::size_t(fits::BiomeId::Elderwood)] = 1;
    const auto woods = fits::modulateVegetation(0.7, even, elder, 0);
    REQUIRE(woods.forest == Approx(0.7));
    REQUIRE(woods.species[std::size_t(fits::TreeSpecies::Pine)] == 0.0f);
    REQUIRE(woods.species[std::size_t(fits::TreeSpecies::Oak)] > 0.2f);
}

TEST_CASE("Subsystem seeds keep geology, terrain shape, rocks and vegetation independent") {
    constexpr std::uint32_t world = 4550;
    std::set<std::uint32_t> seeds;
    const fits::WorldSubsystem systems[]{fits::WorldSubsystem::Climate, fits::WorldSubsystem::Geology, fits::WorldSubsystem::TerrainShape,
        fits::WorldSubsystem::Vegetation, fits::WorldSubsystem::Rocks, fits::WorldSubsystem::Materials, fits::WorldSubsystem::Atmosphere, fits::WorldSubsystem::Caves};
    for (const auto system : systems) {
        const auto seed = fits::subsystemSeed(world, system);
        REQUIRE(seeds.insert(seed).second);
        REQUIRE(fits::subsystemSeed(world, system) == seed);
    }
    const fits::TileId tileA{0, 4, 3, 9};
    const fits::TileId tileB{0, 4, 3, 10};
    REQUIRE(fits::subsystemSeed(world, tileA, fits::WorldSubsystem::Vegetation) != fits::subsystemSeed(world, tileB, fits::WorldSubsystem::Vegetation));
    REQUIRE(fits::subsystemSeed(world, tileA, fits::WorldSubsystem::Rocks) != fits::subsystemSeed(world, tileA, fits::WorldSubsystem::Vegetation));
}

TEST_CASE("World biomes blend continuously and leave high ranges standing") {
    const fits::PlanetConfig planet;
    const auto direction = glm::normalize(glm::dvec3(0.35, 0.2, 1.0));
    const double macro = fits::macroElevation(direction, planet);
    const auto first = fits::sampleBiomeField(direction, macro, planet);
    const auto again = fits::sampleBiomeField(direction, macro, planet);
    REQUIRE(first.weights == again.weights);
    const auto tangent = glm::normalize(glm::cross(direction, glm::dvec3(0, 1, 0)));
    const auto neighborDir = glm::normalize(direction + tangent * 0.0015);
    const auto neighbor = fits::sampleBiomeField(neighborDir, fits::macroElevation(neighborDir, planet), planet);
    if (!first.openWater && !neighbor.openWater) {
        float delta = 0;
        for (int i = 0; i < fits::kBiomeCount; ++i) delta += std::abs(first.weights[i] - neighbor.weights[i]);
        REQUIRE(delta < 0.45f);
    }

    int peaks = 0;
    std::set<fits::BiomeId> seen;
    for (int face = 0; face < 6; ++face) {
        for (int y = 0; y < 4; ++y) {
            for (int x = 0; x < 4; ++x) {
                const auto dir = fits::cubeDirection(face, -0.75 + x * 0.5, -0.75 + y * 0.5);
                const double height = fits::macroElevation(dir, planet);
                const auto field = fits::sampleBiomeField(dir, height, planet);
                if (!field.openWater) seen.insert(field.primary);
                if (height > 1700.0) {
                    REQUIRE(fits::terrainElevation(dir, planet) > height - 180.0);
                    ++peaks;
                }
            }
        }
    }
    REQUIRE(peaks > 0);
    REQUIRE(seen.size() >= 4);
}

TEST_CASE("Biome materials and tints are distinct") {
    const auto meadow = fits::evaluateTerrainMaterialWeights(180.0f, 0.02f, 0.55f, 0.7f, 0.1f, 0.0f);
    const auto ash = fits::evaluateTerrainMaterialWeights(180.0f, 0.02f, 0.55f, 0.7f, 0.1f, 0.0f, fits::BiomeId::Ashlands, 1.0f);
    const auto frost = fits::evaluateTerrainMaterialWeights(180.0f, 0.02f, 0.55f, 0.7f, 0.1f, 0.0f, fits::BiomeId::Frostlands, 1.0f);
    const auto sun = fits::evaluateTerrainMaterialWeights(180.0f, 0.02f, 0.55f, 0.7f, 0.1f, 0.0f, fits::BiomeId::Sunfields, 1.0f);
    REQUIRE(ash.weights[std::size_t(fits::TerrainSurfaceLayer::Rock)] > meadow.weights[std::size_t(fits::TerrainSurfaceLayer::Rock)]);
    REQUIRE(ash.weights[std::size_t(fits::TerrainSurfaceLayer::Grass)] < meadow.weights[std::size_t(fits::TerrainSurfaceLayer::Grass)]);
    REQUIRE(frost.weights[std::size_t(fits::TerrainSurfaceLayer::Snow)] == 0.0f);
    REQUIRE(sun.weights[std::size_t(fits::TerrainSurfaceLayer::Grass)] > meadow.weights[std::size_t(fits::TerrainSurfaceLayer::Grass)]);
    REQUIRE(fits::biomeAlbedoTint(fits::BiomeId::Ashlands).r < fits::biomeAlbedoTint(fits::BiomeId::Sunfields).r);
    REQUIRE(fits::biomeAlbedoTint(fits::BiomeId::Redlands).r > fits::biomeAlbedoTint(fits::BiomeId::Elderwood).r);
    REQUIRE(fits::biomeDefinition(fits::BiomeId::Elderwood).treeScale > fits::biomeDefinition(fits::BiomeId::Sunfields).treeScale);
    REQUIRE(fits::biomeDefinition(fits::BiomeId::Sunfields).grassScale > fits::biomeDefinition(fits::BiomeId::Elderwood).grassScale);
    REQUIRE((fits::biomeDefinition(fits::BiomeId::Spires).speciesMask & (1u << int(fits::TreeSpecies::Oak))) == 0);
    REQUIRE(fits::biomeDefinition(fits::BiomeId::Hollow).treeScale == 0.0f);
    std::set<std::uint32_t> salts;
    for (int id = 0; id < int(fits::BiomeId::Count); ++id) REQUIRE(salts.insert(fits::biomeDefinition(fits::BiomeId(id)).salt).second);
}
