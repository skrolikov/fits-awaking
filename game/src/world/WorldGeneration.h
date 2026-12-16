#pragma once

#include "world/Planet.h"
#include "world/Erosion.h"

namespace fits {

struct GenerationRegion {
    glm::dvec3 up;
    glm::dvec3 east;
    glm::dvec3 north;
    glm::dvec2 center;
    int size = 129;
    double cellMeters = 128.0;

    glm::dvec3 direction(glm::dvec2 local, const PlanetConfig& config) const;
    glm::dvec2 local(glm::dvec3 direction, const PlanetConfig& config) const;
};

struct GeneratedTerrain {
    double elevation = 0;
    double waterElevation = 0;
    double waterDepth = 0;
    double river = 0;
    double wetness = 0;
    double eroded = 0;
    double sediment = 0;
    double waterBoundary = -1.0;
    bool hasWaterSurface = false;
};

GenerationRegion generationRegion(const PlanetConfig& config);
ErosionResult generateRegionalErosion(const PlanetConfig& config);
GeneratedTerrain sampleGeneratedTerrain(glm::dvec3 direction, const PlanetConfig& config);

}
