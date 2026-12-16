#include "world/TerrainMaterial.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <stdexcept>

namespace fits {
namespace {

struct TerrainPackHeader {
    char magic[8];
    std::uint32_t version;
    std::uint32_t layers;
    std::uint32_t baseSize;
    std::uint32_t mipLevels;
    std::uint32_t mipByteSize;
    std::uint32_t reserved[9];
};
static_assert(sizeof(TerrainPackHeader) == 64);

constexpr std::array<TerrainMaterialDescriptor, TerrainMaterialLibrary::kLayers> kMaterials{{
#define FITS_MATERIAL(id, path, tile, relief, directional, role) {path, float(tile), float(relief), bool(directional), TerrainSurfaceLayer(role)},
#include "world/TerrainMaterials.inc"
#undef FITS_MATERIAL
}};

constexpr std::array<std::array<std::uint32_t, 6>, std::size_t(BiomeId::Count)> kPalettes{{
#define FITS_PALETTE(id, grass, moss, soil, gravel, rock, snow) {grass, moss, soil, gravel, rock, snow},
#include "world/TerrainPalettes.inc"
#undef FITS_PALETTE
}};

}

void TerrainMaterialLibrary::load(const std::filesystem::path& packPath) {
    std::ifstream file(packPath, std::ios::binary);
    if (!file) throw std::runtime_error("Terrain pack not found: " + packPath.string());
    TerrainPackHeader header{};
    file.read(reinterpret_cast<char*>(&header), sizeof(header));
    if (!file || std::strncmp(header.magic, "FITSTERR", 8) != 0 || header.version != 2)
        throw std::runtime_error("Invalid terrain pack header");
    if (header.layers != kLayers || header.baseSize != kBaseSize || header.mipLevels != kMipLevels || header.mipByteSize == 0)
        throw std::runtime_error("Unexpected terrain pack layout");

    layerMipBytes_ = header.mipByteSize;
    const std::size_t totalBytes = std::size_t(kLayers) * layerMipBytes_;
    albedoRoughness_.resize(totalBytes);
    normalHeightAo_.resize(totalBytes);
    file.read(reinterpret_cast<char*>(albedoRoughness_.data()), totalBytes);
    file.read(reinterpret_cast<char*>(normalHeightAo_.data()), totalBytes);
    if (!file) throw std::runtime_error("Truncated terrain pack payload");
}

const TerrainMaterialDescriptor& terrainMaterialDescriptor(std::uint32_t layer) {
    return kMaterials.at(layer);
}

const std::array<std::uint32_t, 6>& terrainMaterialPalette(BiomeId biome) {
    return kPalettes.at(std::size_t(biome));
}

TerrainMaterialWeights evaluateTerrainMaterialWeights(
    float elevation, float slope, float moisture, float temperature, float forestDensity, float cavity,
    BiomeId biome, float biomeStrength) {
    const float strength = std::clamp(biomeStrength, 0.0f, 1.0f);
    const float volcanic = biome == BiomeId::Ashlands ? strength : 0.0f;
    const auto& definition = biomeDefinition(biome);
    SurfaceCoverInput input{};
    input.slope = slope;
    input.moisture = moisture;
    input.temperature = temperature;
    input.soilDepth = surfaceSoilDepth(slope, 0.7f, moisture, 0.0f, 0.0f, volcanic) * std::lerp(1.0f, definition.soilScale, strength);
    input.rockHeight = 0.65f;
    input.groundHeight = 0.5f;
    input.rockRelief = 0.35f;
    input.groundRelief = 0.04f;
    input.vegetation = (0.85f + (biome == BiomeId::Sunfields ? strength * 0.15f : 0.0f))
        * (1.0f - volcanic * 0.9f) * std::lerp(1.0f, definition.vegetationScale, strength);
    input.shelter = std::clamp(0.2f + forestDensity * 0.8f, 0.0f, 1.0f);
    input.shore = 1.0f - surfaceSmooth(4.0f, 35.0f, elevation);
    input.snow = std::max(surfaceSmooth(0.18f, -0.15f, temperature), surfaceSmooth(2600.0f, 4200.0f, elevation))
        * (1.0f - surfaceSmooth(0.28f, 0.58f, slope));
    input.cavity = cavity;
    const auto result = evaluateSurfaceCover(input);
    return {{result.grass, result.moss, result.soil, result.gravel, result.rock, result.snow}};
}

}
