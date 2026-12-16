#include "world/BiomeSurvey.h"
#include "world/WorldGeneration.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace fits {

BiomeSurvey surveyBiomes(const PlanetConfig& planet, int width, int height, std::stop_token stop) {
    if (width < 8 || height < 4 || width > 2048 || height > 1024) throw std::invalid_argument("Invalid biome atlas dimensions");
    BiomeSurvey survey;
    survey.width = width;
    survey.height = height;
    const auto count = std::size_t(width) * height;
    survey.primary.resize(count);
    survey.blend.resize(count);
    survey.ocean.resize(count);
    std::vector<glm::dvec3> directions(count);
    std::vector<double> elevations(count);
    double area = 0;
    auto inspect = [&](glm::dvec3 direction, double elevation, float wetness) {
        const auto field = sampleBiomeField(direction, elevation, planet, wetness);
        if (!field.openWater && elevation > 2.0) {
            auto& site = survey.sites[std::size_t(field.primary)];
            const float confidence = field.weights[std::size_t(field.primary)];
            if (!site.found || confidence > site.confidence) site = {direction, elevation, confidence, true};
        }
        return field;
    };
    for (int y = 0; y < height; ++y) {
        if (stop.stop_requested()) return {};
        const double latitude = (0.5 - (y + 0.5) / height) * 3.141592653589793;
        const double weight = std::cos(latitude);
        for (int x = 0; x < width; ++x) {
            const auto index = std::size_t(y * width + x);
            const double longitude = ((x + 0.5) / width - 0.5) * 6.283185307179586;
            const glm::dvec3 direction(std::cos(latitude) * std::cos(longitude), std::sin(latitude), std::cos(latitude) * std::sin(longitude));
            const auto generated = sampleGeneratedTerrain(direction, planet);
            const auto field = inspect(direction, generated.elevation, float(generated.wetness));
            directions[index] = direction;
            elevations[index] = generated.elevation;
            survey.primary[index] = field.primary;
            survey.blend[index] = field.primaryShare;
            survey.ocean[index] = field.openWater;
            area += weight;
            if (field.openWater) survey.oceanArea += weight;
            else {
                survey.surfaceArea[std::size_t(field.primary)] += weight;
                survey.minimumTemperature = std::min(survey.minimumTemperature, field.temperature);
                survey.maximumTemperature = std::max(survey.maximumTemperature, field.temperature);
                survey.minimumMoisture = std::min(survey.minimumMoisture, field.moisture);
                survey.maximumMoisture = std::max(survey.maximumMoisture, field.moisture);
            }
        }
    }
    for (double& value : survey.surfaceArea) value /= area;
    survey.oceanArea /= area;
    for (int y = 0; y < height; ++y) {
        if (stop.stop_requested()) return {};
        for (int x = 0; x < width; ++x) {
            const auto index = std::size_t(y * width + x);
            for (const auto next : {std::size_t(y * width + (x + 1) % width), std::size_t(std::min(y + 1, height - 1) * width + x)}) {
                if ((elevations[index] > 8.0) == (elevations[next] > 8.0)) continue;
                auto a = directions[index], b = directions[next];
                double elevationA = elevations[index];
                for (int step = 0; step < 18; ++step) {
                    const auto middle = glm::normalize(a + b);
                    const double elevation = terrainElevation(middle, planet);
                    if ((elevation > 8.0) == (elevationA > 8.0)) { a = middle; elevationA = elevation; }
                    else b = middle;
                }
                const auto shore = glm::normalize(a + b);
                const auto generated = sampleGeneratedTerrain(shore, planet);
                inspect(shore, generated.elevation, float(generated.wetness));
            }
        }
    }
    return survey;
}

}
