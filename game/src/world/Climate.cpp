#include "world/Climate.h"
#include "world/ClimateField.h"
#include "world/WorldGeneration.h"
#include "world/TerrainMaterial.h"
#include <algorithm>
#include <cmath>

namespace fits {

ClimateSample sampleClimate(glm::dvec3 direction, double elevation, double slope, const PlanetConfig& config) {
    direction = glm::normalize(direction);
    const auto climate = sampleClimateField(direction, elevation, config);
    const double temperature = climate.temperature;
    const auto water = sampleGeneratedTerrain(direction, config);
    const double moisture = std::clamp(climate.moisture - slope * 0.35 + water.wetness * 0.30, 0.0, 1.0);
    const double treeLineWarp = proceduralNoise(direction * 95.0, config.seed + 709) * 260.0
        + proceduralNoise(direction * 240.0, config.seed + 713) * 110.0;
    const double slopeWarp = proceduralNoise(direction * 130.0, config.seed + 719) * 0.12;
    const double habitable = glm::smoothstep(2.0, 12.0, elevation)
        * (1.0 - glm::smoothstep(0.08, -0.18, temperature + treeLineWarp / 4200.0))
        * (1.0 - glm::smoothstep(0.22, 0.48, slope + slopeWarp));
    ClimateSample sample;
    sample.temperature = temperature;
    sample.moisture = moisture;
    const double baseForest = std::clamp(habitable * (0.25 + moisture * 0.85) * (0.55 + temperature * 0.5), 0.0, 1.0);
    sample.speciesWeights = {
        float(std::clamp((moisture - 0.25) * (1.0 - std::abs(temperature - 0.55) * 1.4), 0.0, 1.0)), // ash
        float(std::clamp((moisture - 0.35) * (1.0 - std::abs(temperature - 0.45) * 1.6), 0.0, 1.0)), // aspen
        float(std::clamp((0.7 - std::abs(temperature - 0.5)) * (0.4 + moisture), 0.0, 1.0)), // oak
        float(std::clamp((0.55 - temperature) * 1.15 + elevation / 3800.0, 0.0, 1.0)), // pine
        float(std::clamp((1.0 - moisture) * 0.15 + (1.0 - baseForest) * 0.05, 0.0, 0.12)), // bush
        float(std::clamp((moisture - 0.3) * (1.0 - std::abs(temperature - 0.4) * 1.5), 0.0, 1.0)), // birch
        float(std::clamp((0.48 - temperature) * 1.5 + elevation / 3200.0 + moisture * 0.25, 0.0, 1.0)), // fir
    };
    float sum = 0;
    for (float& weight : sample.speciesWeights) sum += weight;
    if (sum < 1e-5f) sample.speciesWeights[3] = 1;
    else for (float& weight : sample.speciesWeights) weight /= sum;
    sample.biome = sampleBiomeField(direction, elevation, config, float(water.wetness));
    const auto vegetation = modulateVegetation(baseForest, sample.speciesWeights, sample.biome, float(authoredValleyWeight(direction, config)));
    const double dryLand = 1.0 - glm::smoothstep(0.05, 0.35, water.waterDepth);
    const double landform = std::clamp(0.65 - microElevation(direction, config) * 0.07, 0.0, 1.0);
    const double soil = surfaceSoilDepth(float(slope), float(landform), float(moisture), float(water.sediment),
        float(water.eroded), sample.biome.volcanism) * vegetation.soilScale;
    const double authored = authoredValleyWeight(direction, config);
    const double rootSupport = glm::mix(glm::smoothstep(0.04, 0.20, soil), 1.0, authored);
    const double grassSupport = glm::mix(glm::smoothstep(0.015, 0.06, soil), 1.0, authored);
    sample.forestDensity = vegetation.forest * dryLand * rootSupport;
    sample.grassCover = vegetation.grass * dryLand * grassSupport;
    sample.treeHeight = vegetation.heightScale;
    sample.speciesWeights = vegetation.species;
    return sample;
}

}
