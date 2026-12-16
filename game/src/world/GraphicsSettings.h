#pragma once

#include "world/Foliage.h"
#include "world/Planet.h"
#include <array>
#include <cstdint>

namespace fits {

enum class GraphicsTier : std::uint8_t { Low, Medium, High, Ultra, Cinematic };

struct GraphicsSettings {
    GraphicsTier textures = GraphicsTier::High;
    GraphicsTier shadows = GraphicsTier::High;
    GraphicsTier vegetation = GraphicsTier::High;
    GraphicsTier clouds = GraphicsTier::High;
    GraphicsTier fog = GraphicsTier::High;
    GraphicsTier terrain = GraphicsTier::High;
    GraphicsTier water = GraphicsTier::High;

    void setAll(GraphicsTier tier) {
        textures = shadows = vegetation = clouds = fog = terrain = water = tier;
    }

    bool uniform() const {
        const auto tier = textures;
        return shadows == tier && vegetation == tier && clouds == tier && fog == tier && terrain == tier && water == tier;
    }

    bool operator==(const GraphicsSettings&) const = default;

    float anisotropy() const {
        switch (textures) {
        case GraphicsTier::Low: return 1.0f;
        case GraphicsTier::Medium: return 4.0f;
        case GraphicsTier::Ultra: return 12.0f;
        case GraphicsTier::Cinematic: return 16.0f;
        default: return 8.0f;
        }
    }

    float terrainMipBias() const {
        switch (textures) {
        case GraphicsTier::Low: return 0.85f;
        case GraphicsTier::Medium: return 0.25f;
        case GraphicsTier::Ultra: return -0.125f;
        case GraphicsTier::Cinematic: return -0.25f;
        default: return 0.0f;
        }
    }

    float grassMipBias() const {
        switch (textures) {
        case GraphicsTier::Low: return 0.40f;
        case GraphicsTier::Medium: return 0.0f;
        case GraphicsTier::Ultra: return -0.45f;
        case GraphicsTier::Cinematic: return -0.55f;
        default: return -0.35f;
        }
    }

    std::uint32_t shadowMapSize() const {
        switch (shadows) {
        case GraphicsTier::Low: return 1024u;
        case GraphicsTier::Ultra: return 2304u;
        case GraphicsTier::Cinematic: return 2560u;
        default: return 2048u;
        }
    }

    int shadowCascades() const {
        switch (shadows) {
        case GraphicsTier::Low: return 1;
        case GraphicsTier::Medium: return 2;
        default: return 3;
        }
    }

    std::array<float, 3> shadowRadii() const {
        switch (shadows) {
        case GraphicsTier::Low: return {48.0f, 48.0f, 48.0f};
        case GraphicsTier::Medium: return {42.0f, 180.0f, 180.0f};
        case GraphicsTier::Ultra: return {44.0f, 156.0f, 650.0f};
        case GraphicsTier::Cinematic: return {46.0f, 164.0f, 680.0f};
        default: return {42.0f, 150.0f, 620.0f};
        }
    }

    bool filteredShadows() const { return shadows != GraphicsTier::Low; }

    bool foliageCastsShadows() const {
        return vegetation != GraphicsTier::Low && shadows != GraphicsTier::Low;
    }

    FoliageSettings foliage() const {
        switch (vegetation) {
        case GraphicsTier::Low: return {700.0, 140.0, 4000, 5000};
        case GraphicsTier::Medium: return {1500.0, 280.0, 14000, 14000};
        case GraphicsTier::Ultra: return {2900.0, 510.0, 39600, 40000};
        case GraphicsTier::Cinematic: return {3000.0, 520.0, 43200, 44000};
        default: return {};
        }
    }

    LodSettings terrainLod() const {
        switch (terrain) {
        case GraphicsTier::Low: return {1, 10, 12, 128, 1.70};
        case GraphicsTier::Medium: return {1, 12, 16, 224, 1.45};
        case GraphicsTier::Ultra: return {1, 15, 32, 420, 1.32};
        case GraphicsTier::Cinematic: return {1, 16, 32, 456, 1.40};
        default: return {};
        }
    }

    float fogDensity() const {
        switch (fog) {
        case GraphicsTier::Low: return 1.85f;
        case GraphicsTier::Medium: return 1.25f;
        case GraphicsTier::Ultra: return 0.90f;
        case GraphicsTier::Cinematic: return 0.80f;
        default: return 1.0f;
        }
    }

    float cloudDetail() const {
        switch (clouds) {
        case GraphicsTier::Low: return 0.0f;
        case GraphicsTier::Medium: return 0.55f;
        case GraphicsTier::Ultra: return 1.25f;
        case GraphicsTier::Cinematic: return 1.50f;
        default: return 1.0f;
        }
    }

    int waterSize() const {
        switch (water) {
        case GraphicsTier::Low: return 48;
        case GraphicsTier::Medium: return 80;
        case GraphicsTier::Ultra: return 136;
        case GraphicsTier::Cinematic: return 144;
        default: return 128;
        }
    }
};

}
