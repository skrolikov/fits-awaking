#version 450
#extension GL_GOOGLE_include_directive : require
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

// FITS_DIAG_SKIP: bitmask of branches to skip
//   bit 0 (1) = skip distant branch (distanceToCamera > 18000)
//   bit 1 (2) = skip interior branch (interior >= 1.0)
#ifndef FITS_DIAG_SKIP
#define FITS_DIAG_SKIP 0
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
    float rawCavity = clamp(cavityWeight, 0.0, 1.0);
    bool surfaceRock = biomeHollow < -0.5;
    float normalDetail = max(rawCavity, 1.0 - smoothstep(5000.0, 100000.0, distanceToCamera));
    vec3 uploadedN = normalize(mix(radial, normalize(worldNormal), normalDetail));
    vec3 faceN = normalize(cross(dFdx(relativePosition), dFdy(relativePosition)));
    if (dot(faceN, uploadedN) < 0.0) faceN = -faceN;
    float correction = max(0.25 - dot(uploadedN, faceN), 0.0) * (1.0 - rawCavity)
        * (1.0 - smoothstep(2500.0, 6000.0, distanceToCamera));
    vec3 geomN = normalize(uploadedN + faceN * correction);
    float slope = 1.0 - max(dot(geomN, radial), 0.0);
    float underground = smoothstep(0.92, 0.999, rawCavity) + rawCavity * (1.0 - smoothstep(0.05, 0.45, dot(geomN, radial)));
    float interior = clamp(underground, 0.0, 1.0);
    float planetSun = dot(radial, light);
    float goldenHour = smoothstep(-0.08, 0.14, planetSun) * (1.0 - smoothstep(0.16, 0.42, planetSun));
    float dayFactor = smoothstep(-0.16, 0.24, planetSun);

    // Distant branch
    #if (FITS_DIAG_SKIP & 1) == 0
    if (distanceToCamera > 18000.0 && interior < 0.01) {
        float landW = smoothstep(-120.0, 380.0, terrainHeight);
        float lat = abs(radial.y);
        float ice = terrainSnow(radial, normalize(worldNormal), terrainHeight) * landW;
        vec3 tint = biomeBlend;
        vec3 albedo = mix(vec3(0.012, 0.045, 0.095), vec3(0.085, 0.115, 0.055) * tint, landW);
        albedo = mix(albedo, vec3(0.78, 0.83, 0.90), ice);
        float cloud = smoothstep(0.48, 0.74, sampleSynoptic(radial) * 0.72 + noise(radial * 5.5) * 0.28);
        vec3 n = normalize(mix(radial, geomN, 0.25));
        float ndotl = max(dot(n, light), 0.0);
        float day = smoothstep(-0.22, 0.42, dot(radial, light));
        day = day * day * (3.0 - 2.0 * day);
        vec3 color = albedo * vec3(1.08, 1.02, 0.94) * (0.035 + ndotl * day);
        float oceanSpec = pow(max(dot(n, normalize(light + view)), 0.0), mix(180.0, 64.0, goldenHour)) * (1.0 - landW) * day;
        color += vec3(1.35, 1.22, 1.02) * oceanSpec * (0.45 + goldenHour);
        vec3 cloudLit = mix(vec3(0.05, 0.07, 0.12), mix(vec3(0.96, 0.97, 0.99), vec3(1.12, 0.78, 0.52), goldenHour * 0.7), day);
        color = mix(color, cloudLit, cloud * 0.88);
        outColor = vec4(acesFilm(color * exposure), 1.0);
        return;
    }
    #endif

    // Interior branch
    #if (FITS_DIAG_SKIP & 2) == 0
    if (interior >= 1.0 && stage <= 4) {
        float rockLayer, secondaryLayer, share;
        resolveBedrock(rockLayer, secondaryLayer, share);
        vec3 localNormal = vec3(dot(geomN, refEast), dot(geomN, refUp), dot(geomN, refNorth));
        SurfaceSample stone = sampleTriplanarMaterial(localPos, localNormal, rockLayer, 0.0, localDerivativeX, localDerivativeY);
        if (share < 0.985 && abs(rockLayer - secondaryLayer) > 0.5)
            stone = mixSurfaceShare(stone, sampleTriplanarMaterial(localPos, localNormal, secondaryLayer, 0.0, localDerivativeX, localDerivativeY), share);
        vec3 geologicalPosition = materialPosition(radial);
        RockStructure structure = rockStructure(geologicalPosition.x, geologicalPosition.y, geologicalPosition.z, terrainHeight,
            bedrockWeights.y, dot(bedrockWeights, vec4(0.95, 0.45, 0.80, 0.60)), sceneUBO.material.y);
        vec3 albedo = stone.albedo * (1.0 - structure.joint * 0.035);
        if (biomeHollow > 0.01) albedo *= mix(1.0, 0.78, biomeHollow);
        float detail = 1.0 - smoothstep(450.0, 1800.0, distanceToCamera);
        float ao = mix(1.0, clamp(stone.ao, 0.3, 1.0), detail);
        vec3 gradient = stone.normalLocal * detail;
        vec3 normal = normalize(geomN + refEast * gradient.x + refUp * gradient.y + refNorth * gradient.z);
        float lamp = (0.55 + 0.45 * max(dot(normal, view), 0.0)) * 1.6
            / (1.0 + distanceToCamera * distanceToCamera / 900.0);
        vec3 color = albedo * (vec3(0.085, 0.078, 0.068) * ao + vec3(1.05, 0.98, 0.90) * lamp);
        outColor = vec4(acesFilm(color * exposure), 1.0);
        return;
    }
    #endif

    // Diagnostic: output interior value as color (R=rawCavity, G=interior, B=dot(geomN,radial))
    outColor = vec4(rawCavity, interior, 1.0 - slope, 1.0);
}
