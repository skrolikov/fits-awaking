#include "world/Biome.h"
#include "world/Geology.h"
#include "world/ClimateField.h"
#include <algorithm>
#include <cmath>

namespace fits {
namespace {

constexpr std::array<BiomeDefinition, kBiomeCount> kBiomes{{
#define FITS_BIOME(id, tag, name, t, tw, m, mw, e, ew, r, rw, trees, grass, height, species, salt, soil, green) {BiomeId::tag, name, float(t), float(tw), float(m), float(mw), float(e), float(ew), float(r), float(rw), float(trees), float(grass), species, salt, float(height), float(soil), float(green)},
#define FITS_BIOME_TINT(id, r, g, b, mr, mg, mb)
#define FITS_BIOME_PALETTE(id, grass, moss, soil, gravel, rock, snow)
#include "world/BiomeCatalog.inc"
#undef FITS_BIOME
#undef FITS_BIOME_TINT
#undef FITS_BIOME_PALETTE
}};

constexpr std::array<glm::vec3, kBiomeCount> kTints{{
#define FITS_BIOME(id, tag, name, t, tw, m, mw, e, ew, r, rw, trees, grass, height, species, salt, soil, green)
#define FITS_BIOME_TINT(id, r, g, b, mr, mg, mb) {float(r), float(g), float(b)},
#define FITS_BIOME_PALETTE(id, grass, moss, soil, gravel, rock, snow)
#include "world/BiomeCatalog.inc"
#undef FITS_BIOME
#undef FITS_BIOME_TINT
#undef FITS_BIOME_PALETTE
}};

constexpr std::array<glm::vec3, kBiomeCount> kMapColors{{
#define FITS_BIOME(id, tag, name, t, tw, m, mw, e, ew, r, rw, trees, grass, height, species, salt, soil, green)
#define FITS_BIOME_TINT(id, r, g, b, mr, mg, mb) {float(mr), float(mg), float(mb)},
#define FITS_BIOME_PALETTE(id, grass, moss, soil, gravel, rock, snow)
#include "world/BiomeCatalog.inc"
#undef FITS_BIOME
#undef FITS_BIOME_TINT
#undef FITS_BIOME_PALETTE
}};

}

const BiomeDefinition& biomeDefinition(BiomeId id) { return kBiomes.at(std::size_t(id)); }
const char* biomeName(BiomeId id) { return biomeDefinition(id).name; }
glm::vec3 biomeAlbedoTint(BiomeId id) { return kTints.at(std::size_t(id)); }
glm::vec3 biomeMapColor(BiomeId id) { return kMapColors.at(std::size_t(id)); }

BiomeDrivers sampleBiomeDrivers(glm::dvec3 direction, double elevation, const PlanetConfig& config) {
    direction = glm::normalize(direction);
    const auto geology = sampleGeology(direction, config);
    const auto climate = sampleClimateField(direction, elevation, config);
    BiomeDrivers drivers;
    drivers.temperature = float(climate.temperature);
    drivers.moisture = float(climate.moisture);
    drivers.elevation = float(elevation);
    const double relief = elevation > -16.0 ? geologicalCliffWeight(direction, config) * glm::smoothstep(-16.0, 80.0, elevation) : 0.0;
    drivers.rugged = float(0.08 + relief * 0.82 + geology.fracture * 0.10);
    drivers.shore = float(glm::smoothstep(78.0, 10.0, elevation) * glm::smoothstep(-32.0, 6.0, elevation));
    const auto provinces = geologyProvinces(geology);
    drivers.spireProvince = provinces.x;
    drivers.ashProvince = provinces.y;
    drivers.redProvince = provinces.z;
    drivers.mirrorProvince = provinces.w;
    drivers.carbonate = float(geology.rockWeights[std::size_t(RockType::Carbonate)]);
    return drivers;
}

BiomeField resolveBiomes(const BiomeDrivers& drivers) {
    BiomeField field;
    field.temperature = drivers.temperature;
    field.moisture = drivers.moisture;
    field.rugged = drivers.rugged;
    field.shore = drivers.shore;
    field.volcanism = drivers.ashProvince;
    field.openWater = drivers.elevation < -16.0f && drivers.shore < 0.2f;
    biomeWeights(drivers, field.weights.data());
    if (field.openWater) {
        field.primary = field.secondary = BiomeId::Coast;
        return field;
    }
    int first = 8, second = 8;
    float best = -1, next = -1, third = 0;
    for (const auto biome : kSurfaceBiomes) {
        const int id = int(biome);
        const float score = field.weights[std::size_t(id)];
        if (score > best) { third = next; next = best; best = score; second = first; first = id; }
        else if (score > next) { third = next; next = score; second = id; }
        else third = std::max(third, score);
    }
    field.primary = BiomeId(first);
    field.secondary = BiomeId(second);
    field.primaryShare = biomePairShare(best, next, std::max(third, 0.0f));
    return field;
}

BiomeField sampleBiomeField(glm::dvec3 direction, double elevation, const PlanetConfig& config, float waterInfluence) {
    auto drivers = sampleBiomeDrivers(direction, elevation, config);
    drivers.wetness = std::clamp(waterInfluence, 0.0f, 1.0f);
    drivers.moisture = std::clamp(drivers.moisture + drivers.wetness * 0.30f, 0.0f, 1.0f);
    return resolveBiomes(drivers);
}

float hollowDomain(double depthBelowSurface) { return float(glm::smoothstep(8.0, 36.0, depthBelowSurface)); }

VegetationProfile modulateVegetation(double baseForest, const std::array<float, 7>& baseSpecies, const BiomeField& field, float authoredValley) {
    float treeScale = 0, grassScale = 0, heightScale = 0, soilScale = 0;
    std::array<float, 7> mask{};
    if (!field.openWater) {
        for (const auto biome : kSurfaceBiomes) {
            const auto& def = biomeDefinition(biome);
            const float weight = field.weights[std::size_t(biome)];
            treeScale += weight * def.treeScale;
            grassScale += weight * def.grassScale;
            heightScale += weight * def.heightScale;
            soilScale += weight * def.soilScale;
            for (int species = 0; species < 7; ++species)
                if (def.speciesMask & (1u << species)) mask[species] += weight;
        }
    }
    const float valley = std::clamp(authoredValley, 0.0f, 1.0f);
    treeScale = std::lerp(treeScale, 1.0f, valley);
    grassScale = std::lerp(grassScale, 1.0f, valley);
    heightScale = std::lerp(heightScale, 1.0f, valley);
    VegetationProfile profile;
    profile.forest = std::clamp(baseForest * double(treeScale), 0.0, 1.0);
    profile.grass = std::clamp(double(grassScale), 0.0, 1.0);
    profile.heightScale = std::clamp(double(heightScale), 0.15, 1.5);
    profile.soilScale = std::clamp(double(soilScale), 0.0, 2.0);
    float sum = 0;
    for (int species = 0; species < 7; ++species) {
        profile.species[species] = baseSpecies[species] * std::lerp(mask[species], 1.0f, valley);
        sum += profile.species[species];
    }
    if (sum < 1e-5f) profile.species[3] = 1.0f;
    else for (float& weight : profile.species) weight /= sum;
    return profile;
}

}
