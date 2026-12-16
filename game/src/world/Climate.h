#pragma once

#include "world/Biome.h"
#include <array>
#include <cstdint>

namespace fits {

enum class TreeSpecies : std::uint8_t {
    Ash = 0, Aspen = 1, Oak = 2, Pine = 3, Bush = 4, Birch = 5, Fir = 6, Count = 7
};

struct ClimateSample {
    double temperature = 0;
    double moisture = 0;
    double forestDensity = 0;
    double grassCover = 1;
    double treeHeight = 1;
    std::array<float, 7> speciesWeights{};
    BiomeField biome{};
};

ClimateSample sampleClimate(glm::dvec3 direction, double elevation, double slope, const PlanetConfig& config);

}
