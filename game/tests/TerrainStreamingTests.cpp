#include "world/TerrainStreaming.h"
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <thread>

namespace {
fits::LodSettings smallSettings() {
    fits::LodSettings settings;
    settings.minLevel = 0;
    settings.maxLevel = 4;
    settings.maxChunks = 48;
    settings.segments = 4;
    return settings;
}
}

TEST_CASE("Terrain cache reuses immutable chunks and enforces its capacity") {
    const fits::PlanetConfig planet;
    const auto settings = smallSettings();
    fits::TerrainCache cache(planet, settings, settings.maxChunks);
    const glm::dvec3 camera(0, 0, planet.radius + 1000);
    const auto first = cache.build(camera, 1);
    REQUIRE(first->generated == first->chunks.size());
    const auto second = cache.build(camera, 2);
    REQUIRE(second->generated == 0);
    REQUIRE(second->reused == second->chunks.size());
    REQUIRE(second->chunks == first->chunks);
    for (int face = 0; face < 6; ++face) {
        const auto direction = fits::cubeDirection(face, 0.2, 0.3);
        cache.build(direction * (planet.radius + 1000), std::uint64_t(face + 3));
        REQUIRE(cache.size() <= settings.maxChunks);
    }
    REQUIRE_FALSE(first->chunks.front()->vertices.empty());
    std::stop_source stop;
    stop.request_stop();
    REQUIRE_FALSE(cache.build(camera, 100, stop.get_token()));
}

TEST_CASE("Streaming coalesces camera requests and publishes a complete latest snapshot") {
    const fits::PlanetConfig planet;
    fits::TerrainStreamer streamer(planet, smallSettings());
    const glm::dvec3 initial(0, 0, planet.radius + 1000);
    const auto first = streamer.request(initial);
    REQUIRE(streamer.request(initial + glm::dvec3(0.01, 0, 0)) == first);
    auto configured = smallSettings();
    configured.segments = 6;
    streamer.configure(configured, {});
    REQUIRE(streamer.request(initial) > first);
    glm::dvec3 latest;
    std::uint64_t revision = first;
    for (int face = 0; face < 6; ++face) {
        latest = fits::cubeDirection(face, 0.1, 0.1) * (planet.radius + 500);
        revision = streamer.request(latest);
    }
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
    std::shared_ptr<const fits::TerrainSnapshot> result;
    while (std::chrono::steady_clock::now() < deadline) {
        if (auto candidate = streamer.poll()) result = std::move(candidate);
        if (result && result->revision == revision) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    REQUIRE(result);
    REQUIRE(result->revision == revision);
    REQUIRE(glm::length(result->camera - latest) < 1e-6);
    REQUIRE(result->chunks.size() <= smallSettings().maxChunks);
    REQUIRE_FALSE(result->chunks.empty());
    REQUIRE(result->chunks.front()->key.segments == configured.segments);
    REQUIRE_FALSE(streamer.poll());
}

TEST_CASE("Streaming can stop with work outstanding") {
    const fits::PlanetConfig planet;
    fits::TerrainStreamer streamer(planet, smallSettings());
    streamer.request({planet.radius + 300, 0, 0});
}
