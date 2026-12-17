#include <catch2/catch_test_macros.hpp>
#include "render/TerrainSnapshotPolicy.h"

TEST_CASE("terrain snapshot acceptance: incoming must be strictly greater than all existing revisions", "[terrain][acceptance]")
{
    using A = fits::TerrainAcceptance;
    // Pure-CPU policy: (incoming, stats, pending, hasPending, queued, hasQueued).
    CHECK(fits::acceptSnapshot(1, 0, 0, false, 0, false).accepted);
    CHECK_FALSE(fits::acceptSnapshot(0, 0, 0, false, 0, false).accepted);
    CHECK_FALSE(fits::acceptSnapshot(1, 1, 0, false, 0, false).accepted);
    CHECK(fits::acceptSnapshot(2, 1, 0, false, 0, false).accepted);
    // Pending blocks same or lower.
    CHECK_FALSE(fits::acceptSnapshot(3, 1, 3, true, 0, false).accepted);
    CHECK(fits::acceptSnapshot(4, 1, 3, true, 0, false).accepted);
    CHECK(fits::acceptSnapshot(4, 1, 0, false, 0, false).accepted);
    // Queued blocks same or lower.
    CHECK_FALSE(fits::acceptSnapshot(2, 1, 0, false, 2, true).accepted);
    CHECK(fits::acceptSnapshot(3, 1, 0, false, 2, true).accepted);
    // Strict: equal to stats is rejected, one above is accepted.
    auto eq = fits::acceptSnapshot(5, 5, 0, false, 0, false);
    CHECK_FALSE(eq.accepted);
    CHECK(eq.reason == "incoming 5 <= stats 5");
    auto ok = fits::acceptSnapshot(6, 5, 0, false, 0, false);
    CHECK(ok.accepted);
    CHECK(ok.reason == "accepted");
}

TEST_CASE("terrain snapshot acceptance: initial snapshot at revision 0 sets stats to 0", "[terrain][acceptance]")
{
    // Initial terrain is built with revision 0 (TerrainCache::build(camera, 0)),
    // so after the VulkanRenderer constructor uploads it, terrainStats_.revision == 0.
    // An incoming snapshot at revision 1 is therefore accepted.
    CHECK(fits::acceptSnapshot(1, 0, 0, false, 0, false).accepted);
    CHECK_FALSE(fits::acceptSnapshot(0, 0, 0, false, 0, false).accepted);
}

TEST_CASE("terrain snapshot acceptance: a prior run at revision N blocks revision <= N", "[terrain][acceptance]")
{
    CHECK_FALSE(fits::acceptSnapshot(2, 2, 0, false, 0, false).accepted);
    CHECK_FALSE(fits::acceptSnapshot(1, 2, 0, false, 0, false).accepted);
    CHECK(fits::acceptSnapshot(3, 2, 0, false, 0, false).accepted);
}

