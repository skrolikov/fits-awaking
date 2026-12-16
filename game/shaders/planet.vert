#version 450
#extension GL_GOOGLE_include_directive : require
#include "biome.glsl"

layout(location = 0) in vec3 localPosition;
layout(location = 1) in vec3 normal;
layout(location = 2) in float elevation;
layout(location = 3) in float cavity;
layout(location = 4) in float biomePrimary;
layout(location = 5) in float biomeSecondary;
layout(location = 6) in float biomeShare;
layout(location = 7) in float biomeHollow;
layout(location = 8) in vec4 geology;
layout(location = 9) in vec4 climate;
layout(location = 10) in vec2 erosion;
layout(location = 11) in vec4 morphology;
layout(location = 12) in vec4 bedrock;
layout(location = 13) in vec4 biomeEnvironment;

layout(push_constant) uniform Scene {
    mat4 viewProjection;
    vec4 patchRelative;
    vec4 patchDirection;
    vec4 sunDirection;
    vec4 spin;
} scene;

layout(location = 0) out vec3 worldNormal;
layout(location = 1) out float terrainHeight;
layout(location = 2) out vec3 relativePosition;
layout(location = 3) out vec3 radialDirection;
layout(location = 4) flat out float lodColor;
layout(location = 5) out vec3 terrainPosition;
layout(location = 6) out float cavityWeight;
layout(location = 7) flat out vec4 sunLight;
layout(location = 8) out vec3 outBiomeBlend;
layout(location = 9) out vec4 outMorphology;
layout(location = 10) out vec4 outBedrock;
layout(location = 11) out float outBiomeHollow;
layout(location = 12) out vec4 outGeology;
layout(location = 13) out vec4 outClimate;
layout(location = 14) out vec2 outErosion;
layout(location = 15) out vec4 outBiomeEnvironment;
layout(location = 16) out vec3 outSurfaceBiomes;

vec3 rotateSpin(vec3 v) {
    vec3 axis = scene.spin.xyz;
    return v + 2.0 * cross(axis, cross(axis, v) + scene.spin.w * v);
}

void main() {
    vec3 spunPosition = rotateSpin(localPosition);
    vec3 spunNormal = rotateSpin(normal);
    relativePosition = scene.patchRelative.xyz + spunPosition;
    worldNormal = spunNormal;
    lodColor = scene.patchRelative.w;
    terrainHeight = elevation;
    terrainPosition = scene.patchDirection.xyz + spunPosition;
    cavityWeight = cavity;
    sunLight = scene.sunDirection;
    radialDirection = spunNormal;
    outBiomeBlend = mix(biomeTint(biomeSecondary), biomeTint(biomePrimary), biomeShare);
    outBiomeEnvironment = biomeEnvironment;
    outSurfaceBiomes = vec3(biomePrimary, biomeSecondary, biomeShare);
    outBiomeHollow = biomeHollow;
    outGeology = geology;
    outClimate = climate;
    outErosion = erosion;
    outMorphology = morphology;
    outBedrock = bedrock;
    gl_Position = scene.viewProjection * vec4(relativePosition, 1.0);
}
