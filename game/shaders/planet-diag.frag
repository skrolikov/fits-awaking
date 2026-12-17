#version 450
#extension GL_GOOGLE_include_directive : require

// Stage A diagnostic: identical pipeline interface as planet-detailed.frag,
// but main() only writes a constant color. Used to isolate VK_ERROR_DEVICE_LOST
// from the material/lighting math. Do not use for visual verification.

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

void main() {
    outColor = vec4(0.3, 0.5, 0.2, 1.0);
}
