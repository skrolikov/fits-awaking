#version 450
#extension GL_GOOGLE_include_directive : require
// Pin shared tier-gated modules to the Ultra path (3) for true-cost measurement.
#define FITS_MAT_TIER 3
#include "biome.glsl"
#define FITS_FOREST_INLINE
#include "../src/world/ForestModel.inc"
#undef FITS_FOREST_INLINE
#define FITS_SURFACE_INLINE
#include "../src/world/TerrainSurfaceModel.inc"
#undef FITS_SURFACE_INLINE
#define FITS_ROCK_REAL float
#define FITS_ROCK_INLINE
#define FITS_ROCK_FLOOR(value) floor(value)
#include "../src/world/RockStructure.inc"
#undef FITS_ROCK_FLOOR
#undef FITS_ROCK_INLINE
#undef FITS_ROCK_REAL

// FITS_DIAG5_SKIP: bitmask of heavy blocks in surface-composition to skip
//   bit 0 (1) = terrainForest
//   bit 1 (2) = sampleSlopeMaterial (gravel triplanar)
//   bit 2 (4) = water noise (waveA/waveB)
//   bit 3 (8) = hydro (waterMap fetch)
#ifndef FITS_DIAG5_SKIP
#define FITS_DIAG5_SKIP 0
#endif

layout(early_fragment_tests) in;
layout(location = 0) in vec3 worldNormal;
layout(location = 1) in float terrainHeight;
layout(location = 2) in vec3 relativePosition;
layout(location = 3) in vec3 radialDirection;
layout(location = 4) flat in float lodColor;
layout(location = 5) in vec3 terrainPosition;
layout(location = 6) in float cavityWeight;
layout(location = 7) flat in vec4 sunLight;
layout(location = 8) in vec3 biomeBlend;
layout(location = 9) in vec4 morphologicalFields;
layout(location = 10) in vec4 bedrockWeights;
layout(location = 11) in float biomeHollow;
layout(location = 12) in vec4 geologicalProvinces;
layout(location = 13) in vec4 climaticFields;
layout(location = 14) in vec2 erosionFields;
layout(location = 15) in vec4 biomeEnvironment;
layout(location = 0) out vec4 outColor;
layout(set = 0, binding = 0) uniform sampler2D cloudCover;
layout(set = 0, binding = 1) uniform sampler2DArray shadowMap;
layout(set = 0, binding = 6) uniform sampler2DArray localShadowMap;
struct LocalLight {
    vec4 positionRadius;
    vec4 colorLayer;
    mat4 faceVP[6];
};
layout(set = 0, binding = 2) uniform SceneUBO {
    mat4 cascadeVP[3];
    vec4 sunDirectionExposure;
    vec4 earthCenterRadius;
    vec4 moonDirectionDistance;
    vec4 fogAnchor;
    vec4 cascadeRadius;
    vec4 localCount;
    LocalLight locals[2];
    vec4 hydro;
    vec4 material;
} sceneUBO;
layout(set = 0, binding = 8) uniform sampler2D waterMap;
layout(set = 0, binding = 3) uniform sampler2DArray terrainAlbedoRough;
layout(set = 0, binding = 4) uniform sampler2DArray terrainNormalHeightAo;

#include "planet-detailed/noise.glsl"
#include "planet-detailed/clouds.glsl"
#include "planet-detailed/shadows.glsl"
#include "planet-detailed/material-sampling.glsl"
#include "planet-detailed/biome-materials.glsl"
#include "planet-detailed/triplanar-materials.glsl"
#include "planet-detailed/snow.glsl"

void main() {
    #include "planet-detailed/camera-bodies.glsl"
    #include "planet-detailed/surface-geometry.glsl"
    #include "planet-detailed/material-selection.glsl"
    // surface-composition with skip gates:
    SurfaceSample base;
    base.albedo = vec3(0); base.roughness = 0.0; base.normalXY = vec2(0); base.normalLocal = vec3(0); base.height = 0.0; base.ao = 0.0;
    accumulateSurface(base, rock, covers.rock);
    accumulateSurface(base, ground, covers.soil);
    if (covers.grass > 0.001) {
        SurfaceSample lowCover = sampleBiomePlanar(horizonUV, grassL, grassB);
#if (FITS_DIAG5_SKIP & 1) == 0
        float woodland = forestSmooth(0.55, 0.95, shadeSurface.z);
        if (woodland > 0.001 && !surfaceRock && interior < 0.001) {
            ForestPattern forest = terrainForest(radial * (bodyRadius + terrainHeight));
            float glade = woodland * (1.0 - forest.litter);
            if (glade > 0.015) lowCover = mixSurfaceShare(lowCover, sampleHorizonPlanar(horizonUV, 39.0), 1.0 - glade);
        }
#endif
        accumulateSurface(base, lowCover, covers.grass);
    }
    if (covers.moss > 0.001) accumulateSurface(base, sampleBiomePlanar(horizonUV, mossL, mossB), covers.moss);
#if (FITS_DIAG5_SKIP & 2) == 0
    if (covers.gravel > 0.001) accumulateSurface(base, sampleSlopeMaterial(horizonUV, localPos, localN, materialSlope,
        gravelL, gravelB, localDerivativeX, localDerivativeY), covers.gravel);
#else
    if (covers.gravel > 0.001) accumulateSurface(base, sampleBiomePlanar(horizonUV, gravelL, gravelB), covers.gravel);
#endif
    if (covers.snow > 0.001) accumulateSurface(base, sampleBiomePlanar(horizonUV, snowL, snowB), covers.snow);
    float normalFade = 1.0 - smoothstep(450.0, 1800.0, distanceToCamera);
    vec3 landAlbedo = base.albedo;
    float surfaceRoughness = base.roughness;
    float microAO = mix(1.0, clamp(base.ao, 0.3, 1.0), normalFade);
    vec3 detailNormal = base.normalLocal * normalFade + mesoNormal * (1.0 - smoothstep(3000.0, 10000.0, distanceToCamera));
    vec3 n = normalize(geomN + refEast * detailNormal.x + refUp * detailNormal.y + refNorth * detailNormal.z);
    float mire = min(1.0, biomeOf(6.0) + biomeOf(23.0));
    float mirror = biomeOf(10.0);
    float ash = biomeOf(4.0);
    float coastH = terrainHeight;
    float seaShore = smoothstep(-2.0, 6.0, coastH);
    float waterDepth = 0.0;
    float hydroWeight = 0.0;
#if (FITS_DIAG5_SKIP & 8) == 0
    if (sceneUBO.hydro.w > 1.0) {
        vec2 hydroUv = (horizonUV - sceneUBO.hydro.xy) / (sceneUBO.hydro.z * sceneUBO.hydro.w) + 0.5;
        float hydroEdge = min(min(hydroUv.x, 1.0 - hydroUv.x), min(hydroUv.y, 1.0 - hydroUv.y));
        if (hydroEdge > 0.0) {
            waterDepth = texture(waterMap, clamp(hydroUv, 0.0, 1.0)).r;
            hydroWeight = smoothstep(0.0, 0.06, hydroEdge);
        }
    }
#endif
    float shore = surfaceRock ? 1.0 : mix(seaShore, 1.0, hydroWeight);
    float bog = mire * (1.0 - smoothstep(2.0, 22.0, terrainHeight)) * (1.0 - interior);
    landAlbedo = mix(landAlbedo, vec3(0.030, 0.045, 0.032), bog * 0.55);
    if (biomeHollow > 0.01) landAlbedo *= mix(1.0, 0.78, biomeHollow);
    surfaceRoughness = mix(surfaceRoughness, 0.16, mirror * 0.82);
    surfaceRoughness = mix(surfaceRoughness, 0.96, ash * 0.45);
    landAlbedo *= mix(1.0, 0.58, smoothstep(0.08, 1.4, waterDepth) * hydroWeight * (1.0 - interior));
    float column = mix(max(-coastH, 0.0), waterDepth, hydroWeight);
    float depth = clamp(column / 18.0, 0.0, 1.0);
    vec3 waterCol = mix(vec3(0.045, 0.16, 0.145), vec3(0.008, 0.032, 0.055), depth);
    vec3 albedo = mix(waterCol, landAlbedo, max(shore, interior));
    float waterMask = (1.0 - shore) * (1.0 - interior);
#if (FITS_DIAG5_SKIP & 4) == 0
    if (waterMask > 0.0) {
        float waveA = noise(localPos * 0.07);
        float waveB = noise(localPos * 0.19 + vec3(4.2, 1.0, 8.0));
        vec3 waterN = normalize(radial + east * waveA * 0.035 + north * waveB * 0.035);
        n = normalize(mix(n, waterN, waterMask));
        surfaceRoughness = mix(surfaceRoughness, 0.08, waterMask);
    }
#endif
    outColor = vec4(albedo, 1.0);
}
