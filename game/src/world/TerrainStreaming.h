#pragma once

#include "world/Planet.h"
#include "world/Foliage.h"
#include "world/Rocks.h"
#include <condition_variable>
#include <exception>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>

namespace fits {

struct TerrainSnapshot {
    std::uint64_t revision = 0;
    glm::dvec3 camera{};
    std::vector<std::shared_ptr<const TerrainChunk>> chunks;
    std::shared_ptr<const FoliageSnapshot> foliage;
    std::shared_ptr<const RockField> rocks;
    std::size_t generated = 0;
    std::size_t reused = 0;
    int maxLevel = 0;
    double buildMilliseconds = 0;
};

class TerrainCache {
public:
    TerrainCache(PlanetConfig config, LodSettings settings, std::size_t capacity = 768);
    std::shared_ptr<const TerrainSnapshot> build(glm::dvec3 camera, std::uint64_t revision, std::stop_token stop = {});
    void seed(const TerrainSnapshot& snapshot);
    void configure(LodSettings settings, FoliageSettings foliage);
    std::size_t size() const { return entries_.size(); }

private:
    struct Entry {
        std::shared_ptr<const TerrainChunk> chunk;
        std::uint64_t touched;
    };
    PlanetConfig config_;
    LodSettings settings_;
    FoliageSettings foliage_{};
    std::size_t capacity_;
    std::uint64_t clock_ = 0;
    std::map<ChunkKey, Entry> entries_;
    void trim();
};

class TerrainStreamer {
public:
    TerrainStreamer(PlanetConfig config, LodSettings settings, std::shared_ptr<const TerrainSnapshot> initial = {});
    ~TerrainStreamer();
    TerrainStreamer(const TerrainStreamer&) = delete;
    TerrainStreamer& operator=(const TerrainStreamer&) = delete;
    std::uint64_t request(glm::dvec3 camera);
    void configure(LodSettings settings, FoliageSettings foliage);
    std::shared_ptr<const TerrainSnapshot> poll();

private:
    struct Request { glm::dvec3 camera; std::uint64_t revision; };
    PlanetConfig config_;
    TerrainCache cache_;
    std::mutex mutex_;
    std::condition_variable_any wake_;
    std::optional<Request> requested_;
    std::optional<Request> lastRequest_;
    LodSettings pendingLod_{};
    FoliageSettings pendingFoliage_{};
    bool pendingConfigure_ = false;
    bool forceRebuild_ = false;
    std::shared_ptr<const TerrainSnapshot> published_;
    std::exception_ptr error_;
    std::jthread worker_;
    void run(std::stop_token stop);
};

}
