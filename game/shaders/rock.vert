#version 450

layout(location = 0) in vec3 position;
layout(location = 1) in vec3 normal;
layout(location = 2) in float elevation;
layout(location = 3) in vec4 bedrock;
layout(location = 4) in float wetness;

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

void main() {
    relativePosition = scene.patchRelative.xyz + position;
    worldNormal = normal;
    radialDirection = normal;
    terrainHeight = elevation;
    terrainPosition = scene.patchDirection.xyz + position;
    lodColor = 0;
    cavityWeight = 0;
    sunLight = scene.sunDirection;
    outBiomeBlend = vec3(0, 0, 1);
    outMorphology = vec4(0);
    outBedrock = bedrock;
    outBiomeHollow = -1;
    outGeology = vec4(0, bedrock.z, bedrock.y, bedrock.w * 0.5);
    outClimate = vec4(0.6, 0.5, 0, wetness);
    outErosion = vec2(0);
    outBiomeEnvironment = vec4(0.6, 0.5, 0.3, 0);
    gl_Position = scene.viewProjection * vec4(relativePosition, 1);
}
