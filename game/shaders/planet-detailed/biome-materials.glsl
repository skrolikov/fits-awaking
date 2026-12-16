void surfaceLayers(float biomeId, out float grassL, out float mossL, out float soilL, out float gravelL, out float rockL, out float snowL) {
    int b = int(floor(biomeId + 0.5));
    grassL = 2.0; mossL = 4.0; soilL = 14.0; gravelL = 19.0; rockL = 25.0; snowL = 35.0;
#define FITS_PALETTE(id, grass, moss, soil, gravel, rock, snow) if (b == id) { grassL = float(grass); mossL = float(moss); soilL = float(soil); gravelL = float(gravel); rockL = float(rock); snowL = float(snow); return; }
#include "../../src/world/TerrainPalettes.inc"
#undef FITS_PALETTE
}

SurfaceSample mixSurfaceShare(SurfaceSample primary, SurfaceSample secondary, float share) {
    float m = clamp(share, 0.0, 1.0);
    primary.albedo = mix(secondary.albedo, primary.albedo, m);
    primary.roughness = mix(secondary.roughness, primary.roughness, m);
    primary.normalXY = mix(secondary.normalXY, primary.normalXY, m);
    primary.normalLocal = mix(secondary.normalLocal, primary.normalLocal, m);
    primary.height = mix(secondary.height, primary.height, m);
    primary.ao = mix(secondary.ao, primary.ao, m);
    return primary;
}

SurfaceSample mixShare(SurfaceSample primary, SurfaceSample secondary) {
    return mixSurfaceShare(primary, secondary, shadeShare);
}

SurfaceSample sampleBiomePlanar(vec2 uv, float primaryLayer, float secondaryLayer) {
    SurfaceSample primary = sampleHorizonPlanar(uv, primaryLayer);
    if (shadeShare > 0.985 || abs(primaryLayer - secondaryLayer) < 0.5) return primary;
    return mixShare(primary, sampleHorizonPlanar(uv, secondaryLayer));
}

float gauss(float value, float center, float width) {
    float delta = (value - center) / max(width, 0.04);
    return exp(-delta * delta);
}

void considerBiome(float id, float score, inout float primary, inout float secondary, inout float best, inout float second, inout float third) {
    if (score > best) {
        third = second;
        secondary = primary;
        second = best;
        primary = id;
        best = score;
    } else if (score > second) {
        third = second;
        secondary = id;
        second = score;
    } else {
        third = max(third, score);
    }
}

void resolveBedrock(out float primary, out float secondary, out float share) {
    vec4 rocks = max(bedrockWeights, vec4(0));
    primary = 33.0;
    secondary = 28.0;
    float best = rocks.x;
    float second = rocks.y;
    float third = 0.0;
    if (second > best) {
        primary = 28.0;
        secondary = 33.0;
        float previous = best; best = second; second = previous;
    }
    considerBiome(29.0, rocks.z, primary, secondary, best, second, third);
    considerBiome(26.0, rocks.w, primary, secondary, best, second, third);
    share = surfacePaletteShare(best, second, third);
}

