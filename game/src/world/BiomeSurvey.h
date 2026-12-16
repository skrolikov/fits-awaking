#pragma once

#include "world/Biome.h"
#include <stop_token>
#include <vector>

namespace fits {

struct BiomeSite {
    glm::dvec3 direction{0, 0, 1};
    double elevation = 0;
    float confidence = 0;
    bool found = false;
};

struct BiomeSurvey {
    int width = 0;
    int height = 0;
    std::vector<BiomeId> primary;
    std::vector<float> blend;
    std::vector<bool> ocean;
    std::array<double, kBiomeCount> surfaceArea{};
    double oceanArea = 0;
    std::array<BiomeSite, kBiomeCount> sites{};
    float minimumTemperature = 1;
    float maximumTemperature = -1;
    float minimumMoisture = 1;
    float maximumMoisture = 0;
};

BiomeSurvey surveyBiomes(const PlanetConfig& planet, int width = 256, int height = 128, std::stop_token stop = {});

}
