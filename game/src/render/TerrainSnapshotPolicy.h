#pragma once

#include <cstdint>
#include <string>

namespace fits
{
    // Pure-CPU terrain snapshot acceptance policy. Mirrors the exact rules used by
    // VulkanRenderer::queueTerrain so the behavior can be unit-tested without a GPU.
    struct TerrainAcceptance { bool accepted = false; std::string reason = {}; };

    inline TerrainAcceptance acceptSnapshot(std::uint64_t incoming, std::uint64_t stats,
        std::uint64_t pending, bool hasPending, std::uint64_t queued, bool hasQueued) {
        if (incoming <= stats)
            return { false, std::string("incoming ") + std::to_string(incoming) +
                " <= stats " + std::to_string(stats) };
        if (hasPending && incoming <= pending)
            return { false, std::string("incoming ") + std::to_string(incoming) +
                " <= pending " + std::to_string(pending) };
        if (hasQueued && incoming <= queued)
            return { false, std::string("incoming ") + std::to_string(incoming) +
                " <= queued " + std::to_string(queued) };
        return { true, "accepted" };
    }
}
