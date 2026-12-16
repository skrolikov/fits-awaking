#pragma once

#include "world/Planet.h"
#include <span>
#include <vector>

namespace fits {

inline constexpr int kClimateWidth = 128;
inline constexpr int kClimateHeight = 65;

struct ClimateFieldSample {
    double temperature = 0;
    double humidity = 0;
    double moisture = 0;
    double rainfall = 0;
    double ocean = 0;
    glm::dvec3 wind{};
};

class ClimateAtlas {
public:
    ClimateAtlas(int width, int height, std::span<const double> heights, const PlanetConfig& config);
    ClimateFieldSample sample(glm::dvec3 direction, double elevation) const;

private:
    int width_;
    int height_;
    std::vector<ClimateFieldSample> cells_;
};

glm::dvec3 prevailingWind(glm::dvec3 direction, const PlanetConfig& config);
ClimateFieldSample sampleClimateField(glm::dvec3 direction, double elevation, const PlanetConfig& config);
glm::vec4 terrainClimate(glm::dvec3 direction, double wetness, const PlanetConfig& config);

}
