#include "world/Foliage.h"
#include "world/Climate.h"
#include "world/GrassLibrary.h"
#include "world/TreeLibrary.h"
#include "world/TerrainStreaming.h"
#include "world/TerrainDensity.h"
#include "world/Forest.h"
#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include <filesystem>
#include <map>
#include <set>

TEST_CASE("Foliage fills habitable terrain within explicit tree and grass budgets") {
    const fits::PlanetConfig planet;
    const auto site = fits::makeCaveSite(planet);
    const auto camera = site.surfacePoint({350, 2, 100}, planet);
    fits::TerrainCache cache(planet, {});
    const auto ground = cache.build(camera, 0);
    fits::FoliageSettings settings;
    settings.treeRadius = 200;
    settings.grassRadius = 40;
    settings.maxTrees = 500;
    settings.maxGrass = 2000;
    const auto first = fits::buildFoliage(planet, camera, ground->chunks, settings);
    REQUIRE(first->trees > 20);
    REQUIRE(first->grass > 20);
    REQUIRE(first->trees <= settings.maxTrees);
    REQUIRE(first->understory > 0);
    REQUIRE(first->understory < first->trees);
    REQUIRE(first->grass <= settings.maxGrass);
    REQUIRE(first->instances.size() == first->trees + first->grass);
    REQUIRE(first->ids.size() == first->instances.size());
    REQUIRE(std::set<std::uint64_t>(first->ids.begin(), first->ids.end()).size() == first->ids.size());
    for (const auto& batch : first->batches) {
        REQUIRE(batch.first + batch.count <= first->instances.size());
        REQUIRE(batch.species < (batch.grass ? fits::GrassLibrary::kSpecies : fits::TreeLibrary::kSpecies));
        REQUIRE(batch.variant < (batch.grass ? fits::GrassLibrary::kVariants : fits::TreeLibrary::kVariants));
    }
    const auto second = fits::buildFoliage(planet, camera, ground->chunks, settings);
    REQUIRE(second->ids == first->ids);
    for (std::size_t i = 0; i < first->instances.size(); ++i) {
        REQUIRE(first->instances[i].positionScale == second->instances[i].positionScale);
        REQUIRE(first->instances[i].params == second->instances[i].params);
        REQUIRE(glm::length(glm::vec3(first->instances[i].orientation)) == Catch::Approx(1.0f));
    }
    const auto moved = fits::buildFoliage(planet, camera + site.right, ground->chunks, settings);
    std::map<std::uint64_t, glm::dvec3> original;
    for (std::size_t i = 0; i < first->ids.size(); ++i)
        original.emplace(first->ids[i], first->origin + glm::dvec3(first->instances[i].positionScale));
    std::size_t shared = 0;
    for (std::size_t i = 0; i < moved->ids.size(); ++i) {
        if (const auto found = original.find(moved->ids[i]); found != original.end()) {
            REQUIRE(glm::length(found->second - moved->origin - glm::dvec3(moved->instances[i].positionScale)) < 0.001);
            ++shared;
        }
    }
    REQUIRE(shared > 50);
    const auto raised = fits::buildFoliage(planet, camera + glm::normalize(camera) * 300.0, ground->chunks, settings);
    std::size_t sharedTrees = 0;
    for (std::size_t i = 0; i < raised->ids.size(); ++i) {
        if (raised->instances[i].params.w > 0.5f) continue;
        if (const auto found = original.find(raised->ids[i]); found != original.end()) {
            REQUIRE(glm::length(found->second - raised->origin - glm::dvec3(raised->instances[i].positionScale)) < 0.001);
            ++sharedTrees;
        }
    }
    REQUIRE(sharedTrees >= first->trees * 0.95);
    const auto orbit = fits::buildFoliage(planet, site.up * planet.radius * 3.0, ground->chunks, settings);
    REQUIRE(orbit->instances.empty());
    std::stop_source stop;
    stop.request_stop();
    REQUIRE_FALSE(fits::buildFoliage(planet, camera, ground->chunks, settings, stop.get_token()));

    const fits::TerrainDensity density(planet);
    const auto caveCam = site.surfacePoint({-36, 4.5, 12}, planet);
    const auto caveGround = cache.build(caveCam, 1);
    fits::FoliageSettings caveSettings;
    caveSettings.treeRadius = 150;
    caveSettings.grassRadius = 115;
    const auto nearCave = fits::buildFoliage(planet, caveCam, caveGround->chunks, caveSettings);
    double maxGrassDist = 0.0;
    for (const auto& inst : nearCave->instances) {
        const glm::dvec3 worldPos = nearCave->origin + glm::dvec3(inst.positionScale);
        const glm::dvec3 up = glm::normalize(glm::dvec3(inst.orientation));
        REQUIRE(density.applyCaves(worldPos - up * 0.2, 0.25) > 0.0);
        if (inst.params.w > 0.5f) {
            maxGrassDist = std::max(maxGrassDist, glm::length(worldPos - caveCam));
        }
    }
    REQUIRE(maxGrassDist >= 95.0);
}

TEST_CASE("Forest stands retain clearings and continuous habitat transitions") {
    const auto grove = fits::forestPattern(0.4f, -0.3f, 0.3f);
    const auto clearing = fits::forestPattern(0.4f, 0.8f, 0.3f);
    REQUIRE(grove.canopy > 0.9f);
    REQUIRE(clearing.canopy < 0.2f);
    REQUIRE(grove.understory > clearing.understory);
    REQUIRE(grove.litter > clearing.litter);
    const auto a = fits::forestPattern(0.01f, 0.22f, 0.13f);
    const auto b = fits::forestPattern(0.0101f, 0.2201f, 0.1301f);
    REQUIRE(std::abs(a.canopy - b.canopy) < 0.001f);
    REQUIRE(std::abs(a.understory - b.understory) < 0.001f);
    const fits::PlanetConfig planet;
    const auto point = glm::normalize(glm::dvec3(0.2, 0.3, 1.0)) * planet.radius;
    const auto first = fits::sampleForestPattern(point, planet);
    REQUIRE(first.canopy == fits::sampleForestPattern(point, planet).canopy);
    REQUIRE(first.canopy >= 0.0f);
    REQUIRE(first.canopy <= 1.0f);
}

TEST_CASE("Climate forest density stays in range and prefers coherent species") {
    const fits::PlanetConfig planet;
    const auto site = fits::makeCaveSite(planet);
    const double elevation = fits::terrainElevation(site.up, planet);
    const double slope = 1.0 - std::max(0.0, glm::dot(fits::surfaceNormal(site.up, planet), site.up));
    const auto climate = fits::sampleClimate(site.up, elevation, slope, planet);
    REQUIRE(climate.forestDensity >= 0);
    REQUIRE(climate.forestDensity <= 1);
    float sum = 0;
    for (float weight : climate.speciesWeights) {
        REQUIRE(weight >= 0);
        sum += weight;
    }
    REQUIRE(sum == Catch::Approx(1.0f).margin(0.001f));
    REQUIRE(fits::forestCoverage(site.up, planet) == Catch::Approx(float(climate.forestDensity)).margin(0.05f));
    REQUIRE(fits::pickTreeLod(800) == 0);
    REQUIRE(fits::pickTreeLod(400) == 1);
    REQUIRE(fits::pickTreeLod(150) == 2);
    REQUIRE(fits::pickTreeLod(50) == 3);
    REQUIRE(fits::pickTreeLod(20) == 4);
    REQUIRE(fits::pickTreeLod(3) == 5);
    REQUIRE(fits::pickTreeLod(1) == 6);
}

TEST_CASE("Tree pack loads species variants and LODs") {
    fits::TreeLibrary library;
    auto path = std::filesystem::current_path() / "bin" / "assets" / "trees" / "trees.pack";
    if (!std::filesystem::exists(path)) path = std::filesystem::current_path() / "assets" / "trees" / "trees.pack";
    if (!std::filesystem::exists(path)) SKIP("trees.pack is not available in the test working directory");
    library.load(path);
    library.buildImpostors();
    REQUIRE(library.loaded());
    REQUIRE(library.impostorAlbedo().size() == std::size_t(fits::TreeLibrary::kSpecies * fits::TreeLibrary::kVariants)
        * fits::TreeLibrary::kImpostorMipBytes);
    REQUIRE(library.impostorNormals().size() == library.impostorAlbedo().size());
    REQUIRE(library.vertices().size() > 1000);
    for (int species = 0; species < fits::TreeLibrary::kSpecies; ++species) {
        REQUIRE(library.bark(species).width > 0);
        REQUIRE(library.leaf(species).height > 0);
        for (int variant = 0; variant < fits::TreeLibrary::kVariants; ++variant) {
            const auto offset = std::size_t(species * fits::TreeLibrary::kVariants + variant) * fits::TreeLibrary::kImpostorMipBytes;
            int covered = 0;
            for (int pixel = 0; pixel < fits::TreeLibrary::kImpostorSize * fits::TreeLibrary::kImpostorSize; ++pixel)
                covered += library.impostorAlbedo()[offset + std::size_t(pixel) * 4 + 3] > 127 ? 1 : 0;
            REQUIRE(covered > fits::TreeLibrary::kImpostorSize);
            REQUIRE(covered < fits::TreeLibrary::kImpostorSize * fits::TreeLibrary::kImpostorSize * 0.95);
            REQUIRE(library.mesh(species, variant, 4).indexCount == 6);
            for (int lod = 0; lod < fits::TreeLibrary::kLods; ++lod) {
                const auto& mesh = library.mesh(species, variant, lod);
                REQUIRE(mesh.vertexCount > 0);
                REQUIRE(mesh.indexCount >= 3);
            }
        }
    }
}
