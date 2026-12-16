#include "world/WorldSeed.h"

namespace fits {

std::uint32_t subsystemSeed(std::uint32_t worldSeed, WorldSubsystem subsystem) {
    std::uint32_t h = worldSeed + 0x9E3779B9u;
    h ^= std::uint32_t(subsystem) * 0x85EBCA6Bu;
    h = (h ^ (h >> 16)) * 0x7FEB352Du;
    h = (h ^ (h >> 15)) * 0x846CA68Bu;
    return h ^ (h >> 16);
}

std::uint32_t subsystemSeed(std::uint32_t worldSeed, TileId tile, WorldSubsystem subsystem) {
    std::uint32_t h = subsystemSeed(worldSeed, subsystem);
    h ^= std::uint32_t(tile.face) * 0x27D4EB2Fu;
    h ^= tile.x * 0x165667B1u;
    h ^= tile.y * 0x85EBCA77u;
    h ^= std::uint32_t(tile.level) * 0xC2B2AE35u;
    h = (h ^ (h >> 16)) * 0x7FEB352Du;
    return h ^ (h >> 15);
}

}
