#version 450
#extension GL_GOOGLE_include_directive : require
// Probes include the shared tier-gated modules; pin them to the Ultra path
// (3) so measurements reflect true full cost, not the silently-degraded Low path.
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

// Stage A localization probe. Identical interface to planet-detailed.frag.
// Compiles with -DFITS_DIAG_STEPS=N (1..5). Includes the first N of the five
// body modules. Steps 1..4 force a constant output so the probe isolates
// crash vs cost without depending on the final lighting pass.
#ifndef FITS_DIAG_STEPS
#define FITS_DIAG_STEPS 5
#endif

#ifndef FITS_EARLY_FX
#define FITS_EARLY_FX 1
#endif

#if FITS_EARLY_FX
layout(early_fragment_tests) in;
#endif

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
    #if FITS_DIAG_STEPS >= 2
    #include "planet-detailed/surface-geometry.glsl"
    #endif
    #if FITS_DIAG_STEPS >= 3
    #include "planet-detailed/material-selection.glsl"
    #endif
    #if FITS_DIAG_STEPS >= 4
    #include "planet-detailed/surface-composition.glsl"
    #endif
    #if FITS_DIAG_STEPS >= 5
    #include "planet-detailed/surface-lighting.glsl"
    #else
    outColor = vec4(0.3, 0.5, 0.2, 1.0);
    #endif
}
