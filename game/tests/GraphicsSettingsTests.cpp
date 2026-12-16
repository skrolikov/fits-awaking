#include "world/GraphicsSettings.h"
#include <catch2/catch_test_macros.hpp>

TEST_CASE("High graphics keep the current terrain, foliage and shadow budget") {
    const fits::GraphicsSettings graphics;
    REQUIRE(graphics.uniform());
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

TEST_CASE("A single changed category leaves the preset mixed") {
    fits::GraphicsSettings graphics;
    graphics.textures = fits::GraphicsTier::Low;
    REQUIRE_FALSE(graphics.uniform());
    REQUIRE(graphics.shadows == fits::GraphicsTier::High);
    REQUIRE(graphics.anisotropy() == 1.0f);
    REQUIRE(graphics.shadowMapSize() == 2048u);
}
