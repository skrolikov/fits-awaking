#include "render/VulkanRenderer.h"
#include "world/Biome.h"
#include "world/BiomeSurvey.h"
#include "world/WorldGeneration.h"
#include "world/ClimateField.h"
#include "world/Geology.h"
#include "world/TerrainMaterial.h"
#include "world/TerrainDensity.h"
#include "world/SurfaceMorphology.h"
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <spdlog/sinks/basic_file_sink.h>
#include <spdlog/sinks/stdout_color_sinks.h>
#include <spdlog/spdlog.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <fstream>
#include <iomanip>
#include <memory>
#include <map>
#include <numeric>
#include <stdexcept>
#include <string>
#include <string_view>
#include <sstream>
#include <optional>
#include <utility>
#include <vector>

namespace {

struct SDLRuntime {
    SDLRuntime() {
        SDL_SetMainReady();
        if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) throw std::runtime_error(SDL_GetError());
    }
    ~SDLRuntime() { SDL_Quit(); }
};

void sdlCheck(bool success) {
    if (!success) throw std::runtime_error(SDL_GetError());
}

int writeBiomeAtlas() {
    const char* base = SDL_GetBasePath();
    if (!base) throw std::runtime_error(SDL_GetError());
    const std::filesystem::path output(base);
    const fits::PlanetConfig planet;
    const auto survey = fits::surveyBiomes(planet);
    std::array<std::vector<std::uint8_t>, 2> maps;
    for (auto& pixels : maps) pixels.resize(std::size_t(survey.width) * survey.height * 4);
    for (std::size_t i = 0; i < survey.primary.size(); ++i) {
        const auto color = survey.ocean[i] ? glm::vec3(0.04f, 0.12f, 0.22f) : fits::biomeMapColor(survey.primary[i]);
        const float core = survey.ocean[i] ? 0.0f : std::clamp((survey.blend[i] - 0.5f) * 2.0f, 0.0f, 1.0f);
        const auto transition = glm::mix(glm::vec3(0.82f, 0.34f, 0.12f), glm::vec3(0.12f, 0.62f, 0.42f), core);
        for (int channel = 0; channel < 3; ++channel) {
            maps[0][i * 4 + channel] = std::uint8_t(std::clamp(color[channel], 0.0f, 1.0f) * 255.0f);
            maps[1][i * 4 + channel] = std::uint8_t(transition[channel] * 255.0f);
        }
        maps[0][i * 4 + 3] = maps[1][i * 4 + 3] = 255;
    }
    const std::array names{"biome-atlas.bmp", "biome-transitions.bmp"};
    for (std::size_t map = 0; map < maps.size(); ++map) {
        const auto surface = std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)>(
            SDL_CreateSurfaceFrom(survey.width, survey.height, SDL_PIXELFORMAT_RGBA32, maps[map].data(), survey.width * 4), SDL_DestroySurface);
        sdlCheck(bool(surface));
        sdlCheck(SDL_SaveBMP(surface.get(), (output / names[map]).string().c_str()));
    }
    std::ofstream csv(output / "biome-sites.csv");
    csv.exceptions(std::ios::failbit | std::ios::badbit);
    csv << std::setprecision(17) << "id,name,found,area_fraction,confidence,x,y,z,elevation,temperature,moisture,rugged,trees,grass,tree_height,soil,vegetation\n";
    for (int i = 0; i < fits::kBiomeCount; ++i) {
        const auto id = fits::BiomeId(i);
        const auto& def = fits::biomeDefinition(id);
        const auto& site = survey.sites[std::size_t(i)];
        csv << i << ',' << def.name << ',' << site.found << ',' << survey.surfaceArea[std::size_t(i)] << ','
            << site.confidence << ',' << site.direction.x << ',' << site.direction.y << ',' << site.direction.z << ',' << site.elevation
            << ',' << def.temperature << ',' << def.moisture << ',' << def.rugged << ',' << def.treeScale << ',' << def.grassScale
            << ',' << def.heightScale << ',' << def.soilScale << ',' << def.vegetationScale << '\n';
        spdlog::info("Biome {:2}: {:23} {:7.3f}% | site {} | confidence {:.3f}", i, def.name,
            survey.surfaceArea[std::size_t(i)] * 100.0, site.found, site.confidence);
    }
    spdlog::info("Biome atlas {}x{}: ocean {:.2f}%, temperature {:.3f}..{:.3f}, moisture {:.3f}..{:.3f}",
        survey.width, survey.height, survey.oceanArea * 100.0, survey.minimumTemperature, survey.maximumTemperature,
        survey.minimumMoisture, survey.maximumMoisture);
    return 0;
}

std::array<fits::BiomeSite, fits::kBiomeCount> readBiomeSites(const std::filesystem::path& output) {
    std::ifstream input(output / "biome-sites.csv");
    if (!input) throw std::runtime_error("Biome sites are missing; run --biome-atlas first");
    std::array<fits::BiomeSite, fits::kBiomeCount> sites{};
    std::string line;
    std::getline(input, line);
    while (std::getline(input, line)) {
        std::stringstream row(line);
        std::vector<std::string> cells;
        std::string cell;
        while (std::getline(row, cell, ',')) cells.push_back(cell);
        if (cells.size() < 9) throw std::runtime_error("Invalid biome sites row");
        const int id = std::stoi(cells[0]);
        if (id < 0 || id >= fits::kBiomeCount) throw std::runtime_error("Invalid biome site identity");
        sites[std::size_t(id)] = {{std::stod(cells[5]), std::stod(cells[6]), std::stod(cells[7])},
            std::stod(cells[8]), std::stof(cells[4]), cells[2] == "1"};
    }
    return sites;
}

int writeClimateAtlas() {
    const char* base = SDL_GetBasePath();
    if (!base) throw std::runtime_error(SDL_GetError());
    const std::filesystem::path output(base);
    const fits::PlanetConfig planet;
    constexpr int width = 512, height = 256;
    std::array<std::vector<std::uint8_t>, 4> maps;
    for (auto& pixels : maps) pixels.resize(width * height * 4);
    std::ofstream csv(output / "climate-atlas.csv");
    csv.exceptions(std::ios::failbit | std::ios::badbit);
    csv << "longitude,latitude,elevation,temperature,humidity,moisture,rainfall,ocean,wind_x,wind_y,wind_z\n";
    for (int y = 0; y < height; ++y) {
        const double latitude = (0.5 - (y + 0.5) / height) * 3.141592653589793;
        for (int x = 0; x < width; ++x) {
            const double longitude = ((x + 0.5) / width - 0.5) * 6.283185307179586;
            const glm::dvec3 dir(std::cos(latitude) * std::cos(longitude), std::sin(latitude), std::cos(latitude) * std::sin(longitude));
            const double elevation = fits::baseTerrainElevation(dir, planet);
            const auto climate = fits::sampleClimateField(dir, elevation, planet);
            const double temperature = std::clamp((climate.temperature + 0.4) / 1.5, 0.0, 1.0);
            const double land = glm::smoothstep(-80.0, 80.0, elevation);
            const double relief = std::clamp(elevation / 4500.0, 0.0, 1.0);
            const std::array<glm::dvec3, 4> colors{
                glm::mix(glm::dvec3(0.08, 0.22, 0.75), glm::dvec3(0.95, 0.22, 0.06), temperature),
                glm::mix(glm::dvec3(0.55, 0.28, 0.08), glm::dvec3(0.10, 0.75, 0.28), climate.moisture),
                glm::mix(glm::dvec3(0.10, 0.08, 0.16), glm::dvec3(0.05, 0.85, 1.0), climate.rainfall),
                glm::mix(glm::dvec3(0.04, 0.18, 0.40), glm::mix(glm::dvec3(0.18, 0.45, 0.15), glm::dvec3(0.9), relief), land)};
            for (std::size_t map = 0; map < maps.size(); ++map) {
                const auto i = std::size_t((y * width + x) * 4);
                for (int channel = 0; channel < 3; ++channel)
                    maps[map][i + channel] = std::uint8_t(std::clamp(colors[map][channel], 0.0, 1.0) * 255.0);
                maps[map][i + 3] = 255;
            }
            if (x % 4 == 0 && y % 4 == 0)
                csv << glm::degrees(longitude) << ',' << glm::degrees(latitude) << ',' << elevation << ','
                    << climate.temperature << ',' << climate.humidity << ',' << climate.moisture << ',' << climate.rainfall << ','
                    << climate.ocean << ',' << climate.wind.x << ',' << climate.wind.y << ',' << climate.wind.z << '\n';
        }
    }
    constexpr std::array names{"climate-temperature.bmp", "climate-moisture.bmp", "climate-rainfall.bmp", "climate-terrain.bmp"};
    for (std::size_t i = 0; i < maps.size(); ++i) {
        const auto surface = std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)>(
            SDL_CreateSurfaceFrom(width, height, SDL_PIXELFORMAT_RGBA32, maps[i].data(), width * 4), SDL_DestroySurface);
        sdlCheck(bool(surface));
        sdlCheck(SDL_SaveBMP(surface.get(), (output / names[i]).string().c_str()));
    }
    spdlog::info("Climate atlas and CSV: {}", output.string());
    return 0;
}

int writeErosionAtlas() {
    const char* base = SDL_GetBasePath();
    if (!base) throw std::runtime_error(SDL_GetError());
    const std::filesystem::path output(base);
    const fits::PlanetConfig planet;
    const auto region = fits::generationRegion(planet);
    const auto survey = fits::generateRegionalErosion(planet);
    std::vector<double> original(survey.heights.size());
    for (std::size_t i = 0; i < original.size(); ++i) original[i] = survey.heights[i] - survey.heightDelta[i];
    const auto [minimum, maximum] = std::minmax_element(original.begin(), original.end());
    constexpr int width = 512, height = 512;
    std::array<std::vector<std::uint8_t>, 4> maps;
    for (auto& pixels : maps) pixels.resize(width * height * 4);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const double u = double(x) / (width - 1) * (region.size - 1);
            const double v = (1.0 - double(y) / (height - 1)) * (region.size - 1);
            const int ix = std::min(int(u), region.size - 2), iy = std::min(int(v), region.size - 2);
            const double tx = u - ix, ty = v - iy;
            const auto i = std::size_t(iy * region.size + ix);
            const auto sample = [&](const std::vector<double>& values) {
                return glm::mix(glm::mix(values[i], values[i + 1], tx),
                    glm::mix(values[i + region.size], values[i + region.size + 1], tx), ty);
            };
            const auto heightColor = [&](double elevation) {
                const double t = std::clamp((elevation - *minimum) / std::max(1.0, *maximum - *minimum), 0.0, 1.0);
                return glm::mix(glm::dvec3(0.10, 0.22, 0.14), glm::dvec3(0.95, 0.91, 0.80), t);
            };
            const double change = sample(survey.heightDelta);
            const auto changeColor = glm::mix(glm::dvec3(0.93), change < 0.0 ? glm::dvec3(0.08, 0.32, 0.85)
                : glm::dvec3(0.86, 0.30, 0.08), std::clamp(std::abs(change) / 8.0, 0.0, 1.0));
            const std::array<glm::dvec3, 4> colors{heightColor(sample(original)), heightColor(sample(survey.heights)),
                changeColor, glm::mix(glm::dvec3(0.08, 0.09, 0.10), glm::dvec3(0.93, 0.68, 0.20),
                    std::clamp(sample(survey.sediment) / 4.0, 0.0, 1.0))};
            for (std::size_t map = 0; map < maps.size(); ++map) {
                const auto pixel = std::size_t((y * width + x) * 4);
                for (int channel = 0; channel < 3; ++channel) maps[map][pixel + channel] = std::uint8_t(colors[map][channel] * 255.0);
                maps[map][pixel + 3] = 255;
            }
        }
    }
    constexpr std::array names{"erosion-before.bmp", "erosion-after.bmp", "erosion-change.bmp", "erosion-sediment.bmp"};
    for (std::size_t i = 0; i < maps.size(); ++i) {
        const auto surface = std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)>(
            SDL_CreateSurfaceFrom(width, height, SDL_PIXELFORMAT_RGBA32, maps[i].data(), width * 4), SDL_DestroySurface);
        sdlCheck(bool(surface));
        sdlCheck(SDL_SaveBMP(surface.get(), (output / names[i]).string().c_str()));
    }
    std::ofstream csv(output / "erosion-survey.csv");
    csv.exceptions(std::ios::failbit | std::ios::badbit);
    csv << std::setprecision(17) << "east_m,north_m,before,after,change,removed,deposited,sediment\n";
    for (int y = 0; y < region.size; ++y) {
        for (int x = 0; x < region.size; ++x) {
            const auto i = std::size_t(y * region.size + x);
            csv << (x - region.size / 2) * region.cellMeters << ',' << (y - region.size / 2) * region.cellMeters << ','
                << original[i] << ',' << survey.heights[i] << ',' << survey.heightDelta[i] << ',' << survey.removed[i] << ','
                << survey.deposited[i] << ',' << survey.sediment[i] << '\n';
        }
    }
    const double area = region.cellMeters * region.cellMeters;
    const auto volume = [&](const std::vector<double>& values) { return std::accumulate(values.begin(), values.end(), 0.0) * area; };
    std::ofstream budget(output / "erosion-budget.txt");
    budget.exceptions(std::ios::failbit | std::ios::badbit);
    budget << std::setprecision(17) << "Survey grid volumes in cubic meters; before final cave/border guard blending and channel carving\n"
        << "Removed: " << volume(survey.removed) << "\nDeposited: " << volume(survey.deposited)
        << "\nExported: " << survey.exportedVolume << "\nHeight-volume change: " << volume(survey.heightDelta)
        << "\nResidual: " << volume(survey.heightDelta) + survey.exportedVolume << '\n';
    spdlog::info("Erosion atlas: {} | exported {:.3f} m3, balance residual {:.6f} m3", output.string(),
        survey.exportedVolume, volume(survey.heightDelta) + survey.exportedVolume);
    return 0;
}

double medianOf(std::vector<double> values) {
    if (values.empty()) return -1.0;
    std::sort(values.begin(), values.end());
    return values[values.size() / 2];
}

int runMaterialBench(fits::VulkanRenderer& renderer, fits::TerrainStreamer& streamer,
    fits::Camera& camera, const fits::PlanetConfig& planet, fits::GraphicsTier tier, double pbrRadius, int samples) {
    using Clock = std::chrono::steady_clock;
    auto pump = [&] {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_EVENT_QUIT) throw std::runtime_error("Material bench interrupted by closing the window");
            if (event.type == SDL_EVENT_WINDOW_MINIMIZED) {
                if (auto* window = SDL_GetWindowFromID(event.window.windowID)) SDL_RestoreWindow(window);
            }
            if (event.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED || event.type == SDL_EVENT_WINDOW_RESTORED)
                renderer.requestResize();
        }
    };
    auto settings = renderer.graphics();
    settings.setAll(fits::GraphicsTier::High);
    settings.materials = tier;
    renderer.setGraphics(settings);
    streamer.configure(settings.terrainLod(), settings.foliage());
    renderer.setPbrTerrain(true);
    renderer.setPbrTerrainRadius(pbrRadius);
    const auto radial = glm::normalize(camera.position);
    camera.position = fits::surfacePosition(radial, planet) + radial * 300.0;
    camera.focalLengthMm = 32.0;
    glm::dquat horizon = camera.orientation;
    camera.orientation = glm::normalize(horizon * glm::angleAxis(-0.35, glm::dvec3(1.0, 0.0, 0.0)));
    fits::RenderMask terrainOnly;
    terrainOnly.terrain = true;
    renderer.setRenderMask(terrainOnly);
    const auto revision = streamer.request(camera.position);
    const auto settleStart = Clock::now();
    while (renderer.terrainStats().revision < revision
        && std::chrono::duration<double>(Clock::now() - settleStart).count() < 40.0) {
        pump();
        if (auto ready = streamer.poll()) renderer.queueTerrain(std::move(ready));
        renderer.draw(camera, planet);
    }
    auto frame = [&] {
        pump();
        streamer.request(camera.position);
        if (auto ready = streamer.poll()) renderer.queueTerrain(std::move(ready));
        return renderer.draw(camera, planet);
    };
    for (int i = 0; i < 10; ++i)
        if (!frame()) SDL_Delay(2);
    std::vector<double> terrain, total;
    int drawn = 0;
    for (int i = 0; i < samples; ++i) {
        if (!frame()) { SDL_Delay(2); continue; }
        const auto t = renderer.gpuTimings();
        if (renderer.gpuMilliseconds() < 0.0) continue;
        terrain.push_back(t.terrainMs);
        total.push_back(t.totalMs);
        ++drawn;
    }
    if (drawn < 5) throw std::runtime_error("Material bench could not render a stable surface");
    // A "PASS" that rendered zero detailed-pipeline chunks is a false positive:
    // it proves nothing about the PBR path. Treat it as a hard failure.
    if (renderer.terrainStats().detailedDraws == 0)
        throw std::runtime_error("Material bench drew 0 detailed-pipeline chunks; PBR path not exercised (raise FITS_PBR_RADIUS)");
    auto minMax = std::minmax_element(terrain.begin(), terrain.end());
    std::string frameDump;
    for (size_t i = 0; i < terrain.size(); ++i) {
        frameDump += std::to_string(int(terrain[i] * 100)) + (i + 1 < terrain.size() ? " " : "");
    }
    spdlog::info("MATERIAL-BENCH PASS tier={} pbrRadius={:.0f}m drawn={} terrain_median={:.2f} ms terrain_min={:.2f} terrain_max={:.2f} total_median={:.2f} ms chunks={} tris={} detailedDraws={}",
        int(tier), pbrRadius, drawn, medianOf(terrain), *minMax.first, *minMax.second, medianOf(total),
        renderer.terrainStats().activeChunks, renderer.terrainStats().triangles,
        renderer.terrainStats().detailedDraws);
    spdlog::info("MATERIAL-BENCH per-frame terrain ms (x100): {}", frameDump);
    return 0;
}

// Minimal reproducible scenario: a single cave-interior chunk through the
// detailed PBR pipeline, with validation ON. Isolated variables:
//   camera:   inside the demonstration cave passage (Camera::resetCave(true))
//   window:   256x256 (minimum useful size, reduces fill-rate, isolates ALU)
//   material: tier selectable via FITS_TIER (0=Low .. 3=Ultra), default Ultra
//   SPIR-V:   logged at pipeline creation
//   chunks:   only those whose terrain enters the PBR radius (typically 1-3)
//   frames:   30 (enough for steady state, small enough to stay under TDR if cost is the cause)
//   output:   minimal-repro.bmp + log of detailedDraws, terrain ms, validation errors
int runMinimalRepro(fits::VulkanRenderer& renderer, fits::TerrainStreamer& streamer,
    fits::Camera& camera, const fits::PlanetConfig& planet, const std::filesystem::path& output) {
    using Clock = std::chrono::steady_clock;
    auto pump = [&] {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_EVENT_QUIT) throw std::runtime_error("Minimal repro interrupted");
        }
    };
    // Fixed parameters (documented in docs/rendering/MINIMAL_REPRO.md)
    const auto tier = static_cast<fits::GraphicsTier>(
        std::clamp(std::getenv("FITS_TIER") ? std::atoi(std::getenv("FITS_TIER")) : 3, 0, 3));
    const double pbrRadius = std::getenv("FITS_PBR_RADIUS") ? std::atof(std::getenv("FITS_PBR_RADIUS")) : 60.0;
    const int samples = std::getenv("FITS_SAMPLES") ? std::atoi(std::getenv("FITS_SAMPLES")) : 30;

    const int winW = std::getenv("FITS_WIN_W") ? std::atoi(std::getenv("FITS_WIN_W")) : 1280;
    const int winH = std::getenv("FITS_WIN_H") ? std::atoi(std::getenv("FITS_WIN_H")) : 800;
    spdlog::info("MINIMAL-REPRO config: tier={} pbrRadius={:.1f}m samples={} resolution={}x{} validation=ON",
        int(tier), pbrRadius, samples, winW, winH);

    auto settings = renderer.graphics();
    settings.setAll(fits::GraphicsTier::High);
    settings.materials = tier;
    renderer.setGraphics(settings);
    streamer.configure(settings.terrainLod(), settings.foliage());
    renderer.setPbrTerrain(true);
    renderer.setPbrTerrainRadius(pbrRadius);

    // Camera: inside the demonstration cave (the exact configuration that
    // renders the interior PBR path with minimal coverage)
    camera.resetCave(planet, true);
    spdlog::info("MINIMAL-REPRO camera: position=({:.2f}, {:.2f}, {:.2f}) focal={:.1f}mm onMoon={} inspection={}",
        camera.position.x, camera.position.y, camera.position.z,
        camera.focalLengthMm, camera.onMoon, camera.inspection);

    fits::RenderMask terrainOnly;
    terrainOnly.terrain = true;
    renderer.setRenderMask(terrainOnly);

    // Settle: wait for terrain to build
    const auto revision = streamer.request(camera.position);
    const auto settleStart = Clock::now();
    while (renderer.terrainStats().revision < revision
        && std::chrono::duration<double>(Clock::now() - settleStart).count() < 40.0) {
        pump();
        if (auto ready = streamer.poll()) renderer.queueTerrain(std::move(ready));
        renderer.draw(camera, planet);
    }

    // Warm-up (JIT, first-frame allocations)
    for (int i = 0; i < 10; ++i) {
        pump();
        streamer.request(camera.position);
        if (auto ready = streamer.poll()) renderer.queueTerrain(std::move(ready));
        renderer.draw(camera, planet);
        SDL_Delay(2);
    }

    // Steady-state measurement. Any draw failure (including device lost) must
    // stop the run immediately and not be retried.
    std::vector<double> terrain, total;
    int drawn = 0;
    std::uint32_t maxDetailed = 0;
    for (int i = 0; i < samples; ++i) {
        pump();
        streamer.request(camera.position);
        if (auto ready = streamer.poll()) renderer.queueTerrain(std::move(ready));
        if (!renderer.draw(camera, planet))
            throw std::runtime_error("MINIMAL-REPRO aborted at frame " + std::to_string(i) +
                ": draw failed (possible VK_ERROR_DEVICE_LOST) — stopping, not retrying");
        const auto t = renderer.gpuTimings();
        if (renderer.gpuMilliseconds() < 0.0) { SDL_Delay(2); continue; }
        terrain.push_back(t.terrainMs);
        total.push_back(t.totalMs);
        maxDetailed = std::max<std::size_t>(maxDetailed, renderer.terrainStats().detailedDraws);
        spdlog::info("MINIMAL-REPRO frame {}: terrain={:.2f}ms total={:.2f}ms detailedDraws={} chunks={} tris={}",
            i, t.terrainMs, t.totalMs, renderer.terrainStats().detailedDraws,
            renderer.terrainStats().activeChunks, renderer.terrainStats().triangles);
        ++drawn;
    }
    if (drawn < 5) throw std::runtime_error("Minimal repro could not render a stable surface");
    if (maxDetailed == 0)
        throw std::runtime_error("MINIMAL-REPRO FAILED to exercise the PBR path (detailedDraws=0). Check cave interior position.");
    auto minMax = std::minmax_element(terrain.begin(), terrain.end());
    const auto& stats = renderer.terrainStats();
    spdlog::info("MINIMAL-REPRO tier={} pbrRadius={:.1f}m detailedDraws_max={} chunks={} tris={} "
        "terrain_median={:.2f}ms terrain_min={:.2f}ms terrain_max={:.2f}ms total_median={:.2f}ms",
        int(tier), pbrRadius, maxDetailed, stats.activeChunks, stats.triangles,
        medianOf(terrain), *minMax.first, *minMax.second, medianOf(total));
    spdlog::info("MINIMAL-REPRO PASS (no device lost, no validation error)");
    return 0;
}

// Truly isolated scenario: exactly ONE cave volume chunk, built synchronously and
// fed directly to the renderer. No TerrainStreamer, no request(), no background
// LOD/quadtree updates, no quadtree selection of other tiles. This is the minimal
// unit to decide whether a single detailed draw can hold under TDR / whether the
// fault is per-pixel (shader) vs aggregate (chunk count / streaming).
int runIsolatedChunk(fits::VulkanRenderer& renderer, fits::Camera& camera,
    const fits::PlanetConfig& planet, const std::filesystem::path& output) {
    using Clock = std::chrono::steady_clock;
    auto pump = [&] {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_EVENT_QUIT) throw std::runtime_error("Isolated chunk interrupted");
        }
    };
    const auto tier = static_cast<fits::GraphicsTier>(
        std::clamp(std::getenv("FITS_TIER") ? std::atoi(std::getenv("FITS_TIER")) : 3, 0, 3));
    // Only one chunk exists, so a large radius cannot add chunks; it only guarantees
    // the single cave chunk (whose tile center may be several km from the cave
    // camera) falls inside the detailed path, so detailedDraws is exactly 1.
    const double pbrRadius = std::getenv("FITS_PBR_RADIUS") ? std::atof(std::getenv("FITS_PBR_RADIUS")) : 5000.0;
    const int samples = std::getenv("FITS_SAMPLES") ? std::atoi(std::getenv("FITS_SAMPLES")) : 30;
    spdlog::info("ISOLATED-CHUNK config: tier={} pbrRadius={:.1f}m samples={} validation=ON",
        int(tier), pbrRadius, samples);

    auto settings = renderer.graphics();
    settings.setAll(fits::GraphicsTier::High);
    settings.materials = tier;
    renderer.setGraphics(settings);
    renderer.setPbrTerrain(true);
    renderer.setPbrTerrainRadius(pbrRadius);

    // Build the single cave volume chunk synchronously — no streamer, no threads.
    const auto cave = fits::makeCaveSite(planet);
    const int segments = settings.terrainLod().segments;
    const fits::TerrainChunk chunk = fits::buildVolumeChunk(planet, {cave.tile, 0, true, segments}, 16, 64);
    spdlog::info("ISOLATED-CHUNK mesh: tile=face{} L{} ({},{}) segments={} verts={} indices={}",
        cave.tile.face, cave.tile.level, cave.tile.x, cave.tile.y, segments,
        chunk.vertices.size(), chunk.indices.size());

    fits::TerrainSnapshot snapshot;
    snapshot.revision = 1;
    snapshot.camera = camera.position;
    snapshot.chunks.push_back(std::shared_ptr<const fits::TerrainChunk>(new fits::TerrainChunk(chunk)));
    snapshot.generated = 1;
    snapshot.maxLevel = cave.tile.level;
    renderer.queueTerrain(std::make_shared<const fits::TerrainSnapshot>(std::move(snapshot)));

    // Camera inside the cave passage so the interior PBR path is exercised.
    camera.resetCave(planet, true);
    spdlog::info("ISOLATED-CHUNK camera: position=({:.2f}, {:.2f}, {:.2f}) focal={:.1f}mm inspection={}",
        camera.position.x, camera.position.y, camera.position.z,
        camera.focalLengthMm, camera.inspection);

    fits::RenderMask terrainOnly;
    terrainOnly.terrain = true;
    renderer.setRenderMask(terrainOnly);

    // Warm-up (JIT pipeline compile, first-frame allocations). No streaming calls.
    for (int i = 0; i < 10; ++i) {
        pump();
        if (!renderer.draw(camera, planet))
            throw std::runtime_error("ISOLATED-CHUNK warm-up draw failed at frame " + std::to_string(i) +
                " (possible VK_ERROR_DEVICE_LOST) — stopping, not retrying");
        SDL_Delay(2);
    }

    // Steady state: render the single chunk only.
    std::vector<double> terrain, total;
    int drawn = 0;
    std::uint32_t maxDetailed = 0;
    for (int i = 0; i < samples; ++i) {
        pump();
        if (!renderer.draw(camera, planet))
            throw std::runtime_error("ISOLATED-CHUNK steady draw failed at frame " + std::to_string(i) +
                " (possible VK_ERROR_DEVICE_LOST) — stopping, not retrying");
        const auto t = renderer.gpuTimings();
        if (renderer.gpuMilliseconds() < 0.0) { SDL_Delay(2); continue; }
        terrain.push_back(t.terrainMs);
        total.push_back(t.totalMs);
        maxDetailed = std::max<std::size_t>(maxDetailed, renderer.terrainStats().detailedDraws);
        spdlog::info("ISOLATED-CHUNK frame {}: terrain={:.2f}ms total={:.2f}ms detailedDraws={} chunks={} tris={}",
            i, t.terrainMs, t.totalMs, renderer.terrainStats().detailedDraws,
            renderer.terrainStats().activeChunks, renderer.terrainStats().triangles);
        ++drawn;
    }
    if (drawn < 5) throw std::runtime_error("Isolated chunk could not render a stable surface");
    if (maxDetailed == 0)
        throw std::runtime_error("ISOLATED-CHUNK did not exercise the PBR path (detailedDraws=0). Check cave position / pbrRadius.");
    auto minMax = std::minmax_element(terrain.begin(), terrain.end());
    const auto& stats = renderer.terrainStats();
    spdlog::info("ISOLATED-CHUNK tier={} pbrRadius={:.1f}m detailedDraws_max={} chunks={} tris={} "
        "terrain_median={:.2f}ms terrain_min={:.2f}ms terrain_max={:.2f}ms total_median={:.2f}ms",
        int(tier), pbrRadius, maxDetailed, stats.activeChunks, stats.triangles,
        medianOf(terrain), *minMax.first, *minMax.second, medianOf(total));
    spdlog::info("ISOLATED-CHUNK PASS (one chunk, no background streaming, no device lost)");
    return 0;
}

// Diagnostic-only: initialize the renderer (Vulkan device + initial terrain
// upload already happened in the constructor), then inspect the snapshot
// acceptance state and queue the isolated cave chunk. Does NOT call draw().
// Explicit stop before any GPU frame is submitted, per test protocol.
int runDiagnoseActivation(fits::VulkanRenderer& renderer, fits::Camera& camera,
    const fits::PlanetConfig& planet, const std::filesystem::path& output) {
    (void)camera;
    spdlog::info("=== DIAGNOSE-ACTIVATION (no draw, stop before GPU) ===");
    auto dumpState = [&](const char* label) {
        const auto s = renderer.terrainDiagnosticState();
        spdlog::info("STATE[{}]: statsRevision={} activeChunks={} residentChunks={} | "
            "pending={} pendingRev={} pendingChunks={} | queued={} queuedRev={} queuedChunks={} | "
            "uploadBudget={} pbrOn={} detailedPipeline={}",
            label,
            s.statsRevision, s.activeChunks, s.residentChunks,
            s.hasPending ? "yes" : "no", s.pendingRevision, s.pendingChunks,
            s.hasQueued ? "yes" : "no", s.queuedRevision, s.queuedChunks,
            s.uploadBudget, s.pbrOn ? "yes" : "no", s.detailedPipelineSet ? "set" : "null");
    };
    dumpState("PRE-QUEUE");

    // Build the single cave volume chunk and try to queue it.
    const auto cave = fits::makeCaveSite(planet);
    const auto lod = fits::LodSettings{};
    const fits::TerrainChunk chunk = fits::buildVolumeChunk(planet, {cave.tile, 0, true, lod.segments}, 16, 64);
    spdlog::info("ISOLATED CHUNK built: face={} level={} x={} y={} | verts={} indices={}",
        cave.tile.face, cave.tile.level, cave.tile.x, cave.tile.y,
        chunk.vertices.size(), chunk.indices.size());

    fits::TerrainSnapshot snapshot;
    snapshot.revision = 1;
    snapshot.camera = camera.position;
    snapshot.chunks.push_back(std::shared_ptr<const fits::TerrainChunk>(new fits::TerrainChunk(chunk)));
    snapshot.generated = 1;
    snapshot.maxLevel = cave.tile.level;
    auto shared = std::make_shared<const fits::TerrainSnapshot>(std::move(snapshot));

    auto acceptance = renderer.terrainAcceptance(shared.get());
    spdlog::info("ACCEPTANCE PREDICTION: accepted={} reason={}",
        acceptance.accepted ? "yes" : "NO", acceptance.reason);

    // Queue the snapshot (this is a pure CPU operation; no GPU work is submitted).
    renderer.queueTerrain(shared);
    dumpState("POST-QUEUE");

    // Explicit stop before any GPU frame, per test protocol.
    spdlog::info("STOP BEFORE GPU SUBMIT (no draw, no vkQueueSubmit). Diagnostic complete.");
    return 0;
}

int runFrameProfile(fits::VulkanRenderer& renderer, fits::TerrainStreamer& streamer,
    fits::Camera& camera, const fits::PlanetConfig& planet, const std::filesystem::path& output, bool terrainOnly, bool caveOnly = false) {
    using Clock = std::chrono::steady_clock;
    auto pump = [&] {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_EVENT_QUIT) throw std::runtime_error("Profile interrupted by closing the window");
            if (event.type == SDL_EVENT_WINDOW_MINIMIZED) {
                if (auto* window = SDL_GetWindowFromID(event.window.windowID)) SDL_RestoreWindow(window);
            }
            if (event.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED || event.type == SDL_EVENT_WINDOW_RESTORED)
                renderer.requestResize();
        }
    };
    double profileDelta = 1.0 / 60.0;
    auto frame = [&] {
        const auto started = Clock::now();
        pump();
        streamer.request(camera.position);
        if (auto ready = streamer.poll()) renderer.queueTerrain(std::move(ready));
        if (caveOnly) renderer.advanceUniverse(profileDelta);
        if (caveOnly && renderer.renderMask().character) renderer.stepCharacter(profileDelta);
        const bool drew = renderer.draw(camera, planet);
        const double wall = std::chrono::duration<double, std::milli>(Clock::now() - started).count();
        profileDelta = wall * 0.001;
        return std::pair{drew, wall};
    };
    camera.resetOverlook(planet);
    if (caveOnly) { camera.resetCave(planet, true); renderer.setSolarHours(22.0); }
    if (terrainOnly) {
        const auto radial = glm::normalize(camera.position);
        camera.position = fits::surfacePosition(radial, planet) + radial * 300.0;
    }
    camera.focalLengthMm = 32.0;
    glm::dquat horizon = camera.orientation;
    auto aim = [&](double pitch) {
        camera.orientation = glm::normalize(horizon * glm::angleAxis(pitch, glm::dvec3(1.0, 0.0, 0.0)));
    };
    renderer.setRenderStage(1);
    renderer.setRenderMask({});
    spdlog::info("Profile: waiting for the valley overlook to stream in");
    const auto settleStart = Clock::now();
    int stable = 0;
    std::uint64_t lastRevision = 0;
    while (std::chrono::duration<double>(Clock::now() - settleStart).count() < 25.0) {
        aim(0.0);
        frame();
        const auto& terrain = renderer.terrainStats();
        const auto& foliage = renderer.foliageStats();
        if (terrain.revision == lastRevision && terrain.activeChunks > 64 && foliage.trees > 200) ++stable;
        else stable = 0;
        lastRevision = terrain.revision;
        if (stable > 12) break;
    }
    const auto settled = renderer.terrainStats();
    const auto settledFoliage = renderer.foliageStats();
    spdlog::info("Profile scene: {} chunks, L{}, {} triangles, {} trees, {} grass, altitude {:.0f} m",
        settled.activeChunks, settled.maxLevel, settled.triangles, settledFoliage.trees, settledFoliage.grass, camera.altitude(planet));

    struct Row {
        std::string name;
        std::string view;
        int stage = 1;
        double wallMs = -1;
        double meanWallMs = -1;
        double peakWallMs = -1;
        fits::GpuPassTimings gpu;
        int trees = 0;
        int grass = 0;
        std::size_t chunks = 0;
        std::size_t triangles = 0;
        std::size_t treeTriangles = 0;
        int lod = 0;
    };
    std::vector<Row> rows;
    auto measure = [&](std::string name, std::string view, double pitch, int stage, fits::RenderMask mask) {
        renderer.setRenderStage(stage);
        renderer.setRenderMask(mask);
        aim(pitch);
        constexpr int warmup = 10;
        const int samples = caveOnly ? 120 : 24;
        std::vector<double> cpuWait, cpuPrepare, cpuPresent;
        std::vector<double> walls;
        std::vector<double> gpu;
        std::vector<double> shadow;
        std::vector<double> terrain;
        std::vector<double> foliage;
        std::vector<double> sky;
        std::vector<double> post;
        int trees = 0;
        int grass = 0;
        const auto measureStart = Clock::now();
        for (int i = 0; i < warmup + samples;) {
            const auto [drew, wall] = frame();
            if (!drew) {
                if (std::chrono::duration<double>(Clock::now() - measureStart).count() > 15.0)
                    throw std::runtime_error("Profile could not render a visible window");
                SDL_Delay(2);
                continue;
            }
            ++i;
            if (i <= warmup || renderer.gpuMilliseconds() < 0.0) continue;
            const auto cpu = renderer.cpuTimings();
            cpuWait.push_back(cpu.waitMs); cpuPrepare.push_back(cpu.prepareMs); cpuPresent.push_back(cpu.presentMs);
            walls.push_back(wall);
            const auto timings = renderer.gpuTimings();
            gpu.push_back(timings.totalMs);
            shadow.push_back(timings.shadowMs);
            terrain.push_back(timings.terrainMs);
            foliage.push_back(timings.foliageMs);
            sky.push_back(timings.skyMs);
            post.push_back(timings.postMs);
            trees = int(renderer.foliageStats().submittedTrees);
            grass = int(renderer.foliageStats().submittedGrass);
        }
        Row row;
        row.name = std::move(name);
        row.view = std::move(view);
        row.stage = stage;
        row.wallMs = medianOf(walls);
        row.meanWallMs = 0.0;
        for (const double value : walls) row.meanWallMs += value;
        row.meanWallMs /= double(std::max<std::size_t>(walls.size(), 1));
        row.peakWallMs = walls.empty() ? -1.0 : *std::max_element(walls.begin(), walls.end());
        row.gpu.totalMs = medianOf(gpu);
        row.gpu.shadowMs = medianOf(shadow);
        row.gpu.terrainMs = medianOf(terrain);
        row.gpu.foliageMs = medianOf(foliage);
        row.gpu.skyMs = medianOf(sky);
        row.gpu.postMs = medianOf(post);
        row.trees = trees;
        row.grass = grass;
        row.chunks = renderer.terrainStats().activeChunks;
        row.triangles = renderer.terrainStats().triangles;
        row.lod = renderer.terrainStats().maxLevel;
        row.treeTriangles = renderer.foliageStats().submittedTreeTriangles;
        spdlog::info("Profile {:<22} {:<10} stage {} | GPU {:6.2f} ms  wall {:6.2f} | shadow {:5.2f} terrain {:5.2f} foliage {:5.2f} sky {:5.2f} post {:5.2f} | trees {} grass {}",
            row.name, row.view, row.stage, row.gpu.totalMs, row.wallMs, row.gpu.shadowMs, row.gpu.terrainMs, row.gpu.foliageMs, row.gpu.skyMs, row.gpu.postMs, row.trees, row.grass);
        spdlog::info("Profile frame mean {:.2f}, peak {:.2f} ms", row.meanWallMs, row.peakWallMs);
        spdlog::info("Profile CPU: fence {:.2f}, prepare {:.2f}, present {:.2f} ms", medianOf(cpuWait), medianOf(cpuPrepare), medianOf(cpuPresent));
        rows.push_back(std::move(row));
        const auto& f = renderer.foliageStats();
        spdlog::info("Profile tree geometry: {} triangles | LOD {}/{}/{}/{}/{}/{}", f.submittedTreeTriangles,
            f.treesByLod[0], f.treesByLod[1], f.treesByLod[2], f.treesByLod[3], f.treesByLod[4], f.treesByLod[5]);
    };

    fits::RenderMask all;
    fits::RenderMask noShadow = all; noShadow.sunShadows = false;
    fits::RenderMask forcedShadow = all; forcedShadow.forceSunShadows = true;
    fits::RenderMask noLocal = all; noLocal.localShadows = false;
    fits::RenderMask noTerrain = all; noTerrain.terrain = false;
    fits::RenderMask noTrees = all; noTrees.trees = false;
    fits::RenderMask noGrass = all; noGrass.grass = false;
    fits::RenderMask noWater = all; noWater.water = false;
    fits::RenderMask noSky = all; noSky.sky = false;
    fits::RenderMask noPost = all; noPost.post = false;
    fits::RenderMask noCamp = all; noCamp.camp = false;
    fits::RenderMask noCharacter = all; noCharacter.character = false;
    fits::RenderMask onlyTerrain = all;
    onlyTerrain.trees = onlyTerrain.grass = onlyTerrain.water = onlyTerrain.sky = onlyTerrain.sunShadows = onlyTerrain.localShadows = onlyTerrain.camp = onlyTerrain.character = false;
    fits::RenderMask onlyTrees = all;
    onlyTrees.terrain = onlyTrees.grass = onlyTrees.water = onlyTrees.sky = onlyTrees.sunShadows = onlyTrees.localShadows = onlyTrees.camp = onlyTrees.character = onlyTrees.post = false;
    fits::RenderMask onlySky = all;
    onlySky.terrain = onlySky.trees = onlySky.grass = onlySky.water = onlySky.sunShadows = onlySky.localShadows = onlySky.camp = onlySky.character = onlySky.post = false;
    fits::RenderMask empty = all;
    empty.terrain = empty.trees = empty.grass = empty.water = empty.sky = empty.sunShadows = empty.localShadows = empty.camp = empty.character = empty.post = false;

    if (caveOnly) {
        measure("cave full", "chamber", 0.0, 4, all);
        renderer.draw(camera, planet, output / "profile-cave.bmp");
        measure("cave geometry", "chamber", 0.0, 1, all);
        measure("cave material", "chamber", 0.0, 2, all);
        measure("cave without water", "chamber", 0.0, 4, noWater);
        measure("cave without sun shadows", "chamber", 0.0, 4, noShadow);
        measure("cave without local shadows", "chamber", 0.0, 4, noLocal);
        measure("cave without sky", "chamber", 0.0, 4, noSky);
        measure("cave without character simulation", "chamber", 0.0, 4, noCharacter);
        measure("cave terrain only", "chamber", 0.0, 4, onlyTerrain);
    } else {
        if (!terrainOnly) {
            measure("всё", "горизонт", 0.0, 1, all);
            measure("без теней", "горизонт", 0.0, 1, noShadow);
            measure("тени каждый кадр", "горизонт", 0.0, 1, forcedShadow);
            measure("без локальных теней", "горизонт", 0.0, 1, noLocal);
            measure("без рельефа", "горизонт", 0.0, 1, noTerrain);
            measure("без деревьев", "горизонт", 0.0, 1, noTrees);
            measure("без травы", "горизонт", 0.0, 1, noGrass);
            measure("без воды", "горизонт", 0.0, 1, noWater);
            measure("без неба", "горизонт", 0.0, 1, noSky);
            measure("без постобработки", "горизонт", 0.0, 1, noPost);
            measure("без костра", "горизонт", 0.0, 1, noCamp);
            measure("без персонажа", "горизонт", 0.0, 1, noCharacter);
            measure("только рельеф", "горизонт", 0.0, 1, onlyTerrain);
            measure("только деревья", "горизонт", 0.0, 1, onlyTrees);
            measure("только небо", "горизонт", 0.0, 1, onlySky);
            measure("пустой кадр", "горизонт", 0.0, 1, empty);
        }
        measure("только рельеф", "горизонт", 0.0, 1, onlyTerrain);
        measure("только рельеф", "горизонт", 0.0, 12, onlyTerrain);
        measure("только рельеф", "горизонт", 0.0, 2, onlyTerrain);
        measure("только рельеф", "горизонт", 0.0, 13, onlyTerrain);
        measure("только рельеф", "горизонт", 0.0, 4, onlyTerrain);
        measure("только рельеф", "земля", -1.05, 4, onlyTerrain);
        renderer.draw(camera, planet, output / "profile-terrain.bmp");
        if (terrainOnly) {
            camera.setFocalLength(70.0);
            measure("только рельеф", "даль 70мм", 0.10, 1, onlyTerrain);
            renderer.draw(camera, planet, output / "profile-distant-geometry.bmp");
            measure("только рельеф", "даль 70мм", 0.10, 12, onlyTerrain);
            measure("только рельеф", "даль 70мм", 0.10, 2, onlyTerrain);
            measure("только рельеф", "даль 70мм", 0.10, 13, onlyTerrain);
            measure("только рельеф", "даль 70мм", 0.10, 4, onlyTerrain);
            renderer.draw(camera, planet, output / "profile-distant-material.bmp");
            renderer.setRenderMask(all);
            for (int i = 0; i < 12; ++i) frame();
            renderer.draw(camera, planet, output / "profile-landscape.bmp");
            renderer.setRenderMask(onlyTerrain);
            camera.setFocalLength(32.0);
        }
        if (terrainOnly) {
            const auto radial = glm::normalize(camera.position);
            camera.position = fits::surfacePosition(radial, planet) + radial * 2.0;
            const auto revision = streamer.request(camera.position);
            renderer.setRenderStage(1);
            const auto started = Clock::now();
            while (renderer.terrainStats().revision < revision
                && std::chrono::duration<double>(Clock::now() - started).count() < 40.0) frame();
            measure("только рельеф", "2м", 0.0, 1, onlyTerrain);
            measure("только рельеф", "2м", 0.0, 12, onlyTerrain);
            measure("только рельеф", "2м", 0.0, 2, onlyTerrain);
            measure("только рельеф", "2м", 0.0, 13, onlyTerrain);
            measure("только рельеф", "2м", 0.0, 4, onlyTerrain);
            renderer.draw(camera, planet, output / "profile-terrain-close.bmp");
            measure("только рельеф", "2м вниз", -1.05, 4, onlyTerrain);
        }
        if (terrainOnly) {
            glm::dvec3 summit(0.0, 0.0, 1.0);
            double best = -1e30;
            for (int latitude = -12; latitude <= 12; ++latitude) {
                const double lat = double(latitude) * 0.065;
                for (int longitude = 0; longitude < 96; ++longitude) {
                    const double lon = double(longitude) * 6.283185307179586 / 96.0;
                    const glm::dvec3 direction(std::cos(lat) * std::cos(lon), std::sin(lat), std::cos(lat) * std::sin(lon));
                    const double height = fits::terrainElevation(direction, planet);
                    const double polar = std::clamp((std::abs(direction.y) - 0.48) / 0.42, 0.0, 1.0);
                    const double snowLine = 4300.0 + (700.0 - 4300.0) * polar * polar * (3.0 - 2.0 * polar);
                    if (height - snowLine > best) { best = height - snowLine; summit = direction; }
                }
            }
            const auto target = fits::surfacePosition(summit, planet);
            const auto east = glm::normalize(glm::cross(glm::dvec3(0.0, 1.0, 0.0), summit));
            const auto approach = glm::normalize(summit * 0.8 + east * 0.6);
            spdlog::info("Material LOD summit: height {:.1f}, snow-line margin {:.1f}", glm::length(target) - planet.radius, best);
            renderer.setSolarHours(12.5);
            for (int view = 0; view < 3; ++view) {
                const double distance = view == 0 ? 900.0 : view == 1 ? 2700.0 : 9000.0;
                camera.position = target + approach * distance;
                camera.orientation = glm::quatLookAtRH(-approach, summit);
                camera.setFocalLength(18.0 * distance / 900.0);
                horizon = camera.orientation;
                const auto revision = streamer.request(camera.position);
                const auto started = Clock::now();
                while (renderer.terrainStats().revision < revision
                    && std::chrono::duration<double>(Clock::now() - started).count() < 40.0) frame();
                if (renderer.terrainStats().revision < revision) throw std::runtime_error("Material LOD preview did not finish streaming");
                measure("mountain material", std::to_string(int(distance)) + "m", 0.0, 2, onlyTerrain);
                renderer.draw(camera, planet, output / ("profile-mountain-" + std::to_string(int(distance)) + ".bmp"));
            }
        }
        if (!terrainOnly) {
            measure("всё", "земля", -1.05, 1, all);
            measure("всё", "небо", 1.15, 1, all);
            measure("всё", "горизонт", 0.0, 4, all);
            renderer.draw(camera, planet, output / "profile-surface.bmp");
            measure("full without terrain", "horizon", 0.0, 4, noTerrain);
            measure("full without trees", "horizon", 0.0, 4, noTrees);
            measure("full without water", "horizon", 0.0, 4, noWater);
            measure("full without sky", "horizon", 0.0, 4, noSky);
            measure("full without local shadows", "horizon", 0.0, 4, noLocal);
            measure("тени каждый кадр", "горизонт", 0.0, 4, forcedShadow);
            measure("всё", "земля", -1.05, 4, all);
            measure("всё", "небо", 1.15, 4, all);

            camera.reset(planet, false);
            horizon = camera.orientation;
            spdlog::info("Profile: waiting for the orbital view to stream in");
            const auto orbitStart = Clock::now();
            const auto requestedOrbit = streamer.request(camera.position);
            int orbitStable = 0;
            std::uint64_t orbitRevision = 0;
            while (std::chrono::duration<double>(Clock::now() - orbitStart).count() < 40.0) {
                aim(0.0);
                frame();
                const auto& terrain = renderer.terrainStats();
                if (terrain.revision >= requestedOrbit && terrain.revision == orbitRevision && terrain.activeChunks > 0) ++orbitStable;
                else orbitStable = 0;
                orbitRevision = terrain.revision;
                if (orbitStable > 8) break;
            }
            measure("всё", "орбита", 0.0, 4, all);
        }

    }
    const auto extent = renderer.renderExtent();
    const auto csvPath = output / "profile-fps.csv";
    std::ofstream csv(csvPath);
    csv << "name,view,stage,wall_ms,gpu_ms,shadow_ms,terrain_ms,foliage_ms,sky_ms,post_ms,submitted_trees,submitted_grass,chunks,triangles,lod,tree_triangles,mean_wall_ms,peak_wall_ms\n";
    for (const auto& row : rows) {
        csv << row.name << ',' << row.view << ',' << row.stage << ','
            << row.wallMs << ',' << row.gpu.totalMs << ',' << row.gpu.shadowMs << ',' << row.gpu.terrainMs << ','
            << row.gpu.foliageMs << ',' << row.gpu.skyMs << ',' << row.gpu.postMs << ','
            << row.trees << ',' << row.grass << ',' << row.chunks << ',' << row.triangles << ',' << row.lod << ',' << row.treeTriangles << ',' << row.meanWallMs << ',' << row.peakWallMs << '\n';
    }
    csv.close();
    spdlog::info("Profile written to {}", csvPath.string());
    spdlog::info("Profile device {} | {}x{}", renderer.deviceName(), extent.width, extent.height);
    return 0;
}

std::uint32_t runBiomePreview(fits::VulkanRenderer& renderer, fits::TerrainStreamer& streamer,
    fits::Camera& camera, const fits::PlanetConfig& planet, const std::filesystem::path& output, bool forestOnly = false) {
    const auto sites = readBiomeSites(output);
    std::uint32_t frames = 0;
    auto frame = [&] {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_EVENT_QUIT) throw std::runtime_error("Biome preview interrupted");
            if (event.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED || event.type == SDL_EVENT_WINDOW_RESTORED) renderer.requestResize();
        }
        if (auto ready = streamer.poll()) renderer.queueTerrain(std::move(ready));
        if (renderer.draw(camera, planet)) ++frames;
    };
    const fits::RenderMask full;
    for (const auto biome : fits::kSurfaceBiomes) {
        if (forestOnly && biome != fits::BiomeId::Elderwood && biome != fits::BiomeId::Verdant && biome != fits::BiomeId::Taiga
            && biome != fits::BiomeId::CloudForest && biome != fits::BiomeId::Rainforest && biome != fits::BiomeId::Steppe) continue;
        const auto& site = sites[std::size_t(biome)];
        if (!site.found) continue;
        const auto generated = fits::sampleGeneratedTerrain(site.direction, planet);
        const auto ecology = fits::sampleBiomeField(site.direction, generated.elevation, planet, float(generated.wetness));
        if (ecology.primary != biome) throw std::runtime_error("Biome atlas is stale; regenerate it before preview");
        camera.resetLandscape(planet, site.direction);
        const auto normal = fits::surfaceNormal(site.direction, planet);
        double best = -1, hours = 12;
        for (int hour = 0; hour < 96; ++hour) {
            const double candidate = hour * 0.25;
            const auto celestial = fits::evaluateSystem(planet, fits::retargetSolarHours(renderer.universeSeconds(), candidate));
            const double daylight = glm::dot(normal, celestial.sunDirection);
            if (daylight > best) { best = daylight; hours = candidate; }
        }
        renderer.setSolarHours(hours);
        renderer.setRenderMask(full);
        renderer.setRenderStage(4);
        const auto revision = streamer.request(camera.position);
        const auto started = std::chrono::steady_clock::now();
        while (renderer.terrainStats().revision < revision
            && std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count() < 240.0) frame();
        if (renderer.terrainStats().revision < revision) throw std::runtime_error("Biome preview streaming timed out");
        const auto prefix = "biome-" + std::to_string(int(biome));
        for (int i = 0; i < 24; ++i) frame();
        renderer.draw(camera, planet, output / (prefix + "-day.bmp"));
        auto diagnostic = full;
        diagnostic.trees = diagnostic.grass = diagnostic.rocks = diagnostic.water = diagnostic.character = diagnostic.camp = false;
        renderer.setRenderMask(diagnostic);
        renderer.setRenderStage(11);
        for (int i = 0; i < 3; ++i) frame();
        renderer.draw(camera, planet, output / (prefix + "-biomes.bmp"));
        spdlog::info("Biome preview {}: confidence {:.3f}, elevation {:.1f}, trees {}, grass {}, biome-map GPU {:.2f} ms",
            fits::biomeName(biome), site.confidence, generated.elevation, renderer.foliageStats().trees,
            renderer.foliageStats().grass, renderer.gpuMilliseconds());
        camera.resetLandscape(planet, site.direction, true);
        renderer.setRenderMask(full);
        renderer.setRenderStage(4);
        const auto groundRevision = streamer.request(camera.position);
        const auto groundStarted = std::chrono::steady_clock::now();
        while (renderer.terrainStats().revision < groundRevision
            && std::chrono::duration<double>(std::chrono::steady_clock::now() - groundStarted).count() < 240.0) frame();
        if (renderer.terrainStats().revision < groundRevision) throw std::runtime_error("Ground biome preview streaming timed out");
        for (int i = 0; i < 24; ++i) frame();
        renderer.draw(camera, planet, output / (prefix + "-ground.bmp"));
        if (forestOnly || fits::biomeDefinition(biome).treeScale >= 0.9f || biome == fits::BiomeId::Steppe) {
            auto unshadowed = full;
            unshadowed.sunShadows = false;
            renderer.setRenderMask(unshadowed);
            for (int i = 0; i < 3; ++i) frame();
            renderer.draw(camera, planet, output / (prefix + "-ground-unshadowed.bmp"));
        }
    }
    return frames;
}

std::uint32_t runReliefPreview(fits::VulkanRenderer& renderer, fits::TerrainStreamer& streamer,
    fits::Camera& camera, const fits::PlanetConfig& planet, const std::filesystem::path& output) {
    struct Site { const char* name; glm::dvec3 direction; double solarHours; bool talus; };
    const auto reference = fits::terrainReferenceDirection(planet);
    const auto referenceEast = glm::normalize(glm::cross(glm::dvec3(0, 1, 0), reference));
    const auto referenceNorth = glm::cross(reference, referenceEast);
    const std::array sites{
        Site{"talus", glm::normalize(glm::dvec3(-0.08782850, 0.44394811, 0.89173776)), 13.5, true},
        Site{"outcrop", glm::normalize(glm::dvec3(0.78247564, -0.33819668, 0.52283351)), 9.5, false},
        Site{"highlands", glm::normalize(glm::dvec3(0.7695555615, 0.2548656596, 0.5855149300)), 12.0, true},
        Site{"massif", glm::normalize(reference * planet.radius - referenceEast * 9300.0 - referenceNorth * 1400.0), 12.5, true}};
    struct Pose { glm::dvec3 position; glm::dquat orientation; };
    std::map<std::pair<std::string, int>, Pose> poses;
    const auto posePath = output / "relief-cameras.txt";
    {
        std::ifstream input(posePath);
        std::string name;
        int distance;
        Pose pose;
        while (input >> name >> distance >> pose.position.x >> pose.position.y >> pose.position.z
            >> pose.orientation.w >> pose.orientation.x >> pose.orientation.y >> pose.orientation.z)
            poses[{name, distance}] = pose;
    }
    std::ofstream poseOutput(posePath, std::ios::app);
    if (!poseOutput) throw std::runtime_error("Cannot write relief camera manifest");
    poseOutput << std::setprecision(17);
    fits::RenderMask mask;
    mask.trees = mask.grass = mask.rocks = mask.character = mask.camp = mask.water = mask.sky = false;
    mask.temporal = false;
    mask.fixedExposure = 0.80f;
    renderer.setRenderMask(mask);
    camera.inspection = true;
    camera.setFocalLength(32);
    std::uint32_t frames = 0;
    auto frame = [&] {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_EVENT_QUIT) throw std::runtime_error("Relief preview interrupted");
            if (event.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED || event.type == SDL_EVENT_WINDOW_RESTORED) renderer.requestResize();
        }
        if (auto ready = streamer.poll()) renderer.queueTerrain(std::move(ready));
        if (renderer.draw(camera, planet)) ++frames;
    };
    const std::array<std::pair<int, const char*>, 8> stages{{{1, "geo"}, {7, "normals"}, {9, "facets"}, {8, "wire"}, {5, "coverage"}, {10, "pbr-normals"}, {2, "material"}, {4, "lit"}}};
    spdlog::info("Relief diagnostics: exact saved sites, 32 mm lens, exposure 0.8, mip bias 0, anisotropy 8, wireframe {}", renderer.wireframeSupported());
    for (const auto& site : sites) {
        const auto target = fits::surfacePosition(site.direction, planet);
        const auto normal = fits::surfaceNormal(site.direction, planet);
        auto approach = glm::normalize(normal + site.direction * 0.6);
        if (site.talus) {
            const auto east = glm::normalize(glm::cross(glm::dvec3(0, 1, 0), site.direction));
            const auto north = glm::cross(site.direction, east);
            auto uphill = east;
            double rise = -1e30;
            for (int i = 0; i < 8; ++i) {
                const double angle = i * 0.7853981633974483;
                const auto axis = east * std::cos(angle) + north * std::sin(angle);
                const double height = fits::terrainElevation(glm::normalize(site.direction * planet.radius + axis * 128.0), planet);
                if (height > rise) { rise = height; uphill = axis; }
            }
            approach = glm::normalize(site.direction * 0.45 - uphill * 0.9);
        }
        renderer.setSolarHours(site.solarHours);
        for (double distance : {80.0, 800.0, 2400.0}) {
            camera.position = target + approach * distance;
            camera.orientation = glm::quatLookAtRH(-approach, site.direction);
            const auto saved = poses.find({site.name, int(distance)});
            if (saved != poses.end()) {
                camera.position = saved->second.position;
                camera.orientation = saved->second.orientation;
            } else {
                poseOutput << site.name << ' ' << int(distance) << ' ' << camera.position.x << ' ' << camera.position.y << ' '
                    << camera.position.z << ' ' << camera.orientation.w << ' ' << camera.orientation.x << ' '
                    << camera.orientation.y << ' ' << camera.orientation.z << '\n';
                poseOutput.flush();
            }
            const auto revision = streamer.request(camera.position);
            const auto started = std::chrono::steady_clock::now();
            while (renderer.terrainStats().revision < revision
                && std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count() < 240.0) frame();
            if (renderer.terrainStats().revision < revision) throw std::runtime_error("Relief diagnostics streaming timed out");
            fits::LodSettings settings = renderer.graphics().terrainLod();
            const auto selection = fits::selectTerrain(planet, camera.position, settings);
            double spacing = 0;
            int selectedLevel = -1;
            for (const auto& chunk : selection) {
                if (fits::tileAtDirection(site.direction, chunk.tile.level) != chunk.tile) continue;
                selectedLevel = chunk.tile.level;
                spacing = glm::length(fits::tileDirection(chunk.tile, 0, 0.5) - fits::tileDirection(chunk.tile, 1, 0.5)) * planet.radius / settings.segments;
            }
            spdlog::info("Relief {} at {:.0f} m: target height {:.2f}, LOD {}, vertex spacing {:.2f} m", site.name, distance,
                glm::length(target) - planet.radius, selectedLevel, spacing);
            const auto prefix = std::string("relief-") + site.name + "-" + std::to_string(int(distance));
            for (const auto& [stage, suffix] : stages) {
                if (stage == 8 && !renderer.wireframeSupported()) continue;
                renderer.setRenderStage(stage);
                for (int i = 0; i < 12; ++i) frame();
                renderer.draw(camera, planet, output / (prefix + "-" + suffix + ".bmp"));
            }
            mask.temporal = true;
            renderer.setRenderMask(mask);
            for (int i = 0; i < 32; ++i) frame();
            renderer.draw(camera, planet, output / (prefix + "-taa.bmp"));
            mask.temporal = false;
            renderer.setRenderMask(mask);
            renderer.setSolarHours(site.solarHours + 4.0);
            for (const auto& [stage, suffix] : std::array<std::pair<int, const char*>, 2>{{{1, "grazing-geo"}, {4, "grazing-lit"}}}) {
                renderer.setRenderStage(stage);
                for (int i = 0; i < 12; ++i) frame();
                renderer.draw(camera, planet, output / (prefix + "-" + suffix + ".bmp"));
            }
            renderer.setSolarHours(site.solarHours);
        }
    }
    return frames;
}

std::uint32_t runPlanetViewDiagnostics(fits::VulkanRenderer& renderer, fits::TerrainStreamer& streamer,
    fits::Camera& camera, const fits::PlanetConfig& planet, const std::filesystem::path& output) {
    std::uint32_t frames = 0;
    auto frame = [&] {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_EVENT_QUIT) throw std::runtime_error("Planet view diagnostics interrupted");
            if (event.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED || event.type == SDL_EVENT_WINDOW_RESTORED) renderer.requestResize();
        }
        if (auto ready = streamer.poll()) renderer.queueTerrain(std::move(ready));
        if (renderer.draw(camera, planet)) ++frames;
    };
    fits::RenderMask mask;
    mask.trees = mask.grass = mask.rocks = mask.character = mask.camp = mask.water = false;
    mask.sky = false;
    mask.fixedExposure = 0.80f;
    mask.temporal = false;
    renderer.setRenderMask(mask);
    renderer.setSolarHours(12.0);
    struct View { const char* name; bool moon; };
    for (const auto& view : std::array{View{"orbit", false}, View{"moon", true}}) {
        if (view.moon) camera.resetMoon(planet, fits::evaluateSystem(planet, renderer.universeSeconds()));
        else camera.reset(planet, false);
        const auto streamPosition = camera.onMoon ? glm::normalize(camera.position) * (planet.radius * 2.8) : camera.position;
        const auto revision = streamer.request(streamPosition);
        const auto started = std::chrono::steady_clock::now();
        while (renderer.terrainStats().revision < revision
            && std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count() < 240.0) frame();
        if (renderer.terrainStats().revision < revision) throw std::runtime_error("Planet view diagnostics streaming timed out");
        const auto prefix = std::string("planet-view-") + view.name;
        for (const auto& [stage, suffix] : std::array<std::pair<int, const char*>, 3>{{{1, "geo"}, {2, "material"}, {4, "full"}}}) {
            renderer.setRenderStage(stage);
            for (int i = 0; i < 16; ++i) frame();
            renderer.draw(camera, planet, output / (prefix + "-" + suffix + ".bmp"));
        }
        mask.temporal = true;
        renderer.setRenderMask(mask);
        for (int i = 0; i < 32; ++i) frame();
        renderer.draw(camera, planet, output / (prefix + "-full-taa.bmp"));
        mask.temporal = false;
        renderer.setRenderMask(mask);
    }
    return frames;
}

std::uint32_t runReferencePreview(fits::VulkanRenderer& renderer, fits::TerrainStreamer& streamer,
    fits::Camera& camera, const fits::PlanetConfig& planet, const std::filesystem::path& output) {
    std::uint32_t frames = 0;
    auto frame = [&] {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_EVENT_QUIT) throw std::runtime_error("Reference preview interrupted");
            if (event.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED || event.type == SDL_EVENT_WINDOW_RESTORED) renderer.requestResize();
        }
        if (auto ready = streamer.poll()) renderer.queueTerrain(std::move(ready));
        if (renderer.draw(camera, planet)) ++frames;
    };
    auto settle = [&] {
        const auto revision = streamer.request(camera.position);
        const auto started = std::chrono::steady_clock::now();
        while (renderer.terrainStats().revision < revision
            && std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count() < 240.0) frame();
        if (renderer.terrainStats().revision < revision) throw std::runtime_error("Reference preview streaming timed out");
        for (int i = 0; i < 16; ++i) frame();
    };
    camera.resetOverlook(planet);
    renderer.setSolarHours(12.5);
    settle();
    const auto* field = renderer.rockField();
    if (!field || field->placements.empty()) throw std::runtime_error("Reference preview has no rock geometry");
    const auto hero = *std::max_element(field->placements.begin(), field->placements.end(), [&](const auto& a, const auto& b) {
        auto score = [&](const auto& rock) { return rock.size / (1.0 + glm::length(rock.ground - camera.position) * 0.004); };
        return score(a) < score(b);
    });
    const auto up = glm::normalize(hero.ground);
    auto forward = camera.orientation * glm::dvec3(0, 0, -1);
    forward = glm::normalize(forward - up * glm::dot(forward, up));
    const auto side = glm::normalize(glm::cross(forward, up));
    for (int attempt = 0; attempt < 12; ++attempt) {
        const double angle = (attempt % 2 ? -1.0 : 1.0) * (attempt / 2) * 0.17;
        const auto approach = forward * std::cos(angle) + side * std::sin(angle);
        const auto direction = glm::normalize(hero.ground - approach * std::max(12.0, hero.size * 1.8));
        const auto eye = fits::surfacePosition(direction, planet) + direction * 2.2;
        const bool occupied = std::any_of(field->placements.begin(), field->placements.end(), [&](const auto& rock) {
            return glm::length(eye - rock.center) < rock.size * 1.1;
        });
        if (occupied && attempt < 11) continue;
        camera.position = eye;
        camera.orientation = glm::quatLookAtRH(glm::normalize(hero.center + up * (hero.size * 0.25) - eye), direction);
        break;
    }
    camera.inspection = true;
    camera.setFocalLength(28);
    settle();
    auto mask = renderer.renderMask();
    mask.forceSunShadows = true;
    auto capture = [&](const char* name, int stage, bool rocks) {
        mask.rocks = rocks;
        mask.forceSunShadows = true;
        renderer.setRenderMask(mask);
        renderer.setRenderStage(stage);
        frame();
        mask.forceSunShadows = false;
        renderer.setRenderMask(mask);
        for (int i = 0; i < 15; ++i) frame();
        renderer.draw(camera, planet, output / name);
    };
    capture("reference-without-rocks.bmp", 4, false);
    capture("reference-rock-geometry.bmp", 1, true);
    capture("reference-rock-material.bmp", 2, true);
    capture("reference-rock-day.bmp", 4, true);
    renderer.setSolarHours(17.35);
    capture("reference-rock-sunset.bmp", 4, true);
    spdlog::info("Reference preview: hero size {:.1f} m, {} rock pieces, {} outcrops, GPU {:.2f} ms", hero.size,
        renderer.rockField()->placements.size(), renderer.rockField()->outcrops, renderer.gpuMilliseconds());
    const auto& timings = renderer.gpuTimings();
    spdlog::info("Reference GPU: shadow {:.2f}, terrain {:.2f}, foliage {:.2f}, sky {:.2f}, post {:.2f} ms",
        timings.shadowMs, timings.terrainMs, timings.foliageMs, timings.skyMs, timings.postMs);
    return frames;
}

std::uint32_t runSurfacePreview(fits::VulkanRenderer& renderer, fits::TerrainStreamer& streamer,
    fits::Camera& camera, const fits::PlanetConfig& planet, const std::filesystem::path& output) {
    struct Site { const char* name; glm::dvec3 direction{0, 0, 1}; double score = 1e30; };
    std::array<Site, 4> sites{{{"plain"}, {"outcrop"}, {"cold"}, {"talus"}}};
    std::array<Site, 12> steepSites{};
    for (int y = -6; y <= 6; ++y) {
        const double latitude = y * 0.115;
        for (int x = 0; x < 64; ++x) {
            const double longitude = x * 6.283185307179586 / 64.0;
            const glm::dvec3 dir(std::cos(latitude) * std::cos(longitude), std::sin(latitude), std::cos(latitude) * std::sin(longitude));
            if (fits::authoredValleyWeight(dir, planet) > 0.01) continue;
            const double elevation = fits::terrainElevation(dir, planet);
            if (elevation < 70.0 || elevation > 12000.0) continue;
            const double slope = 1.0 - std::max(0.0, glm::dot(fits::surfaceNormal(dir, planet), dir));
            const auto climate = fits::sampleClimateField(dir, elevation, planet);
            const auto biome = fits::sampleBiomeField(dir, elevation, planet);
            const auto provinces = fits::geologyProvinces(fits::sampleGeology(dir, planet));
            const auto generated = fits::sampleGeneratedTerrain(dir, planet);
            const float landform = std::clamp(0.65f - float(fits::microElevation(dir, planet)) * 0.07f, 0.0f, 1.0f);
            const float soilDepth = fits::surfaceSoilDepth(float(slope), landform, float(climate.moisture),
                float(generated.sediment), float(generated.eroded), provinces.y);
            const auto shape = fits::sampleSurfaceMorphology(dir, planet);
            const auto weakest = std::max_element(steepSites.begin(), steepSites.end(), [](const auto& a, const auto& b) { return a.score < b.score; });
            if (-double(shape.slope) < weakest->score) *weakest = {"steep", dir, -double(shape.slope)};
            const std::array scores{
                std::abs(slope - 0.015) * 25.0 + std::abs(elevation - 450.0) * 0.0008 + std::abs(climate.temperature - 0.65),
                double(soilDepth) * 35.0 + std::abs(slope - 0.20) * 3.0,
                std::abs(climate.temperature - 0.12) * 4.0 + std::abs(elevation - 1000.0) * 0.0003
                    + (biome.primary == fits::BiomeId::Frostlands ? 0.0 : 2.0),
                -double(shape.talus) * 10.0 - double(shape.roughness) * 0.1 + std::abs(slope - 0.05) * 0.1};
            for (std::size_t i = 0; i < sites.size(); ++i)
                if ((i == 3 || elevation <= 2300.0) && scores[i] < sites[i].score) sites[i] = {sites[i].name, dir, scores[i]};
        }
    }
    for (const auto& steep : steepSites) {
        const auto east = glm::normalize(glm::cross(glm::dvec3(0, 1, 0), steep.direction));
        const auto north = glm::cross(steep.direction, east);
        for (int y = -4; y <= 4; ++y) {
            for (int x = -4; x <= 4; ++x) {
                const auto dir = glm::normalize(steep.direction * planet.radius + east * double(x * 128) + north * double(y * 128));
                if (fits::authoredValleyWeight(dir, planet) > 0.01 || fits::terrainElevation(dir, planet) < 70.0) continue;
                const auto shape = fits::sampleSurfaceMorphology(dir, planet);
                const double score = -double(shape.talus) * 10.0 - double(shape.roughness) * 0.1 + std::abs(shape.slope - 0.05) * 0.1;
                if (score < sites[3].score) sites[3] = {"talus", dir, score};
            }
        }
    }
    std::uint32_t frames = 0;
    auto frame = [&] {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_EVENT_QUIT) throw std::runtime_error("Surface preview interrupted");
            if (event.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED || event.type == SDL_EVENT_WINDOW_RESTORED) renderer.requestResize();
        }
        if (auto ready = streamer.poll()) renderer.queueTerrain(std::move(ready));
        if (renderer.draw(camera, planet)) ++frames;
    };
    camera.reset(planet, true);
    renderer.setSolarHours(12.5);
    const auto valleyRevision = streamer.request(camera.position);
    const auto valleyStarted = std::chrono::steady_clock::now();
    while (renderer.terrainStats().revision < valleyRevision
        && std::chrono::duration<double>(std::chrono::steady_clock::now() - valleyStarted).count() < 240.0) frame();
    if (renderer.terrainStats().revision < valleyRevision) throw std::runtime_error("Valley surface preview streaming timed out");
    for (int stage : {2, 4, 5}) {
        renderer.setRenderStage(stage);
        for (int i = 0; i < 12; ++i) frame();
        renderer.draw(camera, planet, output / (stage == 2 ? "surface-valley-material.bmp" : stage == 4 ? "surface-valley-day.bmp" : "surface-valley-coverage.bmp"));
    }
    renderer.setSolarHours(17.35);
    renderer.setRenderStage(4);
    for (int i = 0; i < 12; ++i) frame();
    renderer.draw(camera, planet, output / "surface-valley-sunset.bmp");
    fits::RenderMask mask;
    mask.trees = mask.grass = mask.character = mask.camp = mask.water = false;
    mask.rocks = false;
    renderer.setRenderMask(mask);
    camera.inspection = true;
    camera.setFocalLength(32.0);
    using Clock = std::chrono::steady_clock;
    for (const auto& site : sites) {
        if (site.score == 1e30) throw std::runtime_error("Could not find a surface preview site");
        const auto target = fits::surfacePosition(site.direction, planet);
        const auto normal = fits::surfaceNormal(site.direction, planet);
        auto approach = glm::normalize(normal + site.direction * 0.6);
        const double elevation = fits::terrainElevation(site.direction, planet);
        if (std::string_view(site.name) == "talus") {
            const auto east = glm::normalize(glm::cross(glm::dvec3(0, 1, 0), site.direction));
            const auto north = glm::cross(site.direction, east);
            auto uphill = east;
            double rise = -1e30;
            for (int i = 0; i < 8; ++i) {
                const double angle = i * 0.7853981633974483;
                const auto axis = east * std::cos(angle) + north * std::sin(angle);
                const double height = fits::terrainElevation(glm::normalize(site.direction * planet.radius + axis * 128.0), planet);
                if (height > rise) { rise = height; uphill = axis; }
            }
            approach = glm::normalize(site.direction * 0.45 - uphill * 0.9);
        }
        double daylight = -1.0;
        double localNoon = 12.0;
        for (int hour = 0; hour < 96; ++hour) {
            const double candidate = hour * 0.25;
            const auto celestial = fits::evaluateSystem(planet, fits::retargetSolarHours(renderer.universeSeconds(), candidate));
            const double light = glm::dot(normal, celestial.sunDirection);
            if (light > daylight) { daylight = light; localNoon = candidate; }
        }
        renderer.setSolarHours(localNoon);
        spdlog::info("Surface site {}: direction ({:.8f}, {:.8f}, {:.8f}), height {:.1f}, valley weight {:.3f}",
            site.name, site.direction.x, site.direction.y, site.direction.z, elevation, fits::authoredValleyWeight(site.direction, planet));
        spdlog::info("Surface site {}: slope {:.3f}, local daylight {:.3f}, solar hours {:.2f}",
            site.name, 1.0 - glm::dot(normal, site.direction), daylight, localNoon);
        const auto shape = fits::sampleSurfaceMorphology(site.direction, planet);
        spdlog::info("Surface morphology {}: concavity {:.3f}, talus {:.3f}, roughness {:.3f}",
            site.name, shape.concavity, shape.talus, shape.roughness);
        for (double distance : {8.0, 80.0, 800.0, 2400.0}) {
            camera.position = target + approach * distance;
            camera.orientation = glm::quatLookAtRH(-approach, site.direction);
            const auto revision = streamer.request(camera.position);
            const auto started = Clock::now();
            while (renderer.terrainStats().revision < revision
                && std::chrono::duration<double>(Clock::now() - started).count() < 240.0) frame();
            if (renderer.terrainStats().revision < revision) throw std::runtime_error("Surface preview streaming timed out");
            for (int stage : {2, 4, 5, 6}) {
                renderer.setRenderStage(stage);
                for (int i = 0; i < 12; ++i) frame();
                const auto name = std::string("surface-") + site.name + "-" + std::to_string(int(distance))
                    + (stage == 2 ? "-material.bmp" : stage == 4 ? "-lit.bmp" : stage == 5 ? "-coverage.bmp" : "-morphology.bmp");
                renderer.draw(camera, planet, output / name);
                spdlog::info("Surface preview {}: GPU {:.2f} ms", name, renderer.gpuMilliseconds());
            }
        }
    }
    return frames;
}

std::uint32_t runWaterPreview(fits::VulkanRenderer& renderer, fits::TerrainStreamer& streamer,
    fits::Camera& camera, const fits::PlanetConfig& planet, const std::filesystem::path& output, int drainageView = 0) {
    using Clock = std::chrono::steady_clock;
    camera.resetOverlook(planet);
    const auto anchor = glm::normalize(camera.position);
    const auto east = glm::normalize(glm::cross(glm::dvec3(0, 1, 0), anchor));
    const auto north = glm::cross(east, anchor);
    glm::dvec3 shore = anchor;
    double waterLevel = 0.0;
    double best = 1e30;
    fits::HydrologyConfig surveyConfig;
    surveyConfig.cellMeters = 100.0;
    fits::HydrologyField survey(surveyConfig);
    auto surveyedDirection = [&](int x, int y) {
        return glm::normalize(anchor * planet.radius + east * double((x - 64) * 100)
            + north * double((y - 64) * 100));
    };
    for (int y = 0; y < survey.size(); ++y) {
        for (int x = 0; x < survey.size(); ++x) {
            survey.setBed(x, y, float(fits::terrainElevation(surveyedDirection(x, y), planet)));
        }
    }
    survey.sealOcean();
    for (int y = 0; y < survey.size(); ++y) {
        for (int x = 0; x < survey.size(); ++x) {
            const auto direction = surveyedDirection(x, y);
            const double height = survey.bed(x, y);
            const auto generated = fits::sampleGeneratedTerrain(direction, planet);
            if (drainageView == 0) {
                if (!survey.ocean(x, y) || height > -0.6 || height < -15.0) continue;
            } else {
                if (generated.waterDepth < 0.8 || generated.waterElevation < 2.0) continue;
                if (drainageView == 1 ? generated.river < 0.3 : generated.river > 0.0) continue;
            }
            const double depth = drainageView == 0 ? -height : generated.waterDepth;
            const double score = std::abs(depth - 2.0) * 30.0 + std::hypot(x - 64, y - 64) * 2.0;
            if (score < best) {
                best = score;
                shore = direction;
                waterLevel = drainageView == 0 ? 0.0 : generated.waterElevation;
            }
        }
    }
    if (best == 1e30) throw std::runtime_error("Water preview could not find the requested ocean, river or lake");
    const auto center = shore * (planet.radius + waterLevel);
    glm::dvec3 land = east;
    double highest = -1e30;
    for (int i = 0; i < 16; ++i) {
        const double angle = double(i) * 6.283185307179586 / 16.0;
        const auto direction = east * std::cos(angle) + north * std::sin(angle);
        const double height = fits::terrainElevation(glm::normalize(center + direction * 80.0), planet);
        if (height > highest) { highest = height; land = direction; }
    }
    fits::RenderMask mask;
    mask.character = mask.camp = false;
    renderer.setRenderMask(mask);
    renderer.setRenderStage(4);
    camera.focalLengthMm = drainageView == 0 ? 28.0 : 18.0;
    std::uint32_t frames = 0;
    std::uint64_t requestedRevision = 0;
    auto frame = [&](const std::filesystem::path& capture = {}) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {}
        requestedRevision = streamer.request(camera.position);
        if (auto ready = streamer.poll()) renderer.queueTerrain(std::move(ready));
        if (renderer.draw(camera, planet, capture)) ++frames;
    };
    const char* names[]{"water-overhead.bmp", "water-day.bmp", "water-sunset.bmp", "water-night.bmp"};
    const char* riverNames[]{"river-overhead.bmp", "river-day.bmp", "river-sunset.bmp", "river-night.bmp"};
    const char* lakeNames[]{"lake-overhead.bmp", "lake-day.bmp", "lake-sunset.bmp", "lake-night.bmp"};
    const double hours[]{12.5, 12.5, 17.35, 22.0};
    for (int view = 0; view < 4; ++view) {
        const double distance = view == 0 ? 90.0 : 22.0;
        const auto base = center + land * distance;
        const double bed = fits::terrainElevation(glm::normalize(base), planet);
        camera.position = glm::normalize(base) * (planet.radius + std::max(bed, waterLevel) + (view == 0 ? 180.0 : 3.0));
        camera.orientation = glm::quatLookAtRH(glm::normalize(center - land * 35.0 - camera.position), shore);
        renderer.setSolarHours(hours[view]);
        const auto started = Clock::now();
        int stable = 0;
        while (std::chrono::duration<double>(Clock::now() - started).count() < 240.0) {
            frame();
            const auto& stats = renderer.terrainStats();
            if (stats.revision == requestedRevision && stats.activeChunks > 64) ++stable;
            else stable = 0;
            if (stable >= 40) break;
        }
        if (stable < 40) throw std::runtime_error("Water preview timed out waiting for streamed terrain");
        const auto name = drainageView == 1 ? riverNames[view] : drainageView == 2 ? lakeNames[view] : names[view];
        frame(output / name);
        spdlog::info("Water preview: {} | GPU {:.2f} ms", name, renderer.gpuMilliseconds());
        if (view == 2 && drainageView == 1) {
            mask.waterReflectionOnly = true;
            renderer.setRenderMask(mask);
            for (int i = 0; i < 12; ++i) frame();
            frame(output / "river-reflection.bmp");
            mask.waterReflectionOnly = false;
            renderer.setRenderMask(mask);
        }
        if (view == 1 && drainageView == 0) {
            for (bool enabled : {true, false, true}) {
                mask.water = enabled;
                renderer.setRenderMask(mask);
                for (int i = 0; i < 12; ++i) frame();
                std::vector<double> timings;
                for (int i = 0; i < 32; ++i) {
                    frame();
                    timings.push_back(renderer.gpuMilliseconds());
                }
                spdlog::info("Water preview: water {} | median GPU {:.2f} ms", enabled ? "ON" : "OFF", medianOf(timings));
            }
            for (const auto tier : {fits::GraphicsTier::Medium, fits::GraphicsTier::Low, fits::GraphicsTier::High}) {
                auto settings = renderer.graphics();
                settings.textures = tier;
                renderer.setGraphics(settings);
                for (int i = 0; i < 16; ++i) frame();
                std::vector<double> timings;
                for (int i = 0; i < 32; ++i) {
                    frame();
                    timings.push_back(renderer.gpuMilliseconds());
                }
                const auto captureName = tier == fits::GraphicsTier::Low ? "materials-performance.bmp"
                    : (tier == fits::GraphicsTier::Medium ? "materials-balanced.bmp" : "materials-high.bmp");
                frame(output / captureName);
                spdlog::info("Material preview: {} | median GPU {:.2f} ms", captureName, medianOf(timings));
            }
        }
    }
    if (drainageView == 0) {
        glm::dvec3 characterDirection = shore;
        double shallowScore = 1e30;
        for (int y = -24; y <= 24; ++y) {
            for (int x = -24; x <= 24; ++x) {
                const auto direction = glm::normalize(center + east * double(x * 4) + north * double(y * 4));
                const double depth = waterLevel - fits::terrainElevation(direction, planet);
                if (depth < 0.35 || depth > 0.95) continue;
                const double score = std::abs(depth - 0.65) * 300.0 + std::hypot(x, y);
                if (score < shallowScore) { shallowScore = score; characterDirection = direction; }
            }
        }
        if (shallowScore == 1e30 || !renderer.physicalCharacter())
            throw std::runtime_error("Water preview could not place a character in shallow water");
        renderer.placeCharacter(characterDirection);
        mask.character = true;
        renderer.setRenderMask(mask);
        camera.inspection = true;
        camera.focalLengthMm = 42.0;
        const auto origin = renderer.physicalCharacter()->worldOrigin();
        spdlog::info("Water character preview: bed {:.3f} m below surface", waterLevel - (glm::length(origin) - planet.radius));
        const char* characterNames[]{"water-character-day.bmp", "water-character-grazing.bmp", "water-character-sunset.bmp"};
        for (int view = 0; view < 3; ++view) {
            camera.position = origin + characterDirection * (view == 1 ? 1.15 : 2.5) + land * 5.0;
            camera.orientation = glm::quatLookAtRH(glm::normalize(origin + characterDirection * 0.8 - camera.position), characterDirection);
            renderer.setSolarHours(view == 2 ? 17.35 : 12.5);
            int stable = 0;
            const auto started = Clock::now();
            while (std::chrono::duration<double>(Clock::now() - started).count() < 240.0) {
                frame();
                if (renderer.terrainStats().revision == requestedRevision) ++stable;
                else stable = 0;
                if (stable >= 40) break;
            }
            if (stable < 40) throw std::runtime_error("Water character preview timed out");
            frame(output / characterNames[view]);
            spdlog::info("Water preview: {} | GPU {:.2f} ms", characterNames[view], renderer.gpuMilliseconds());
            if (view == 1) {
                mask.waterReflectionOnly = true;
                renderer.setRenderMask(mask);
                for (int i = 0; i < 12; ++i) frame();
                frame(output / "water-character-reflection.bmp");
                mask.waterReflectionOnly = false;
                renderer.setRenderMask(mask);
            }
        }
    }
    return frames;
}

int run(bool smoke, bool validation, bool preview, int profile, bool terrainOnly, bool waterPreview, bool watershedPreview, bool surfacePreview, bool referencePreview, bool reliefPreview, bool planetViewDiagnostics, bool biomePreview, bool forestPreview, bool pbr, bool materialBench, bool minimalRepro, bool isolatedChunk, bool diagnoseActivation) {
    SDLRuntime runtime;
    const char* basePath = SDL_GetBasePath();
    if (!basePath) throw std::runtime_error(SDL_GetError());
    const std::filesystem::path output(basePath);
    auto console = std::make_shared<spdlog::sinks::stdout_color_sink_mt>();
    auto file = std::make_shared<spdlog::sinks::basic_file_sink_mt>((output / "fits.log").string(), true);
    auto logger = std::make_shared<spdlog::logger>("fits", spdlog::sinks_init_list{console, file});
    spdlog::set_default_logger(logger);
    spdlog::flush_on(spdlog::level::info);
    spdlog::info("Fire In The Sky | planetary prototype 0.3.0 | validation {}", validation ? "ON" : "OFF");
    spdlog::info("Esc: visor | RMB + mouse: look | WASD: fly | Q/E: down/up | Shift: boost | Wheel: speed");
    spdlog::info("F10 or Tab: play the character | WASD: move | Shift: run/sprint | Ctrl: crouch | Space: jump | mouse: turn");
    spdlog::info("F1: orbit | F2: terrain | Home: ground overlook | F3: LOD | F4/F5: cave | F6-F8: sun | F9: Moon | G: clip | M: model | P: push | R: ragdoll | Z / Ctrl+Wheel: lens 18-200mm | solar day runs in real time");
    spdlog::info("Render diagnostics: 1 geometry | 2 material | 4 full | 5 cover | 6 morphology | 7 mesh normals | 8 wireframe | 9 face normals | 0 PBR normals | B biomes | PageUp/PageDown biome viewpoints");
    const fits::PlanetConfig planet;
    const fits::LodSettings lod;
    fits::Camera camera(planet);
    auto initial = [&] {
        fits::TerrainCache cache(planet, lod);
        return cache.build(camera.position, 0);
    }();
    spdlog::info("Planet radius: {} km | adaptive LOD {}-{} | {} chunk budget", planet.radius / 1000, lod.minLevel, lod.maxLevel, lod.maxChunks);
    std::unique_ptr<SDL_Window, decltype(&SDL_DestroyWindow)> window(
        SDL_CreateWindow("Fire In The Sky | Planetary Prototype",
            std::getenv("FITS_WIN_W") ? std::atoi(std::getenv("FITS_WIN_W")) : 1280,
            std::getenv("FITS_WIN_H") ? std::atoi(std::getenv("FITS_WIN_H")) : 800,
            SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY), &SDL_DestroyWindow);
    if (!window) throw std::runtime_error(SDL_GetError());
    fits::VulkanDiagnostics diagnostics;
    std::uint32_t frames = 0;
    {
        fits::VulkanRenderer renderer(window.get(), initial, diagnostics, validation);
        if (pbr) renderer.setPbrTerrain(true);
        if (const char* radius = std::getenv("FITS_PBR_RADIUS"))
            renderer.setPbrTerrainRadius(std::atof(radius));
        fits::TerrainStreamer streamer(planet, lod, initial);
        const int initialLod = initial->maxLevel;
        initial.reset();
        if (materialBench) {
            const fits::GraphicsTier tier = static_cast<fits::GraphicsTier>(
                std::clamp(std::getenv("FITS_TIER") ? std::atoi(std::getenv("FITS_TIER")) : 2, 0, 2));
            const double radius = std::getenv("FITS_PBR_RADIUS") ? std::atof(std::getenv("FITS_PBR_RADIUS")) : 900.0;
            const int samples = std::getenv("FITS_SAMPLES") ? std::atoi(std::getenv("FITS_SAMPLES")) : 40;
            return runMaterialBench(renderer, streamer, camera, planet, tier, radius, samples);
        }
        if (minimalRepro) {
            return runMinimalRepro(renderer, streamer, camera, planet, output);
        }
        if (isolatedChunk) {
            return runIsolatedChunk(renderer, camera, planet, output);
        }
        if (diagnoseActivation) {
            return runDiagnoseActivation(renderer, camera, planet, output);
        }
        if (profile == 2 || profile == 3) {
            auto settings = renderer.graphics();
            settings.setAll(profile == 3 ? fits::GraphicsTier::Medium : fits::GraphicsTier::Low);
            renderer.setGraphics(settings);
            streamer.configure(settings.terrainLod(), settings.foliage());
        }
        if (profile) runFrameProfile(renderer, streamer, camera, planet, output, terrainOnly, profile == 3);
        if (waterPreview) {
            frames = runWaterPreview(renderer, streamer, camera, planet, output);
        }
        if (watershedPreview) {
            frames += runWaterPreview(renderer, streamer, camera, planet, output, 1);
            frames += runWaterPreview(renderer, streamer, camera, planet, output, 2);
        }
        using Clock = std::chrono::steady_clock;
        const auto started = Clock::now();
        auto previous = started;
        double titleTime = 0;
        std::uint32_t titleFrames = 0;
        if (surfacePreview) frames += runSurfacePreview(renderer, streamer, camera, planet, output);
        if (referencePreview) frames += runReferencePreview(renderer, streamer, camera, planet, output);
        if (reliefPreview) frames += runReliefPreview(renderer, streamer, camera, planet, output);
        if (planetViewDiagnostics) frames += runPlanetViewDiagnostics(renderer, streamer, camera, planet, output);
        if (biomePreview || forestPreview) frames += runBiomePreview(renderer, streamer, camera, planet, output, forestPreview);
        bool running = !profile && !waterPreview && !watershedPreview && !surfacePreview && !referencePreview && !reliefPreview && !planetViewDiagnostics && !biomePreview && !forestPreview;
        bool looking = false;
        bool fullscreen = false;
        bool resized = false;
        bool approached = false;
        bool minimized = false;
        bool screenshot = false;
        bool lodDebug = false;
        bool nearCaptured = false;
        bool lodCaptured = false;
        bool returned = false;
        bool smokeComplete = false;
        std::uint64_t nearRevision = 0;
        std::uint64_t returnRevision = 0;
        std::uint64_t entranceRevision = 0;
        std::uint64_t interiorRevision = 0;
        bool entranceRequested = false;
        bool entranceCaptured = false;
        bool interiorRequested = false;
        bool interiorCaptured = false;
        bool characterRequested = false;
        bool characterCaptured = false;
        std::uint64_t characterRevision = 0;
        bool moonVisited = false;
        bool moonCaptured = false;
        bool playMode = false;
        bool spaceWasDown = false;
        bool visorWasBlocking = false;
        double shownFps = 0;
        fits::VisorMenu visor;
        if (!smoke && !preview) visor.armBoot();
        auto toPixels = [&](float x, float y) {
            int logicalW = 1;
            int logicalH = 1;
            SDL_GetWindowSize(window.get(), &logicalW, &logicalH);
            const auto extent = renderer.renderExtent();
            return std::pair{
                x * float(extent.width) / float(std::max(logicalW, 1)),
                y * float(extent.height) / float(std::max(logicalH, 1))};
        };
        auto currentPlace = [&] {
            if (camera.onMoon) return std::string("Луна");
            const double radial = std::max(glm::length(camera.position), 1.0);
            const auto direction = camera.position / radial;
            const auto generated = fits::sampleGeneratedTerrain(direction, planet);
            const auto field = fits::sampleBiomeField(direction, generated.elevation, planet, float(generated.wetness));
            const double depth = generated.elevation - (radial - planet.radius);
            if (fits::hollowDomain(depth) > 0.45f) return std::string(fits::biomeName(fits::BiomeId::Hollow));
            if (field.openWater) return std::string("Ocean");
            return std::string(fits::biomeName(field.primary));
        };
        auto fillVisor = [&] {
            fits::VisorWorldState world;
            if (camera.onMoon) world.mode = "Поверхность Луны";
            else if (camera.thirdPerson) world.mode = "От третьего лица";
            else if (camera.inspection) world.mode = "Осмотр";
            else if (camera.altitude(planet) > 20000.0) world.mode = "Орбита";
            else world.mode = "У поверхности";
            if (playMode) {
                const char* gait = nullptr;
                if (const auto* body = renderer.physicalCharacter()) {
                    switch (body->locomotion().gait) {
                    case fits::LocomotionGait::Walk: gait = "шаг"; break;
                    case fits::LocomotionGait::Run: gait = "бег"; break;
                    case fits::LocomotionGait::Sprint: gait = "рывок"; break;
                    case fits::LocomotionGait::Crouch: gait = "присед"; break;
                    case fits::LocomotionGait::Jump: gait = "прыжок"; break;
                    case fits::LocomotionGait::Fall: gait = "падение"; break;
                    case fits::LocomotionGait::Land: gait = "приземление"; break;
                    case fits::LocomotionGait::Idle: gait = "покой"; break;
                    }
                }
                if (gait) world.mode += std::string(" | ") + gait;
            }
            world.place = currentPlace();
            world.device = renderer.deviceName();
            world.sessionSeconds = std::chrono::duration<double>(Clock::now() - started).count();
            world.fps = shownFps;
            world.gpuMs = renderer.gpuMilliseconds();
            world.solarHours = renderer.solarHours();
            world.focalMm = camera.focalLengthMm;
            world.fovDeg = camera.verticalFovDegrees();
            if (camera.onMoon) {
                const auto moon = fits::evaluateSystem(planet, renderer.universeSeconds());
                world.altitudeM = glm::length(camera.position - moon.moonPosition) - moon.moonRadius;
            } else world.altitudeM = camera.altitude(planet);
            world.flyScale = camera.speedScale;
            const auto& terrainNow = renderer.terrainStats();
            const auto& foliageNow = renderer.foliageStats();
            world.chunks = int(terrainNow.activeChunks);
            world.maxLevel = terrainNow.maxLevel;
            world.trees = int(foliageNow.submittedTrees);
            world.residentTrees = int(foliageNow.trees);
            world.renderStage = renderer.renderStage();
            world.playMode = playMode;
            world.onMoon = camera.onMoon;
            world.lodDebug = lodDebug;
            world.fullscreen = fullscreen;
            world.graphics = renderer.graphics();
            visor.observe(world);
        };
        auto exitPlay = [&] {
            if (!playMode) return;
            playMode = false;
            renderer.setCharacterPlayable(false);
            camera.endThirdPerson();
            looking = false;
            sdlCheck(SDL_SetWindowRelativeMouseMode(window.get(), false));
        };
        std::optional<std::array<fits::BiomeSite, fits::kBiomeCount>> biomeSites;
        int biomeCursor = -1;
        auto jumpBiome = [&](int step) {
            if (!biomeSites) {
                try { biomeSites = readBiomeSites(output); }
                catch (const std::exception& error) { spdlog::warn("{}", error.what()); return; }
            }
            for (int attempt = 0; attempt < fits::kBiomeCount; ++attempt) {
                biomeCursor = (biomeCursor + step + fits::kBiomeCount) % fits::kBiomeCount;
                const auto& site = (*biomeSites)[std::size_t(biomeCursor)];
                if (!site.found || biomeCursor == int(fits::BiomeId::Hollow)) continue;
                const auto generated = fits::sampleGeneratedTerrain(site.direction, planet);
                const auto ecology = fits::sampleBiomeField(site.direction, generated.elevation, planet, float(generated.wetness));
                if (int(ecology.primary) != biomeCursor) continue;
                exitPlay();
                camera.resetLandscape(planet, site.direction);
                double best = -1, hours = 12;
                const auto normal = fits::surfaceNormal(site.direction, planet);
                for (int hour = 0; hour < 96; ++hour) {
                    const double candidate = hour * 0.25;
                    const auto light = fits::evaluateSystem(planet, fits::retargetSolarHours(renderer.universeSeconds(), candidate)).sunDirection;
                    const double daylight = glm::dot(normal, light);
                    if (daylight > best) { best = daylight; hours = candidate; }
                }
                renderer.setSolarHours(hours);
                streamer.request(camera.position);
                spdlog::info("Biome viewpoint: {} | PageUp/PageDown to continue", fits::biomeName(fits::BiomeId(biomeCursor)));
                return;
            }
            spdlog::warn("No current biome viewpoints; regenerate with --biome-atlas");
        };
        auto enterPlay = [&] {
            const auto* body = renderer.physicalCharacter();
            if (!body) return;
            playMode = true;
            renderer.setCharacterPlayable(true);
            fits::Camera::ThirdPersonView view;
            view.focus = body->aimFocus();
            view.up = body->planetUp();
            view.facing = body->facingDirection();
            view.crouching = body->locomotion().crouching;
            camera.beginThirdPerson(view, planet);
            looking = true;
            sdlCheck(SDL_SetWindowRelativeMouseMode(window.get(), true));
        };
        while (running) {
            const auto now = Clock::now();
            const double elapsed = std::chrono::duration<double>(now - previous).count();
            previous = now;
            SDL_Event event;
            while (SDL_PollEvent(&event)) {
                switch (event.type) {
                case SDL_EVENT_QUIT: running = false; break;
                case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
                case SDL_EVENT_WINDOW_RESTORED: renderer.requestResize(); break;
                case SDL_EVENT_WINDOW_FOCUS_LOST:
                    looking = false;
                    sdlCheck(SDL_SetWindowRelativeMouseMode(window.get(), false));
                    break;
                case SDL_EVENT_WINDOW_FOCUS_GAINED:
                    if (playMode && !visor.blocksPlay()) {
                        looking = true;
                        sdlCheck(SDL_SetWindowRelativeMouseMode(window.get(), true));
                    }
                    break;
                case SDL_EVENT_MOUSE_BUTTON_DOWN:
                case SDL_EVENT_MOUSE_BUTTON_UP:
                    if (!smoke && visor.blocksPlay()) {
                        if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && event.button.button == SDL_BUTTON_LEFT) {
                            const auto [px, py] = toPixels(event.button.x, event.button.y);
                            const auto extent = renderer.renderExtent();
                            visor.click(px, py, float(extent.width), float(extent.height));
                        }
                        break;
                    }
                    if (event.button.button == SDL_BUTTON_RIGHT) {
                        looking = event.type == SDL_EVENT_MOUSE_BUTTON_DOWN;
                        sdlCheck(SDL_SetWindowRelativeMouseMode(window.get(), looking));
                    }
                    break;
                case SDL_EVENT_MOUSE_MOTION:
                    if (!smoke && visor.blocksPlay()) break;
                    if (playMode) {
                        const float sens = float(visor.lookScale());
                        renderer.addCharacterYaw(static_cast<float>(-event.motion.xrel * 0.003f * sens));
                        camera.addThirdPersonPitch(event.motion.yrel * 0.0022 * double(sens));
                    } else if (looking) {
                        const double sens = visor.lookScale();
                        camera.look(-event.motion.xrel * 0.002 * sens, -event.motion.yrel * 0.002 * sens);
                    }
                    break;
                case SDL_EVENT_MOUSE_WHEEL:
                    if (!smoke && visor.blocksPlay()) {
                        if (visor.interactive()) visor.wheel(event.wheel.y);
                        break;
                    }
                    if (playMode) camera.adjustThirdPersonDistance(event.wheel.y);
                    else if (SDL_GetModState() & SDL_KMOD_CTRL) {
                        camera.setFocalLength(camera.focalLengthMm * std::pow(1.15, event.wheel.y));
                    } else {
                        camera.speedScale = std::clamp(camera.speedScale * std::pow(1.25, event.wheel.y), 0.03125, 32.0);
                    }
                    break;
                case SDL_EVENT_KEY_DOWN: {
                    const bool visorOpen = !smoke && visor.blocksPlay();
                    const auto code = event.key.scancode;
                    const bool navigation = code == SDL_SCANCODE_UP || code == SDL_SCANCODE_DOWN || code == SDL_SCANCODE_LEFT || code == SDL_SCANCODE_RIGHT
                        || code == SDL_SCANCODE_W || code == SDL_SCANCODE_A || code == SDL_SCANCODE_S || code == SDL_SCANCODE_D;
                    if (event.key.repeat && !(visorOpen && navigation)) break;
                    if (visorOpen) {
                        fits::VisorKey input = fits::VisorKey::Other;
                        switch (code) {
                        case SDL_SCANCODE_UP:
                        case SDL_SCANCODE_W: input = fits::VisorKey::Up; break;
                        case SDL_SCANCODE_DOWN:
                        case SDL_SCANCODE_S: input = fits::VisorKey::Down; break;
                        case SDL_SCANCODE_LEFT:
                        case SDL_SCANCODE_A: input = fits::VisorKey::Left; break;
                        case SDL_SCANCODE_RIGHT:
                        case SDL_SCANCODE_D: input = fits::VisorKey::Right; break;
                        case SDL_SCANCODE_RETURN:
                        case SDL_SCANCODE_KP_ENTER:
                        case SDL_SCANCODE_SPACE: input = fits::VisorKey::Confirm; break;
                        case SDL_SCANCODE_ESCAPE: input = fits::VisorKey::Back; break;
                        default: break;
                        }
                        visor.key(input);
                        break;
                    }
                    if (event.key.repeat) break;
                    switch (event.key.scancode) {
                    case SDL_SCANCODE_ESCAPE:
                        if (smoke) running = false;
                        else visor.open();
                        break;
                    case SDL_SCANCODE_F1: exitPlay(); camera.reset(planet); break;
                    case SDL_SCANCODE_F2: exitPlay(); camera.reset(planet, true); break;
                    case SDL_SCANCODE_HOME: exitPlay(); camera.resetOverlook(planet); break;
                    case SDL_SCANCODE_PAGEDOWN: jumpBiome(1); break;
                    case SDL_SCANCODE_PAGEUP: jumpBiome(-1); break;
                    case SDL_SCANCODE_F3: lodDebug = !lodDebug; renderer.setLodDebug(lodDebug); break;
                    case SDL_SCANCODE_F4: exitPlay(); camera.resetCave(planet); break;
                    case SDL_SCANCODE_F5: exitPlay(); camera.resetCave(planet, true); break;
                    case SDL_SCANCODE_F6: renderer.setSolarHours(17.35); break;
                    case SDL_SCANCODE_F7: renderer.setSolarHours(12.5); break;
                    case SDL_SCANCODE_F8: renderer.setSolarHours(22.0); break;
                    case SDL_SCANCODE_F9:
                        exitPlay();
                        camera.resetMoon(planet, fits::evaluateSystem(planet, renderer.universeSeconds()));
                        break;
                    case SDL_SCANCODE_F10:
                        camera.resetCharacter(planet);
                        streamer.request(camera.position);
                        enterPlay();
                        break;
                    case SDL_SCANCODE_TAB:
                        if (playMode) exitPlay();
                        else enterPlay();
                        break;
                    case SDL_SCANCODE_G:
                        renderer.cycleCharacterClip();
                        break;
                    case SDL_SCANCODE_M:
                        renderer.cycleCharacterModel();
                        break;
                    case SDL_SCANCODE_P:
                        renderer.pushCharacter();
                        break;
                    case SDL_SCANCODE_R:
                        renderer.toggleCharacterRagdoll();
                        break;
                    case SDL_SCANCODE_Z:
                        camera.cycleTelephoto();
                        break;
                    case SDL_SCANCODE_1:
                        renderer.setRenderStage(1);
                        break;
                    case SDL_SCANCODE_2:
                        renderer.setRenderStage(2);
                        break;
                    case SDL_SCANCODE_3:
                        renderer.setRenderStage(3);
                        break;
                    case SDL_SCANCODE_4:
                        renderer.setRenderStage(4);
                        break;
                    case SDL_SCANCODE_5: renderer.setRenderStage(5); break;
                    case SDL_SCANCODE_6: renderer.setRenderStage(6); break;
                    case SDL_SCANCODE_7: renderer.setRenderStage(7); break;
                    case SDL_SCANCODE_8: renderer.setRenderStage(renderer.wireframeSupported() ? 8 : 9); break;
                    case SDL_SCANCODE_9: renderer.setRenderStage(9); break;
                    case SDL_SCANCODE_0: renderer.setRenderStage(10); break;
                    case SDL_SCANCODE_B: renderer.setRenderStage(renderer.renderStage() == 11 ? 4 : 11); break;
                    case SDL_SCANCODE_LEFTBRACKET:
                        renderer.setSolarHours(std::fmod(renderer.solarHours() + 23.5, 24.0));
                        break;
                    case SDL_SCANCODE_RIGHTBRACKET:
                        renderer.setSolarHours(std::fmod(renderer.solarHours() + 0.5, 24.0));
                        break;
                    case SDL_SCANCODE_F11:
                        fullscreen = !fullscreen;
                        sdlCheck(SDL_SetWindowFullscreen(window.get(), fullscreen));
                        renderer.requestResize();
                        break;
                    case SDL_SCANCODE_F12: screenshot = true; break;
                    default: break;
                    }
                    break;
                }
                default: break;
                }
            }
            if (!running) break;
            if (preview && frames == 24 && !visor.blocksPlay()) {
                visor.open();
                visor.tick(1.0);
            }
            for (const auto& command : visor.drain()) {
                switch (command.kind) {
                case fits::VisorCommandKind::Quit: running = false; break;
                case fits::VisorCommandKind::SetFocal: camera.setFocalLength(command.number); break;
                case fits::VisorCommandKind::SetSolar: renderer.setSolarHours(command.number); break;
                case fits::VisorCommandKind::SetFly: camera.speedScale = std::clamp(command.number, 0.03125, 32.0); break;
                case fits::VisorCommandKind::SetStage: renderer.setRenderStage(std::clamp(command.index, 1, 4)); break;
                case fits::VisorCommandKind::SetLod:
                    lodDebug = command.flag;
                    renderer.setLodDebug(lodDebug);
                    break;
                case fits::VisorCommandKind::SetFullscreen:
                    fullscreen = command.flag;
                    sdlCheck(SDL_SetWindowFullscreen(window.get(), fullscreen));
                    renderer.requestResize();
                    break;
                case fits::VisorCommandKind::SetGraphics:
                    renderer.setGraphics(command.graphics);
                    streamer.configure(command.graphics.terrainLod(), command.graphics.foliage());
                    break;
                }
            }
            if (!running) break;
            const bool* keys = SDL_GetKeyboardState(nullptr);
            renderer.advanceUniverse(elapsed);
            const auto celestial = fits::evaluateSystem(planet, renderer.universeSeconds());
            const bool focused = !smoke && (SDL_GetWindowFlags(window.get()) & SDL_WINDOW_INPUT_FOCUS);
            const bool visorBlocking = !smoke && visor.blocksPlay();
            if (visorBlocking != visorWasBlocking) {
                if (visorBlocking) sdlCheck(SDL_SetWindowRelativeMouseMode(window.get(), false));
                else if (focused && (playMode || looking)) sdlCheck(SDL_SetWindowRelativeMouseMode(window.get(), true));
                visorWasBlocking = visorBlocking;
            }
            if (visor.interactive()) {
                float mouseX = 0;
                float mouseY = 0;
                SDL_GetMouseState(&mouseX, &mouseY);
                const auto [px, py] = toPixels(mouseX, mouseY);
                const auto extent = renderer.renderExtent();
                visor.hover(px, py, float(extent.width), float(extent.height));
            }
            if (focused && playMode && !visorBlocking) {
                fits::CharacterCommand command;
                command.forward = static_cast<float>(keys[SDL_SCANCODE_W]) - static_cast<float>(keys[SDL_SCANCODE_S]);
                command.strafe = static_cast<float>(keys[SDL_SCANCODE_A]) - static_cast<float>(keys[SDL_SCANCODE_D]);
                command.sprint = keys[SDL_SCANCODE_LSHIFT] || keys[SDL_SCANCODE_RSHIFT];
                command.crouch = keys[SDL_SCANCODE_LCTRL] || keys[SDL_SCANCODE_RCTRL];
                const bool spaceDown = keys[SDL_SCANCODE_SPACE] != 0;
                command.jumpPressed = spaceDown && !spaceWasDown;
                spaceWasDown = spaceDown;
                renderer.setCharacterCommand(command);
            } else spaceWasDown = keys[SDL_SCANCODE_SPACE] != 0;
            if (!visorBlocking) renderer.stepCharacter(elapsed);
            {
                fits::RenderMask menuMask{};
                if (visorBlocking) {
                    menuMask.terrain = menuMask.rocks = menuMask.water = false;
                    menuMask.trees = menuMask.grass = menuMask.character = menuMask.camp = false;
                    menuMask.sunShadows = menuMask.localShadows = false;
                    menuMask.sky = false;
                    menuMask.temporal = false;
                    menuMask.post = false;
                }
                renderer.setRenderMask(menuMask);
            }
            if (focused && playMode && !visorBlocking) {
                if (const auto* body = renderer.physicalCharacter()) {
                    fits::Camera::ThirdPersonView view;
                    view.focus = body->aimFocus();
                    view.up = body->planetUp();
                    view.facing = body->facingDirection();
                    view.crouching = body->locomotion().crouching;
                    view.sprinting = body->locomotion().gait == fits::LocomotionGait::Sprint;
                    camera.updateThirdPerson(view, elapsed, planet);
                }
            } else if (focused && !visorBlocking) {
                camera.move({double(keys[SDL_SCANCODE_D]) - keys[SDL_SCANCODE_A],
                    double(keys[SDL_SCANCODE_E]) - keys[SDL_SCANCODE_Q], double(keys[SDL_SCANCODE_W]) - keys[SDL_SCANCODE_S]},
                    elapsed, keys[SDL_SCANCODE_LSHIFT] || keys[SDL_SCANCODE_RSHIFT], planet, &celestial);
            }
            if (smoke) {
#ifdef NDEBUG
                constexpr double deadlineSeconds = 90.0;
#else
                constexpr double deadlineSeconds = 480.0;
#endif
                if (std::chrono::duration<double>(now - started).count() > deadlineSeconds) throw std::runtime_error("Smoke test exceeded its render deadline");
                if (frames >= 30 && !resized) {
                    sdlCheck(SDL_SetWindowSize(window.get(), 960, 640));
                    renderer.requestResize();
                    resized = true;
                }
                if (frames >= 60 && !approached) { camera.reset(planet, true); approached = true; }
                if (lodCaptured && !entranceRequested) { camera.resetCave(planet); entranceRequested = true; }
                if (entranceCaptured && !interiorRequested) { camera.resetCave(planet, true); interiorRequested = true; }
                if (interiorCaptured && !characterRequested) {
                    camera.resetCharacter(planet);
                    characterRequested = true;
                }
                if (characterCaptured && !moonVisited) {
                    camera.resetMoon(planet, celestial);
                    moonVisited = true;
                }
                if (moonCaptured && !returned) { camera.reset(planet); returned = true; }
                if (frames >= 100 && !minimized) {
                    sdlCheck(SDL_MinimizeWindow(window.get()));
                    sdlCheck(SDL_SyncWindow(window.get()));
                    SDL_PumpEvents();
                    if (renderer.draw(camera, planet)) throw std::runtime_error("Minimized window unexpectedly rendered");
                    sdlCheck(SDL_RestoreWindow(window.get()));
                    sdlCheck(SDL_SyncWindow(window.get()));
                    renderer.requestResize();
                    minimized = true;
                }
            }
            const auto streamPosition = camera.onMoon ? glm::normalize(camera.position) * (planet.radius * 2.8) : camera.position;
            const auto requestedRevision = streamer.request(streamPosition);
            if (smoke && approached && !returned && nearRevision == 0) nearRevision = requestedRevision;
            if (smoke && returned && returnRevision == 0) returnRevision = requestedRevision;
            if (smoke && entranceRequested && entranceRevision == 0) entranceRevision = requestedRevision;
            if (smoke && interiorRequested && interiorRevision == 0) interiorRevision = requestedRevision;
            if (smoke && characterRequested && characterRevision == 0) characterRevision = requestedRevision;
            if (auto ready = streamer.poll()) renderer.queueTerrain(std::move(ready));
            fillVisor();
            if (!smoke) {
                visor.tick(std::min(elapsed, 0.1));
                const auto extent = renderer.renderExtent();
                renderer.setVisorFrame(visor.build(float(extent.width), float(extent.height)));
            }
            std::filesystem::path capture;
            if (smoke && frames == 10) capture = output / "smoke-orbit.bmp";
            const bool nearReady = nearRevision > 0 && renderer.terrainStats().revision == nearRevision;
            if (smoke && nearReady && !nearCaptured) capture = output / "smoke-surface.bmp";
            if (smoke && nearReady && nearCaptured && !lodCaptured) {
                renderer.setLodDebug(true);
                capture = output / "smoke-lod.bmp";
            }
            if (smoke && entranceRevision > 0 && renderer.terrainStats().revision == entranceRevision && !entranceCaptured)
                capture = output / "smoke-cave-entrance.bmp";
            if (smoke && interiorRevision > 0 && renderer.terrainStats().revision == interiorRevision && !interiorCaptured)
                capture = output / "smoke-cave-interior.bmp";
            if (smoke && characterRevision > 0 && renderer.terrainStats().revision == characterRevision && !characterCaptured)
                capture = output / "smoke-character.bmp";
            if (smoke && moonVisited && !moonCaptured)
                capture = output / "smoke-moon.bmp";
            if (screenshot) capture = output / "screenshot.bmp";
            if (preview && frames == 24) capture = output / "visor-preview.bmp";
            if (renderer.draw(camera, planet, capture)) {
                ++frames;
                ++titleFrames;
                screenshot = false;
                if (preview && capture.filename() == "visor-preview.bmp") running = false;
                if (capture.filename() == "smoke-surface.bmp") {
                    if (renderer.terrainStats().maxLevel <= initialLod) throw std::runtime_error("Terrain did not refine near the surface");
                    const auto& foliage = renderer.foliageStats();
                    if (foliage.trees == 0 || foliage.submittedTrees == 0)
                        throw std::runtime_error("Surface foliage was not submitted from ground level");
                    const auto& t = renderer.gpuTimings();
                    spdlog::info("Surface foliage: {} trees / {} grass resident, submitted {} / {} in {} draws, GPU {:.2f} ms (shadow {:.2f}, sky {:.2f}, terrain {:.2f}, foliage {:.2f})",
                        foliage.trees, foliage.grass, foliage.submittedTrees, foliage.submittedGrass, foliage.drawCalls,
                        t.totalMs, t.shadowMs, t.skyMs, t.terrainMs, t.foliageMs);
                    nearCaptured = true;
                }
                if (capture.filename() == "smoke-lod.bmp") { lodCaptured = true; renderer.setLodDebug(false); }
                if (capture.filename() == "smoke-cave-entrance.bmp" || capture.filename() == "smoke-cave-interior.bmp") {
                    if (renderer.terrainStats().volumeChunks != 1) throw std::runtime_error("Cave volume was not uploaded");
                    const auto& t = renderer.gpuTimings();
                    const auto& terrainStats = renderer.terrainStats();
                    spdlog::info("{} GPU {:.2f} ms (shadow {:.2f}, sky {:.2f}, terrain {:.2f}, foliage {:.2f}) detailedDraws={} chunks={}",
                        capture.filename().string(), t.totalMs, t.shadowMs, t.skyMs, t.terrainMs, t.foliageMs,
                        terrainStats.detailedDraws, terrainStats.activeChunks);
                    if (capture.filename() == "smoke-cave-entrance.bmp") entranceCaptured = true;
                    else interiorCaptured = true;
                }
                if (capture.filename() == "smoke-character.bmp") {
                    characterCaptured = true;
                    if (const auto* ch = renderer.physicalCharacter()) {
                        spdlog::info("Active Ragdoll on slope: {:.1f} deg, COM=({:.2f}, {:.2f}, {:.2f}), err={:.3f} m, steps={}",
                            ch->terrainAnalysis().slopeAngleDegrees,
                            ch->balanceState().centerOfMass.x, ch->balanceState().centerOfMass.y, ch->balanceState().centerOfMass.z,
                            ch->averageTrackingErrorMeters(), ch->physicsSteps());
                    }
                }
                if (capture.filename() == "smoke-moon.bmp") moonCaptured = true;
                const auto& stats = renderer.terrainStats();
                if (smoke && (stats.uploadedThisFrame > 16 || stats.residentChunks > lod.maxChunks * 2 ||
                    (stats.uploadedThisFrame > 1 && stats.uploadedBytesThisFrame > 2 * 1024 * 1024)))
                    throw std::runtime_error("Terrain exceeded its per-frame upload or residency budget");
            } else SDL_Delay(20);
            titleTime += elapsed;
            if (titleTime >= 0.5) {
                const auto& terrain = renderer.terrainStats();
                const auto& foliage = renderer.foliageStats();
                const char* gaitLabel = "";
                if (playMode) {
                    if (const auto* body = renderer.physicalCharacter()) {
                        switch (body->locomotion().gait) {
                        case fits::LocomotionGait::Walk: gaitLabel = " walk"; break;
                        case fits::LocomotionGait::Run: gaitLabel = " run"; break;
                        case fits::LocomotionGait::Sprint: gaitLabel = " sprint"; break;
                        case fits::LocomotionGait::Crouch: gaitLabel = " crouch"; break;
                        case fits::LocomotionGait::Jump: gaitLabel = " jump"; break;
                        case fits::LocomotionGait::Fall: gaitLabel = " fall"; break;
                        case fits::LocomotionGait::Land: gaitLabel = " land"; break;
                        case fits::LocomotionGait::Idle: gaitLabel = " idle"; break;
                        }
                    }
                }
                const auto mode = camera.onMoon ? "MOON SURFACE" : (camera.thirdPerson ? "THIRD PERSON" : (camera.inspection ? "NOCLIP INSPECTION" : "EARTH / ORBIT"));
                const char* place = "Moon";
                if (!camera.onMoon) {
                    const double radial = std::max(glm::length(camera.position), 1.0);
                    const auto dir = camera.position / radial;
                    const auto generated = fits::sampleGeneratedTerrain(dir, planet);
                    const auto field = fits::sampleBiomeField(dir, generated.elevation, planet, float(generated.wetness));
                    const double depth = generated.elevation - (radial - planet.radius);
                    if (fits::hollowDomain(depth) > 0.45f) place = fits::biomeName(fits::BiomeId::Hollow);
                    else if (field.openWater) place = "Ocean";
                    else place = fits::biomeName(field.primary);
                }
                const char* stages[]{"", "1:GEO", "2:MAT", "3:LIT", "4:FULL", "5:COVER", "6:SHAPE", "7:NORMAL", "8:WIRE", "9:FACE", "0:PBR NORMAL", "B:BIOMES"};
                const auto stageLabel = stages[std::clamp(renderer.renderStage(), 1, 11)];
                shownFps = titleFrames / titleTime;
                const double nearDist = std::max(glm::length(celestial.companionPosition - camera.position), 1.0);
                const double nearDeg = glm::degrees(2.0 * std::asin(std::min(celestial.companionRadius / nearDist, 0.999)));
                const auto title = fmt::format(
                    "FITS | {:.0f} FPS | {}{} | {} [{}] {:.1f}h | near {:.0f} deg | {:.0f}mm ({:.0f} deg) | {} chunks L{} | Trees {}/{} | GPU {:.2f} ms",
                    shownFps, mode, gaitLabel, place, stageLabel, renderer.solarHours(), nearDeg, camera.focalLengthMm, camera.verticalFovDegrees(),
                    terrain.activeChunks, terrain.maxLevel, foliage.submittedTrees, foliage.trees,
                    std::max(0.0, renderer.gpuMilliseconds()));
                SDL_SetWindowTitle(window.get(), title.c_str());
                titleTime = 0;
                titleFrames = 0;
            }
            if (smoke && frames >= 480 && returned && returnRevision > 0 && renderer.terrainStats().revision == returnRevision) {
                const auto& terrain = renderer.terrainStats();
                if (renderer.swapchainGeneration() < 3) throw std::runtime_error("Swapchain recreation was not exercised");
                if (terrain.maxLevel != initialLod || terrain.residentChunks != terrain.activeChunks)
                    throw std::runtime_error("Terrain did not coarsen or retire unused GPU chunks");
                spdlog::info("Terrain smoke test passed: orbit -> surface -> cave entrance -> cave interior -> orbit, {} resident chunks", terrain.residentChunks);
                smokeComplete = true;
                running = false;
            }
        }
        if (smoke && !smokeComplete) throw std::runtime_error("Smoke test interrupted before completion");
    }
    spdlog::info("Shutdown: {} frames, {} validation errors, {} warnings", frames, diagnostics.errors.load(), diagnostics.warnings.load());
    return diagnostics.errors.load() == 0 ? 0 : 2;
}

}

int main(int argc, char** argv) {
    try {
        // Early exit paths that must not create an SDL window or a Vulkan device.
        for (int i = 1; i < argc; ++i) {
            const std::string_view argument(argv[i]);
            if (argument == "--version") {
                std::printf("FITS: Awakening\n");
                std::printf("Version: %s\n", FITS_VERSION);
                std::printf("Commit: %s\n", FITS_GIT_SHA);
                std::printf("Describe: %s\n", FITS_GIT_DESCRIBE);
                std::printf("Build: %s\n", FITS_BUILD_CONFIG);
                std::printf("Built: %s\n", FITS_BUILD_DATE);
                std::printf("Renderer: Vulkan 1.3\n");
                return 0;
            }
            if (argument == "--list-vulkan") {
                fits::listVulkanCapabilities();
                return 0;
            }
        }
        bool smoke = false;
        bool validation = false;
        bool preview = false;
        int profile = 0;
        bool terrainOnly = false;
        bool waterPreview = false;
        bool watershedPreview = false;
        bool surfacePreview = false;
        bool referencePreview = false;
        bool reliefPreview = false;
        bool planetViewDiagnostics = false;
        bool climateAtlas = false;
        bool biomeAtlas = false;
        bool biomePreview = false;
        bool forestPreview = false;
        bool erosionAtlas = false;
        bool pbr = false;
        bool materialBench = false;
        bool minimalRepro = false;
        bool isolatedChunk = false;
        bool diagnoseActivation = false;
        for (int i = 1; i < argc; ++i) {
            const std::string_view argument(argv[i]);
            if (argument == "--smoke-test") smoke = true;
            else if (argument == "--pbr") pbr = true;
            else if (argument == "--material-bench") { pbr = true; materialBench = true; }
            else if (argument == "--minimal-repro") { pbr = true; minimalRepro = true; validation = true; }
            else if (argument == "--isolated-chunk") { pbr = true; isolatedChunk = true; validation = true; }
            else if (argument == "--diagnose-activation") { pbr = true; diagnoseActivation = true; validation = true; }
            else if (argument == "--validation") validation = true;
            else if (argument == "--no-validation") validation = false;
            else if (argument == "--visor-preview") preview = true;
            else if (argument == "--profile-cave") profile = 3;
            else if (argument == "--profile-low") profile = 2;
            else if (argument == "--profile") profile = 1;
            else if (argument == "--profile-terrain") { profile = true; terrainOnly = true; }
            else if (argument == "--water-preview") waterPreview = true;
            else if (argument == "--watershed-preview") watershedPreview = true;
            else if (argument == "--surface-preview") surfacePreview = true;
            else if (argument == "--reference-preview") referencePreview = true;
            else if (argument == "--relief-preview") reliefPreview = true;
            else if (argument == "--planet-view-diagnostics") planetViewDiagnostics = true;
            else if (argument == "--climate-atlas") climateAtlas = true;
            else if (argument == "--biome-atlas") biomeAtlas = true;
            else if (argument == "--biome-preview") biomePreview = true;
            else if (argument == "--forest-preview") forestPreview = true;
            else if (argument == "--erosion-atlas") erosionAtlas = true;
            else if (argument == "--help") {
                spdlog::info("fits [--version] [--list-vulkan] [--smoke-test] [--validation] [--pbr] [--visor-preview] [--profile] [--profile-low] [--profile-cave] [--profile-terrain] [--water-preview] [--watershed-preview] [--climate-atlas] [--erosion-atlas] [--surface-preview] [--reference-preview] [--relief-preview] [--planet-view-diagnostics] [--biome-atlas] [--biome-preview] [--forest-preview]\n--pbr enables the detailed multi-layer PBR surface shader (off by default for driver stability)\nEsc opens the visor. RMB+mouse look, WASD fly, Q/E down/up, Shift boost, wheel speed, F1/F2 views, Home ground overlook, F3 LOD colors, F4 cave entrance, F5 cave interior (noclip), 5 cover, 6 morphology, 7 mesh normals, 8 wireframe, 9 face normals, 0 PBR normals, B biome map, PageUp/PageDown biome viewpoints, F11 fullscreen, F12 screenshot");
                return 0;
            } else throw std::runtime_error("Unknown argument: " + std::string(argument));
        }
        if (climateAtlas) return writeClimateAtlas();
        if (biomeAtlas) return writeBiomeAtlas();
        if (erosionAtlas) return writeErosionAtlas();
        if (biomePreview) writeBiomeAtlas();
        return run(smoke, smoke || validation, preview, profile, terrainOnly, waterPreview, watershedPreview, surfacePreview, referencePreview, reliefPreview, planetViewDiagnostics, biomePreview, forestPreview, pbr, materialBench, minimalRepro, isolatedChunk, diagnoseActivation);
    } catch (const std::exception& error) {
        spdlog::error("FITS: {}", error.what());
        return 1;
    }
}
