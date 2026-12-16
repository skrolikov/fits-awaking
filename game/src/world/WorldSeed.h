#pragma once

#include "world/Planet.h"
#include <cstdint>

namespace fits {

enum class WorldSubsystem : std::uint32_t {
    Climate = 1,
    Geology = 2,
    TerrainShape = 3,
    Vegetation = 4,
    Rocks = 5,
    Materials = 6,
    Atmosphere = 7,
    Caves = 8,
};

std::uint32_t subsystemSeed(std::uint32_t worldSeed, WorldSubsystem subsystem);
std::uint32_t subsystemSeed(std::uint32_t worldSeed, TileId tile, WorldSubsystem subsystem);

}
