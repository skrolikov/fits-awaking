#include "world/TerrainStreaming.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace fits {

TerrainCache::TerrainCache(PlanetConfig config, LodSettings settings, std::size_t capacity)
    : config_(config), settings_(settings), capacity_(capacity) {
    if (capacity < settings.maxChunks) throw std::invalid_argument("Terrain cache must hold at least one complete LOD selection");
    selectTerrain(config_, {0, 0, config.radius * 10}, settings_);
}

void TerrainCache::trim() {
    while (entries_.size() > capacity_) {
        const auto oldest = std::min_element(entries_.begin(), entries_.end(), [](const auto& a, const auto& b) {
            return a.second.touched < b.second.touched;
        });
        entries_.erase(oldest);
    }
}

void TerrainCache::seed(const TerrainSnapshot& snapshot) {
    for (const auto& chunk : snapshot.chunks) entries_.insert_or_assign(chunk->key, Entry{chunk, ++clock_});
    trim();
}

void TerrainCache::configure(LodSettings settings, FoliageSettings foliage) {
    if (settings.maxChunks > capacity_) throw std::invalid_argument("Terrain cache must hold at least one complete LOD selection");
    if (settings.segments != settings_.segments) entries_.clear();
    settings_ = settings;
    foliage_ = foliage;
}

std::shared_ptr<const TerrainSnapshot> TerrainCache::build(glm::dvec3 camera, std::uint64_t revision, std::stop_token stop) {
    if (stop.stop_requested()) return {};
    const auto started = std::chrono::steady_clock::now();
    const auto selected = selectTerrain(config_, camera, settings_);
    auto snapshot = std::make_shared<TerrainSnapshot>();
    snapshot->revision = revision;
    snapshot->camera = camera;
    snapshot->chunks.reserve(selected.size());
    for (const auto key : selected) {
        if (stop.stop_requested()) return {};
        auto found = entries_.find(key);
        if (found == entries_.end()) {
            auto chunk = std::make_shared<const TerrainChunk>(buildTerrainChunk(config_, key, settings_.segments));
            found = entries_.emplace(key, Entry{std::move(chunk), ++clock_}).first;
            ++snapshot->generated;
        } else {
            found->second.touched = ++clock_;
            ++snapshot->reused;
        }
        snapshot->chunks.push_back(found->second.chunk);
        snapshot->maxLevel = std::max(snapshot->maxLevel, key.tile.level);
        trim();
    }
    snapshot->foliage = buildFoliage(config_, camera, snapshot->chunks, foliage_, stop);
    if (!snapshot->foliage) return {};
    snapshot->rocks = buildRockField(config_, camera, snapshot->chunks, stop);
    if (!snapshot->rocks) return {};
    snapshot->buildMilliseconds = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
    return snapshot;
}

TerrainStreamer::TerrainStreamer(PlanetConfig config, LodSettings settings, std::shared_ptr<const TerrainSnapshot> initial)
    : config_(config), cache_(config, settings, std::max(std::size_t(768), settings.maxChunks * 2)) {
    if (initial) {
        cache_.seed(*initial);
        lastRequest_ = Request{initial->camera, initial->revision};
    }
    worker_ = std::jthread([this](std::stop_token stop) { run(stop); });
}

TerrainStreamer::~TerrainStreamer() {
    worker_.request_stop();
    wake_.notify_all();
}

std::uint64_t TerrainStreamer::request(glm::dvec3 camera) {
    if (!std::isfinite(glm::length(camera)) || glm::length(camera) < 1e-6) throw std::invalid_argument("Invalid streaming camera");
    {
        std::lock_guard lock(mutex_);
        if (lastRequest_ && !forceRebuild_ && glm::length(camera - lastRequest_->camera) < 4.0)
            return lastRequest_->revision;
    }
    const double clearance = glm::length(camera) - glm::length(surfacePosition(camera, config_));
    const double threshold = std::max(4.0, clearance * 0.12);
    std::lock_guard lock(mutex_);
    const bool moved = !lastRequest_ || glm::length(camera - lastRequest_->camera) >= threshold;
    if (!moved && !forceRebuild_) return lastRequest_->revision;
    forceRebuild_ = false;
    requested_ = Request{camera, lastRequest_ ? lastRequest_->revision + 1 : 1};
    lastRequest_ = requested_;
    wake_.notify_one();
    return requested_->revision;
}

void TerrainStreamer::configure(LodSettings settings, FoliageSettings foliage) {
    std::lock_guard lock(mutex_);
    pendingLod_ = settings;
    pendingFoliage_ = foliage;
    pendingConfigure_ = true;
    forceRebuild_ = true;
}

std::shared_ptr<const TerrainSnapshot> TerrainStreamer::poll() {
    std::lock_guard lock(mutex_);
    if (error_) std::rethrow_exception(error_);
    return std::exchange(published_, {});
}

void TerrainStreamer::run(std::stop_token stop) {
    try {
        while (!stop.stop_requested()) {
            Request request;
            LodSettings lod;
            FoliageSettings foliage;
            bool applySettings = false;
            {
                std::unique_lock lock(mutex_);
                if (!wake_.wait(lock, stop, [this] { return requested_.has_value(); })) return;
                request = *requested_;
                requested_.reset();
                applySettings = pendingConfigure_;
                if (applySettings) {
                    lod = pendingLod_;
                    foliage = pendingFoliage_;
                    pendingConfigure_ = false;
                }
            }
            if (applySettings) cache_.configure(lod, foliage);
            auto snapshot = cache_.build(request.camera, request.revision, stop);
            if (!snapshot) return;
            std::lock_guard lock(mutex_);
            published_ = std::move(snapshot);
        }
    } catch (...) {
        std::lock_guard lock(mutex_);
        error_ = std::current_exception();
    }
}

}
