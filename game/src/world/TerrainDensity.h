#pragma once

#include "world/Planet.h"
#include <array>

namespace fits {

struct CaveSite {
    TileId tile;
    glm::dvec3 origin;
    glm::dvec3 right;
    glm::dvec3 up;
    glm::dvec3 forward;
    glm::dvec3 world(glm::dvec3 local) const;
    glm::dvec3 local(glm::dvec3 worldPosition) const;
    glm::dvec3 surfacePoint(glm::dvec3 offset, const PlanetConfig& config) const;
};

CaveSite makeCaveSite(const PlanetConfig& config);

class TerrainDensity {
public:
    explicit TerrainDensity(PlanetConfig config);
    double sample(glm::dvec3 position) const;
    double applyCaves(glm::dvec3 position, double groundDensity) const;
    glm::dvec3 normal(glm::dvec3 position) const;
    const CaveSite& site() const { return site_; }
    const std::array<glm::dvec3, 4>& passage() const { return passage_; }

private:
    PlanetConfig config_;
    CaveSite site_;
    std::array<glm::dvec3, 4> passage_;
};

TerrainChunk buildVolumeChunk(const PlanetConfig& config, ChunkKey key, int edgeSegments = 16, int cells = 64);

}
