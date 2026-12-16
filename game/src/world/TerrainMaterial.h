#pragma once

#include "world/Biome.h"
#include <glm/glm.hpp>
#include <array>
#include <cstdint>
#include <filesystem>
#include <vector>

namespace fits {

#define FITS_SURFACE_INLINE inline
#include "world/TerrainSurfaceModel.inc"
#undef FITS_SURFACE_INLINE

enum class TerrainSurfaceLayer : std::uint32_t {
    Grass = 0,
    Moss = 1,
    Soil = 2,
    Gravel = 3,
    Rock = 4,
    Snow = 5,
    Count = 6,
};

struct TerrainMaterialWeights {
    std::array<float, 6> weights{};
};

struct TerrainMaterialDescriptor {
    const char* path;
    float tileMeters;
    float reliefMeters;
    bool directional;
    TerrainSurfaceLayer role;
};

const TerrainMaterialDescriptor& terrainMaterialDescriptor(std::uint32_t layer);
const std::array<std::uint32_t, 6>& terrainMaterialPalette(BiomeId biome);

class TerrainMaterialLibrary {
public:
    static constexpr std::uint32_t kLayers = 43;
    static constexpr std::uint32_t kBaseSize = 512;
    static constexpr std::uint32_t kMipLevels = 10;

    void load(const std::filesystem::path& packPath);
    bool loaded() const { return !albedoRoughness_.empty() && !normalHeightAo_.empty(); }
    std::uint32_t layerMipBytes() const { return layerMipBytes_; }
    const std::vector<std::uint8_t>& albedoRoughness() const { return albedoRoughness_; }
    const std::vector<std::uint8_t>& normalHeightAo() const { return normalHeightAo_; }

private:
    std::uint32_t layerMipBytes_ = 0;
    std::vector<std::uint8_t> albedoRoughness_;
    std::vector<std::uint8_t> normalHeightAo_;
};

TerrainMaterialWeights evaluateTerrainMaterialWeights(
    float elevation,
    float slope,
    float moisture,
    float temperature,
    float forestDensity,
    float cavity,
    BiomeId biome = BiomeId::Sunfields,
    float biomeStrength = 0.0f);

}
