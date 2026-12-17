#include "world/TerrainMaterial.h"
#include <SDL3/SDL.h>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <algorithm>
#include <array>
#include <cmath>
#include <string_view>

TEST_CASE("Terrain auto-material weights normalize and respond to slope, beach, forest and snow") {
    const auto meadow = fits::evaluateTerrainMaterialWeights(180.0f, 0.02f, 0.75f, 0.65f, 0.15f, 0.0f);
    const auto cliff = fits::evaluateTerrainMaterialWeights(900.0f, 0.65f, 0.40f, 0.45f, 0.10f, 0.0f);
    const auto beach = fits::evaluateTerrainMaterialWeights(4.0f, 0.03f, 0.50f, 0.60f, 0.0f, 0.0f);
    const auto alpine = fits::evaluateTerrainMaterialWeights(4600.0f, 0.08f, 0.50f, -0.30f, 0.0f, 0.0f);

    float sum = 0.0f;
    for (float w : meadow.weights) sum += w;
    REQUIRE(sum == Catch::Approx(1.0f).margin(1e-4f));
    REQUIRE(meadow.weights[std::size_t(fits::TerrainSurfaceLayer::Grass)] > 0.35f);
    REQUIRE(cliff.weights[std::size_t(fits::TerrainSurfaceLayer::Rock)] > 0.85f);
    REQUIRE(beach.weights[std::size_t(fits::TerrainSurfaceLayer::Gravel)] > 0.50f);
    REQUIRE(alpine.weights[std::size_t(fits::TerrainSurfaceLayer::Snow)] > 0.75f);
}

TEST_CASE("Terrain material pack loads the biome PBR array and full mip chain") {
    const char* base = SDL_GetBasePath();
    REQUIRE(base != nullptr);
    const auto pack = std::filesystem::path(base) / "assets" / "terrain" / "terrain.pack";
    if (!std::filesystem::exists(pack)) SKIP("terrain.pack is gitignored and is not in this checkout");
    fits::TerrainMaterialLibrary lib;
    lib.load(pack);
    REQUIRE(lib.loaded());
    REQUIRE(lib.layerMipBytes() == 1398100u);
    REQUIRE(lib.albedoRoughness().size() == std::size_t(fits::TerrainMaterialLibrary::kLayers) * 1398100u);
    REQUIRE(lib.normalHeightAo().size() == std::size_t(fits::TerrainMaterialLibrary::kLayers) * 1398100u);
}

TEST_CASE("Terrain palettes reserve snow textures for the snow role") {
    for (int biome = 0; biome < int(fits::BiomeId::Count); ++biome) {
        const auto& palette = fits::terrainMaterialPalette(fits::BiomeId(biome));
        for (std::size_t role = 0; role < palette.size(); ++role) {
            REQUIRE(palette[role] < fits::TerrainMaterialLibrary::kLayers);
            const auto& material = fits::terrainMaterialDescriptor(palette[role]);
            REQUIRE(material.role == fits::TerrainSurfaceLayer(role));
            REQUIRE(material.tileMeters > 0.0f);
            REQUIRE(material.reliefMeters > 0.0f);
            REQUIRE(material.reliefMeters < material.tileMeters);
            REQUIRE_FALSE(std::string_view(material.path).empty());
        }
    }
    const auto& frost = fits::terrainMaterialPalette(fits::BiomeId::Frostlands);
    for (std::size_t role = 0; role < 5; ++role)
        REQUIRE(fits::terrainMaterialDescriptor(frost[role]).role != fits::TerrainSurfaceLayer::Snow);
    constexpr std::array<std::uint32_t, fits::TerrainMaterialLibrary::kLayers> ids{
#define FITS_MATERIAL(id, path, tile, relief, directional, role) id,
#include "world/TerrainMaterials.inc"
#undef FITS_MATERIAL
    };
    for (std::size_t i = 0; i < ids.size(); ++i) REQUIRE(ids[i] == i);
}

namespace {

fits::SurfaceCoverInput coverInput() {
    fits::SurfaceCoverInput input{};
    input.slope = 0.02f;
    input.moisture = 0.55f;
    input.temperature = 0.7f;
    input.soilDepth = 0.03f;
    input.rockHeight = 0.85f;
    input.groundHeight = 0.5f;
    input.rockRelief = 0.35f;
    input.groundRelief = 0.04f;
    input.vegetation = 0.6f;
    input.shelter = 0.5f;
    return input;
}

}

TEST_CASE("Loose cover fills rock hollows before burying its protruding tips") {
    auto input = coverInput();
    input.rockHeight = 0.2f;
    const auto hollow = fits::evaluateSurfaceCover(input);
    input.rockHeight = 0.85f;
    const auto tip = fits::evaluateSurfaceCover(input);
    REQUIRE(hollow.rock < 0.01f);
    REQUIRE(tip.rock > 0.99f);
    float previousRock = tip.rock;
    for (int i = 0; i <= 20; ++i) {
        input.soilDepth = 0.03f + i * 0.02f;
        const auto covered = fits::evaluateSurfaceCover(input);
        REQUIRE(covered.rock <= previousRock + 1e-6f);
        previousRock = covered.rock;
    }
    REQUIRE(previousRock < 0.01f);
}

TEST_CASE("Material exposure responds to retained sediment stripping and slope") {
    auto input = coverInput();
    const float thin = fits::surfaceSoilDepth(0.02f, 0.2f, 0.55f, 0, 0, 0);
    const float deposited = fits::surfaceSoilDepth(0.02f, 0.2f, 0.55f, 0.8f, 0, 0);
    const float stripped = fits::surfaceSoilDepth(0.02f, 0.2f, 0.55f, 0, 4, 0);
    REQUIRE(deposited > thin);
    REQUIRE(stripped < thin);
    REQUIRE(fits::surfaceSoilDepth(0.5f, 0.2f, 0.55f, 0.8f, 0, 0) == 0.0f);
    input.soilDepth = thin;
    const auto exposed = fits::evaluateSurfaceCover(input);
    input.soilDepth = deposited;
    REQUIRE(fits::evaluateSurfaceCover(input).rock < exposed.rock);
    input.slope = 0.5f;
    input.soilDepth = 0;
    REQUIRE(fits::evaluateSurfaceCover(input).rock > 0.99f);
}

TEST_CASE("Loose sediment remains on receiving ground instead of coating steep rock walls") {
    auto input = coverInput();
    input.rockHeight = input.groundHeight = 0.5f;
    input.talus = 1;
    input.sediment = 1;
    input.slope = 0.02f;
    input.soilDepth = fits::surfaceRegolithDepth(fits::surfaceSoilDepth(input.slope, 0.7f, input.moisture, 1, 0, 0),
        input.slope, 0.8f, 1);
    const auto floor = fits::evaluateSurfaceCover(input);
    REQUIRE(floor.rock < 0.01f);
    REQUIRE(floor.gravel > 0.25f);
    for (float slope : {0.30f, 0.45f, 0.70f}) {
        input.slope = slope;
        input.soilDepth = fits::surfaceRegolithDepth(fits::surfaceSoilDepth(slope, 0.7f, input.moisture, 1, 0, 0), slope, 0.8f, 1);
        const auto wall = fits::evaluateSurfaceCover(input);
        REQUIRE(wall.rock > 0.99f);
        REQUIRE(wall.gravel < 0.01f);
    }
}

TEST_CASE("Sparse vegetation requires soil and moisture while snow is an independent cover") {
    auto input = coverInput();
    input.soilDepth = 0.4f;
    input.rockHeight = 0.5f;
    const auto meadow = fits::evaluateSurfaceCover(input);
    REQUIRE(meadow.grass > 0.1f);
    REQUIRE(meadow.soil > 0.1f);
    input.moisture = 0;
    REQUIRE(fits::evaluateSurfaceCover(input).grass == 0.0f);
    input.moisture = 1;
    input.shelter = 1;
    REQUIRE(fits::evaluateSurfaceCover(input).moss > meadow.moss);
    input.snow = 1;
    REQUIRE(fits::evaluateSurfaceCover(input).snow == 1.0f);
    input.cavity = 1;
    const auto cave = fits::evaluateSurfaceCover(input);
    REQUIRE(cave.rock == 1.0f);
    REQUIRE(cave.snow == 0.0f);
}

TEST_CASE("Shared CPU and shader surface model conserves coverage over extreme inputs") {
    for (float slope : {0.0f, 0.05f, 0.25f, 0.8f}) {
        for (float soil : {0.0f, 0.03f, 0.15f, 0.8f}) {
            for (float moisture : {0.0f, 0.5f, 1.0f}) {
                for (float rockHeight : {0.0f, 0.5f, 1.0f}) {
                    for (float snow : {0.0f, 0.4f, 1.0f}) {
                        for (float cavity : {0.0f, 0.7f, 1.0f}) {
                            auto input = coverInput();
                            input.slope = slope; input.soilDepth = soil; input.moisture = moisture;
                            input.rockHeight = rockHeight; input.snow = snow; input.cavity = cavity;
                            const auto cover = fits::evaluateSurfaceCover(input);
                            const std::array weights{cover.grass, cover.moss, cover.soil, cover.gravel, cover.rock, cover.snow};
                            float sum = 0;
                            for (const auto weight : weights) {
                                REQUIRE(std::isfinite(weight));
                                REQUIRE(weight >= 0.0f);
                                REQUIRE(weight <= 1.0f);
                                sum += weight;
                            }
                            REQUIRE(sum == Catch::Approx(1.0f).margin(1e-6f));
                        }
                    }
                }
            }
        }
    }
}

TEST_CASE("Surface filtering softens unresolved cover edges without burying bare rock") {
    auto input = coverInput();
    input.soilDepth = 0.02f;
    input.rockHeight = 0.85f;
    const auto sharp = fits::evaluateSurfaceCover(input);
    input.filterWidth = 0.2f;
    const auto filtered = fits::evaluateSurfaceCover(input);
    REQUIRE(filtered.rock < sharp.rock);
    REQUIRE(filtered.rock > 0.0f);
    REQUIRE(filtered.grass + filtered.moss + filtered.soil + filtered.gravel + filtered.rock + filtered.snow
        == Catch::Approx(1.0f).margin(1e-6f));
    input.soilDepth = 0.0f;
    REQUIRE(fits::evaluateSurfaceCover(input).rock == 1.0f);
    input.cavity = 1.0f;
    input.snow = 1.0f;
    REQUIRE(fits::evaluateSurfaceCover(input).rock == 1.0f);
}

TEST_CASE("Moderately moist fertile ground retains vegetation instead of multiplying every limitation") {
    auto input = coverInput();
    input.soilDepth = 0.4f;
    input.rockHeight = 0.5f;
    input.moisture = 0.4f;
    input.temperature = 0.3f;
    input.vegetation = 0.9f;
    const auto living = fits::evaluateSurfaceCover(input);
    REQUIRE(living.grass + living.moss > 0.55f);
    input.moisture = 0.0f;
    const auto desert = fits::evaluateSurfaceCover(input);
    REQUIRE(desert.grass + desert.moss == 0.0f);
    input.moisture = 0.4f;
    input.vegetation = 0.0f;
    const auto barren = fits::evaluateSurfaceCover(input);
    REQUIRE(barren.grass + barren.moss == 0.0f);
}

TEST_CASE("A changing secondary terrain palette fades out at the third candidate") {
    REQUIRE(fits::surfacePaletteShare(0.6f, 0.6f, 0.1f) == Catch::Approx(0.5f));
    REQUIRE(fits::surfacePaletteShare(0.8f, 0.4f, 0.4f) == 1.0f);
    REQUIRE(fits::surfacePaletteShare(0.8f, 0.4001f, 0.4f) > 0.999f);
    REQUIRE(fits::surfacePaletteShare(0.0f, 0.0f, 0.0f) == 1.0f);
}
