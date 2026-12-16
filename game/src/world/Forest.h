#pragma once

#include "world/Planet.h"
#include "world/WorldSeed.h"

namespace fits {

#define FITS_FOREST_INLINE inline
#include "world/ForestModel.inc"
#undef FITS_FOREST_INLINE

inline ForestPattern sampleForestPattern(glm::dvec3 position, const PlanetConfig& config, bool detail = true) {
    const auto seed = subsystemSeed(config.seed, WorldSubsystem::Vegetation);
    return forestPattern(float(proceduralNoise(position * 0.004, seed + 733u)),
        float(proceduralNoise(position * 0.0017, seed + 739u)),
        detail ? float(proceduralNoise(position * 0.028, seed + 743u)) : 0.0f);
}

}
