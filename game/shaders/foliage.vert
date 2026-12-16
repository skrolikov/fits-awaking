#version 450
#extension GL_GOOGLE_include_directive : require
#define FITS_FOREST_INLINE
#include "../src/world/ForestModel.inc"
#undef FITS_FOREST_INLINE

layout(location = 0) in vec3 modelPosition;
layout(location = 1) in vec3 modelNormal;
layout(location = 2) in vec2 modelUV;
layout(location = 3) in float modelPart;
layout(location = 4) in vec4 positionScale;
layout(location = 5) in vec4 orientation;
layout(location = 6) in vec4 params;

struct LocalLight {
    vec4 positionRadius;
    vec4 colorLayer;
    mat4 faceVP[6];
};
layout(set = 0, binding = 4) uniform SceneUBO {
    mat4 cascadeVP[3];
    vec4 sunDirectionExposure;
    vec4 earthCenterRadius;
    vec4 moonDirectionDistance;
    vec4 fogAnchor;
    vec4 cascadeRadius;
    vec4 localCount;
    LocalLight locals[2];
} sceneUBO;


layout(push_constant) uniform Scene {
    mat4 viewProjection;
    vec4 originRelative;
    vec4 parameters;
    vec4 limits;
} scene;

layout(location = 0) out vec3 ambientLight;
layout(location = 1) out vec3 directSunLight;
layout(location = 2) out vec2 uv;
layout(location = 3) flat out float part;
layout(location = 4) flat out float species;
layout(location = 6) out vec3 sssLight;
layout(location = 7) out vec3 relativePosition;
layout(location = 8) out vec3 leafNormal;
layout(location = 9) flat out float cheapShade;
layout(location = 10) flat out float variant;
layout(location = 11) flat out float transition;

void main() {
    vec3 root = scene.originRelative.xyz + positionScale.xyz;

    vec3 up = normalize(orientation.xyz);
    float yaw = orientation.w * 6.2831853;
    float lean = params.x;
    species = params.y;
    variant = params.z;
    transition = params.w;
    part = modelPart;
    vec3 right = normalize(cross(abs(up.y) < 0.9 ? vec3(0, 1, 0) : vec3(1, 0, 0), up));
    vec3 forward = cross(right, up);
    vec3 rotated = right * cos(yaw) + forward * sin(yaw);
    forward = cross(rotated, up);
    right = rotated;
    up = normalize(up + right * lean);
    right = normalize(right - up * dot(right, up));
    forward = cross(right, up);
    if (part > 0.5 && length(modelNormal) < 0.1) {
        vec3 billboardRight = cross(up, -root);
        if (length(billboardRight) > 0.001) right = normalize(billboardRight);
        forward = cross(right, up);
    }
    mat3 basis = mat3(right, up, forward);
    float wind = sin(scene.parameters.y * 1.8 + orientation.w * 47.0);
    vec3 p = modelPosition;
    float crownWidth = treeCrownSpread(int(species + 0.5), orientation.w);
    p.xz *= crownWidth;
    p.x += wind * p.y * p.y * (part > 0.5 ? 0.02 : 0.008);
    float rootDist = length(root);
    float treeHash = fract(orientation.w * 41.73 + dot(up, vec3(19.3, 47.1, 31.7)));
    cheapShade = rootDist > 170.0 ? 1.0 : 0.0;
    float groveFadeStart = mix(5000.0, 6400.0, treeHash);
    float groveFadeEnd   = groveFadeStart + 500.0;
    float edgeSink       = smoothstep(groveFadeStart, groveFadeEnd, rootDist);
    float treeScale      = positionScale.w * (1.0 - edgeSink * 0.85);
    vec3 position = root - up * (edgeSink * positionScale.w * 0.30) + basis * p * treeScale;
    gl_Position = edgeSink >= 0.995 ? vec4(2.0, 2.0, 2.0, 1.0) : scene.viewProjection * vec4(position, 1.0);

    float dist = length(position);
    vec3 viewDir = position / max(dist, 0.01);
    vec3 n = normalize(basis * ((length(modelNormal) > 0.001 ? modelNormal : vec3(0, 0, 1)) / vec3(crownWidth, 1, crownWidth)));
    vec3 sun = normalize(length(scene.limits.xyz) > 0.001 ? scene.limits.xyz : vec3(-0.45, 0.65, 1.0));
    float sunElev = dot(up, sun);
    float goldenHour = smoothstep(-0.08, 0.14, sunElev) * (1.0 - smoothstep(0.16, 0.42, sunElev));
    float dayFactor = smoothstep(-0.16, 0.24, sunElev);

    float tint = 0.88 + 0.24 * fract(orientation.w * 13.7);
    float canopyHeight = clamp(modelPosition.y, 0.0, 1.0);
    float canopyAO = mix(0.38, 1.08, smoothstep(0.0, 0.78, canopyHeight));
    vec3 sunColor = mix(vec3(1.08, 1.02, 0.94), vec3(1.70, 0.85, 0.36), goldenHour) * smoothstep(-0.08, 0.15, sunElev);
    ambientLight = mix(vec3(0.025, 0.042, 0.078), mix(vec3(0.11, 0.15, 0.18), vec3(0.14, 0.12, 0.17), goldenHour), dayFactor) * canopyAO * tint;

    float distCanopyFade = 1.0 - smoothstep(140.0, 650.0, dist) * 0.68;
    float ndotl = max(dot(n, sun), 0.0);
    float wrapDiffuse = max(dot(n, sun) * 0.65 + 0.35, 0.0) * distCanopyFade;
    directSunLight = sunColor * (ndotl * 0.72 + wrapDiffuse * 0.28) * tint;

    float sunViewDot = max(dot(viewDir, sun), 0.0);
    float sunForward = sunViewDot * sunViewDot;
    float transmission = part > 0.5 ? sunForward * (0.35 + 0.65 * canopyHeight) * distCanopyFade : 0.0;
    sssLight = sunColor * (transmission * 0.16 * tint);

    uv = modelUV;
    relativePosition = position;
    leafNormal = n;
}
