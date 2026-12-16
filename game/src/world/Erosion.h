#pragma once

#include <span>
#include <vector>

namespace fits {

struct ErosionSettings {
    int iterations = 12;
    double talusSlope = 0.65;
    double thermalRate = 0.18;
    double capacity = 3.0;
    double incisionRate = 0.18;
    double depositionRate = 0.5;
    double maxStep = 2.0;
};

struct ErosionResult {
    std::vector<double> heights;
    std::vector<double> heightDelta;
    std::vector<double> removed;
    std::vector<double> deposited;
    std::vector<double> sediment;
    double exportedVolume = 0;
};

ErosionResult erodeTerrain(int size, double cellMeters, std::span<const double> heights,
    std::span<const double> rainfall, std::span<const double> hardness,
    std::span<const double> mobility = {}, const ErosionSettings& settings = {});

}
