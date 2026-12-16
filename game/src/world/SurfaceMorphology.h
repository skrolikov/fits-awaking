#pragma once

#include "world/Planet.h"
#include <array>

namespace fits {

struct SurfaceNeighborhood {
    double center = 0;
    std::array<double, 8> nearHeights{};
    std::array<double, 8> farHeights{};
    double nearMeters = 64;
    double farMeters = 128;
};

struct SurfaceMorphology {
    float concavity = 0;
    float talus = 0;
    float roughness = 0;
    float slope = 0;
};

SurfaceMorphology analyzeSurfaceNeighborhood(const SurfaceNeighborhood& neighborhood);
SurfaceMorphology sampleSurfaceMorphology(glm::dvec3 direction, const PlanetConfig& config);
glm::vec4 terrainMorphology(glm::dvec3 direction, const PlanetConfig& config);

}
