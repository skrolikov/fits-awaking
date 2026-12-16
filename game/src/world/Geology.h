#pragma once

#include "world/Planet.h"
#include <array>

namespace fits {

enum class RockType { Crystalline, Sedimentary, Volcanic, Carbonate, Count };

struct GeologySample {
    std::array<double, std::size_t(RockType::Count)> rockWeights{};
    int plate = 0;
    double boundary = 0;
    double compression = 0;
    double extension = 0;
    double fracture = 0;
    double volcanism = 0;
    double hardness = 0;
    double spires = 0;
    double redbeds = 0;
    double basins = 0;
};

GeologySample sampleGeology(glm::dvec3 direction, const PlanetConfig& config);
glm::vec4 geologyProvinces(const GeologySample& geology);
glm::vec4 geologyRocks(const GeologySample& geology);
double geologicalMicroAmplitude(const GeologySample& geology);
double geologicalCliffWeight(glm::dvec3 direction, const PlanetConfig& config);
double geologicalFractureGap(glm::dvec3 position, std::uint32_t seed);
double geologicalMesoRelief(glm::dvec3 direction, double elevation, const GeologySample& geology, const PlanetConfig& config);
double geologicalReliefDelta(glm::dvec3 direction, double elevation, const GeologySample& geology, const PlanetConfig& config);

}
