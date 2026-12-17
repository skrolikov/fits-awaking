#pragma once

#include "world/Foliage.h"
#include "world/Planet.h"
#include <array>
#include <cstdint>

namespace fits {

enum class GraphicsTier : std::uint8_t { Low, Medium, High };

struct GraphicsSettings {
    GraphicsTier textures = GraphicsTier::High;
    GraphicsTier shadows = GraphicsTier::High;
    GraphicsTier vegetation = GraphicsTier::High;
    GraphicsTier clouds = GraphicsTier::High;
    GraphicsTier fog = GraphicsTier::High;
    GraphicsTier terrain = GraphicsTier::High;
    GraphicsTier water = GraphicsTier::High;
    GraphicsTier materials = GraphicsTier::High;

    void setAll(GraphicsTier tier) {
        textures = shadows = vegetation = clouds = fog = terrain = water = materials = tier;
    }

    bool uniform() const {
        const auto tier = textures;
        return shadows == tier && vegetation == tier && clouds == tier && fog == tier && terrain == tier && water == tier && materials == tier;
    }

    float materialQuality() const {
        return float(materials);
    }

    bool operator==(const GraphicsSettings&) const = default;

    float anisotropy() const {
        switch (textures) {
        case GraphicsTier::Low: return 1.0f;
        case GraphicsTier::Medium: return 4.0f;
        default: return 8.0f;
        }
    }

    float terrainMipBias() const {
        switch (textures) {
        case GraphicsTier::Low: return 0.85f;
        case GraphicsTier::Medium: return 0.25f;
        default: return 0.0f;
        }
    }

    float grassMipBias() const {
        switch (textures) {
        case GraphicsTier::Low: return 0.40f;
        case GraphicsTier::Medium: return 0.0f;
        default: return -0.35f;
        }
    }

    std::uint32_t shadowMapSize() const { return shadows == GraphicsTier::Low ? 1024u : 2048u; }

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
        default: return {};
        }
    }

    LodSettings terrainLod() const {
        switch (terrain) {
        case GraphicsTier::Low: return {1, 10, 12, 128, 1.70};
        case GraphicsTier::Medium: return {1, 12, 16, 224, 1.45};
        default: return {};
        }
    }

    float fogDensity() const {
        switch (fog) {
        case GraphicsTier::Low: return 1.85f;
        case GraphicsTier::Medium: return 1.25f;
        default: return 1.0f;
        }
    }

    float cloudDetail() const {
        switch (clouds) {
        case GraphicsTier::Low: return 0.0f;
        case GraphicsTier::Medium: return 0.55f;
        default: return 1.0f;
        }
    }

    int waterSize() const {
        switch (water) {
        case GraphicsTier::Low: return 48;
        case GraphicsTier::Medium: return 80;
        default: return 128;
        }
    }
};

}
