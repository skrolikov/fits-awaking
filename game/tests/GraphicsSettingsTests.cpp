#include "world/GraphicsSettings.h"
#include "world/TerrainDensity.h"
#include <algorithm>
#include <catch2/catch_test_macros.hpp>

TEST_CASE("Texture tiers keep their numeric values in the scene uniform") {
    using fits::GraphicsTier;
    STATIC_REQUIRE(int(GraphicsTier::Low) == 0);
    STATIC_REQUIRE(int(GraphicsTier::Medium) == 1);
    STATIC_REQUIRE(int(GraphicsTier::High) == 2);
    STATIC_REQUIRE(int(GraphicsTier::Ultra) == 3);
    STATIC_REQUIRE(int(GraphicsTier::Cinematic) == 4);
}

TEST_CASE("High graphics keep the current terrain, foliage and shadow budget") {
    const fits::GraphicsSettings graphics;
    REQUIRE(graphics.uniform());
    REQUIRE(graphics.textures == fits::GraphicsTier::High);
    REQUIRE(graphics.anisotropy() == 8.0f);
    REQUIRE(graphics.terrainMipBias() == 0.0f);
    REQUIRE(graphics.grassMipBias() == -0.35f);
    REQUIRE(graphics.shadowMapSize() == 2048u);
    REQUIRE(graphics.shadowCascades() == 3);
    REQUIRE(graphics.filteredShadows());
    REQUIRE(graphics.foliageCastsShadows());
    REQUIRE(graphics.fogDensity() == 1.0f);
    REQUIRE(graphics.cloudDetail() == 1.0f);
    REQUIRE(graphics.waterSize() == 128);
    const auto lod = graphics.terrainLod();
    REQUIRE(lod.maxLevel == 14);
    REQUIRE(lod.segments == 32);
    REQUIRE(64 % lod.segments == 0);
    REQUIRE(lod.maxChunks == 384);
    const auto foliage = graphics.foliage();
    REQUIRE(foliage.treeRadius == 2800.0);
    REQUIRE(foliage.grassRadius == 500.0);
    REQUIRE(foliage.maxTrees == 36000);
    REQUIRE(foliage.maxGrass == 36000);
}

TEST_CASE("Low and medium graphics reduce cost without emptying the world") {
    fits::GraphicsSettings graphics;
    graphics.setAll(fits::GraphicsTier::Low);
    REQUIRE(graphics.uniform());
    REQUIRE(graphics.anisotropy() == 1.0f);
    REQUIRE(graphics.shadowMapSize() == 1024u);
    REQUIRE(graphics.shadowCascades() == 1);
    REQUIRE_FALSE(graphics.filteredShadows());
    REQUIRE_FALSE(graphics.foliageCastsShadows());
    REQUIRE(graphics.fogDensity() > 1.0f);
    REQUIRE(graphics.cloudDetail() == 0.0f);
    REQUIRE(graphics.waterSize() == 48);
    REQUIRE(graphics.terrainLod().maxLevel < 14);
    REQUIRE(graphics.terrainLod().maxChunks < 384);
    REQUIRE(graphics.foliage().treeRadius < 2800.0);
    REQUIRE(graphics.foliage().maxTrees > 0);
    REQUIRE(graphics.foliage().maxGrass > 0);

    graphics.setAll(fits::GraphicsTier::Medium);
    REQUIRE(graphics.shadowCascades() == 2);
    REQUIRE(graphics.shadowMapSize() == 2048u);
    REQUIRE(graphics.filteredShadows());
    REQUIRE(graphics.waterSize() == 80);
    REQUIRE(graphics.terrainLod().maxLevel == 12);
    REQUIRE(64 % graphics.terrainLod().segments == 0);
    REQUIRE(graphics.cloudDetail() > 0.0f);
    REQUIRE(graphics.cloudDetail() < 1.0f);
}

TEST_CASE("Ultra and Cinematic increase detail within bounded resource budgets") {
    fits::GraphicsSettings previous;
    for (const auto tier : {fits::GraphicsTier::Ultra, fits::GraphicsTier::Cinematic}) {
        CAPTURE(int(tier));
        fits::GraphicsSettings graphics;
        graphics.setAll(tier);
        REQUIRE(graphics.uniform());
        REQUIRE(graphics.textures == tier);
        REQUIRE(graphics.anisotropy() > previous.anisotropy());
        REQUIRE(graphics.anisotropy() <= 16.0f);
        REQUIRE(graphics.terrainMipBias() < previous.terrainMipBias());
        REQUIRE(graphics.terrainMipBias() >= -0.5f);
        REQUIRE(graphics.grassMipBias() < previous.grassMipBias());
        REQUIRE(graphics.grassMipBias() >= -0.65f);

        REQUIRE(graphics.shadowCascades() == 3);
        REQUIRE(graphics.filteredShadows());
        REQUIRE(graphics.foliageCastsShadows());
        REQUIRE(graphics.shadowMapSize() > previous.shadowMapSize());
        REQUIRE(graphics.shadowMapSize() <= 2560u);
        const auto radii = graphics.shadowRadii();
        const auto previousRadii = previous.shadowRadii();
        for (std::size_t i = 0; i < radii.size(); ++i) {
            REQUIRE(radii[i] > previousRadii[i]);
            REQUIRE(radii[i] / graphics.shadowMapSize() < previousRadii[i] / previous.shadowMapSize());
        }

        const auto foliage = graphics.foliage();
        REQUIRE(foliage.treeRadius <= 3000.0);
        REQUIRE(foliage.grassRadius <= 520.0);
        REQUIRE(foliage.maxTrees > previous.foliage().maxTrees);
        REQUIRE(foliage.maxTrees <= 44000);
        REQUIRE(foliage.maxGrass > previous.foliage().maxGrass);
        REQUIRE(foliage.maxGrass <= 44000);
        REQUIRE(graphics.waterSize() > previous.waterSize());
        REQUIRE(graphics.waterSize() <= 144);
        REQUIRE(graphics.cloudDetail() > previous.cloudDetail());
        REQUIRE(graphics.fogDensity() < previous.fogDensity());
        REQUIRE(graphics.fogDensity() > 0.0f);
        previous = graphics;
    }
}

TEST_CASE("Upper terrain presets reuse High grids and preserve the cave tile") {
    const fits::PlanetConfig planet;
    const fits::TerrainDensity field(planet);
    auto previous = fits::GraphicsSettings{}.terrainLod();
    for (const auto tier : {fits::GraphicsTier::Ultra, fits::GraphicsTier::Cinematic}) {
        CAPTURE(int(tier));
        fits::GraphicsSettings graphics;
        graphics.terrain = tier;
        const auto lod = graphics.terrainLod();
        REQUIRE(lod.segments == previous.segments);
        REQUIRE(lod.maxLevel > previous.maxLevel);
        REQUIRE(lod.maxChunks > previous.maxChunks);
        REQUIRE(lod.maxChunks <= 480);
        const auto selected = fits::selectTerrain(planet, field.passage()[2], lod);
        REQUIRE(selected.size() <= lod.maxChunks);
        REQUIRE(std::count_if(selected.begin(), selected.end(), [](const auto& key) { return key.volume; }) == 1);
        REQUIRE(std::any_of(selected.begin(), selected.end(), [&](const auto& key) {
            return key.volume && key.tile == field.site().tile && key.segments == lod.segments;
        }));
        previous = lod;
    }
}

TEST_CASE("A single changed category leaves the preset mixed") {
    fits::GraphicsSettings graphics;
    graphics.textures = fits::GraphicsTier::Low;
    REQUIRE_FALSE(graphics.uniform());
    REQUIRE(graphics.shadows == fits::GraphicsTier::High);
    REQUIRE(graphics.anisotropy() == 1.0f);
    REQUIRE(graphics.shadowMapSize() == 2048u);
}
