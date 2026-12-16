#pragma once

#include "world/Planet.h"
#include "world/WorldSeed.h"
#include <array>
#include <cstdint>

namespace fits {

inline constexpr int kSurfaceBiomeCount = 23;
inline constexpr int kBiomeCount = 24;

enum class BiomeId : std::uint8_t {
#define FITS_BIOME(id, tag, name, t, tw, m, mw, e, ew, r, rw, trees, grass, height, species, salt, soil, green) tag = id,
#define FITS_BIOME_TINT(id, r, g, b, mr, mg, mb)
#define FITS_BIOME_PALETTE(id, grass, moss, soil, gravel, rock, snow)
#include "world/BiomeCatalog.inc"
#undef FITS_BIOME
#undef FITS_BIOME_TINT
#undef FITS_BIOME_PALETTE
    Count = kBiomeCount,
};

inline constexpr auto kSurfaceBiomes = [] {
    std::array<BiomeId, kSurfaceBiomeCount> ids{};
    int next = 0;
    for (int i = 0; i < kBiomeCount; ++i) if (i != int(BiomeId::Hollow)) ids[std::size_t(next++)] = BiomeId(i);
    return ids;
}();

struct BiomeDefinition {
    BiomeId id = BiomeId::Sunfields;
    const char* name = "";
    float temperature = 0.5f;
    float temperatureWidth = 0.4f;
    float moisture = 0.5f;
    float moistureWidth = 0.4f;
    float elevation = 200.0f;
    float elevationWidth = 400.0f;
    float rugged = 0.3f;
    float ruggedWidth = 0.4f;
    float treeScale = 0;
    float grassScale = 0;
    std::uint8_t speciesMask = 0;
    std::uint32_t salt = 1;
    float heightScale = 1;
    float soilScale = 1;
    float vegetationScale = 1;
};

#define FITS_BIOME_INLINE inline
#define FITS_BIOME_DEFAULT(value) = value
#define FITS_BIOME_OUT
#include "world/BiomeModel.inc"
#undef FITS_BIOME_INLINE
#undef FITS_BIOME_DEFAULT
#undef FITS_BIOME_OUT

struct BiomeField {
    std::array<float, kBiomeCount> weights{};
    float temperature = 0;
    float moisture = 0;
    float rugged = 0;
    float shore = 0;
    float volcanism = 0;
    BiomeId primary = BiomeId::Sunfields;
    BiomeId secondary = BiomeId::Sunfields;
    float primaryShare = 1;
    bool openWater = false;
};

struct VegetationProfile {
    double forest = 0;
    double grass = 0;
    double heightScale = 1;
    double soilScale = 1;
    std::array<float, 7> species{};
};

const BiomeDefinition& biomeDefinition(BiomeId id);
const char* biomeName(BiomeId id);
glm::vec3 biomeAlbedoTint(BiomeId id);
glm::vec3 biomeMapColor(BiomeId id);

BiomeDrivers sampleBiomeDrivers(glm::dvec3 direction, double macroElevation, const PlanetConfig& config);
BiomeField resolveBiomes(const BiomeDrivers& drivers);
BiomeField sampleBiomeField(glm::dvec3 direction, double macroElevation, const PlanetConfig& config, float waterInfluence = 0.0f);

float hollowDomain(double depthBelowSurface);
VegetationProfile modulateVegetation(double baseForest, const std::array<float, 7>& baseSpecies, const BiomeField& field, float authoredValley);

}
