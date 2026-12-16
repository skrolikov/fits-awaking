#version 450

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
} sceneUBO;

vec3 localLighting(vec3 relPos, vec3 n) {
    vec3 sum = vec3(0.0);
    int count = int(sceneUBO.localCount.x + 0.5);
    for (int i = 0; i < 2; ++i) {
        if (i >= count) break;
        vec3 fromLight = relPos - sceneUBO.locals[i].positionRadius.xyz;
        float dist = length(fromLight);
        float radius = sceneUBO.locals[i].positionRadius.w;
        if (dist >= radius || dist < 1e-3) continue;
        vec3 a = abs(fromLight);
        int face = a.x >= a.y && a.x >= a.z ? (fromLight.x >= 0.0 ? 0 : 1) : (a.y >= a.z ? (fromLight.y >= 0.0 ? 2 : 3) : (fromLight.z >= 0.0 ? 4 : 5));
        vec3 ldir = -fromLight / dist;
        float nd = max(dot(n, ldir), 0.0) * 0.7 + 0.3;
        float window = clamp(1.0 - dist / radius, 0.0, 1.0);
        float atten = window * window / (1.0 + dist * dist * 0.055);
        int layer = int(sceneUBO.locals[i].colorLayer.w + 0.5) + face;
        vec4 sc = sceneUBO.locals[i].faceVP[face] * vec4(fromLight, 1.0);
        vec3 proj = sc.xyz / max(sc.w, 1e-5);
        vec2 suv = proj.xy * 0.5 + 0.5;
        float shadow = 1.0;
        if (suv.x > 0.02 && suv.x < 0.98 && suv.y > 0.02 && suv.y < 0.98 && proj.z > 0.0 && proj.z < 1.0)
            shadow = proj.z - 0.0024 <= texture(localShadowMap, vec3(suv, float(layer))).r ? 1.0 : 0.0;
        sum += sceneUBO.locals[i].colorLayer.rgb * atten * nd * shadow;
    }
    return sum;
}

layout(location = 0) in vec3 modelPosition;
layout(location = 1) in vec3 modelNormal;
layout(location = 2) in vec2 modelUv;
layout(location = 3) in float modelWind;
layout(location = 4) in vec4 positionScale;
layout(location = 5) in vec4 orientation;
layout(location = 6) in vec4 params;

layout(push_constant) uniform Scene {
    mat4 viewProjection;
    vec4 originRelative;
    vec4 parameters;
    vec4 limits;
} scene;

layout(location = 0) out vec3 vLight;
layout(location = 1) out vec3 vTint;
layout(location = 2) out vec2 vUv;
layout(location = 3) out float vLayer;
layout(location = 4) out float vCoverage;
layout(location = 5) out vec3 vWorld;

void main() {
    vec3 root = scene.originRelative.xyz + positionScale.xyz;
    float distance = length(root);
    
    vCoverage = 1.0 - smoothstep(220.0, 420.0, distance);
    vec3 up = normalize(orientation.xyz);
    vec3 right = normalize(cross(abs(up.y) < 0.9 ? vec3(0, 1, 0) : vec3(1, 0, 0), up));
    vec3 forward = cross(right, up);
    float yaw = orientation.w * 6.2831853;
    vec3 rotated = right * cos(yaw) + forward * sin(yaw);
    forward = cross(rotated, up);
    right = rotated;
    if (scene.parameters.z > 0.5) {
        vec3 toCam = -normalize(root);
        vec3 face = toCam - up * dot(toCam, up);
        if (dot(face, face) > 1e-6) {
            face = normalize(face);
            right = normalize(cross(up, face));
            forward = face;
        }
    }
    vec3 p = modelPosition;
    float mask = max(modelWind, clamp(p.y / 0.55, 0.0, 1.0));
    mask *= mask;
    float gust = sin(scene.parameters.y * 1.55 + root.x * 0.31 + orientation.w * 43.0);
    float gust2 = sin(scene.parameters.y * 2.45 + root.z * 0.47 + 1.7);
    p.x += (gust * 0.75 + gust2 * 0.25) * mask * 0.16;
    p.z += gust2 * mask * 0.07;
    mat3 basis = mat3(right, up, forward);
    vec3 position = root + basis * p * positionScale.w;
    gl_Position = vCoverage > 0.001 ? scene.viewProjection * vec4(position, 1.0) : vec4(2, 2, 2, 1);

    vec3 worldN = normalize(basis * modelNormal);
    vec3 sun = normalize(length(sceneUBO.sunDirectionExposure.xyz) > 0.001 ? sceneUBO.sunDirectionExposure.xyz : scene.limits.xyz);
    float shadow = 1.0;
    vec3 radii = sceneUBO.cascadeRadius.xyz;
    if (distance < radii.y) {
        int id = distance < radii.x ? 0 : 1;
        vec4 sc = sceneUBO.cascadeVP[id] * vec4(root, 1.0);
        vec3 proj = sc.xyz / sc.w;
        vec2 suv = proj.xy * 0.5 + 0.5;
        if (suv.x > 0.01 && suv.x < 0.99 && suv.y > 0.01 && suv.y < 0.99 && proj.z > 0.0 && proj.z < 1.0) {
            float bias = id == 0 ? 0.00035 : 0.0012;
            shadow = (proj.z - bias <= texture(shadowMap, vec3(suv, float(id))).r) ? 1.0 : 0.0;
        }
    }

    float sunElev = dot(up, sun);
    float goldenHour = smoothstep(-0.08, 0.14, sunElev) * (1.0 - smoothstep(0.16, 0.42, sunElev));
    float dayFactor = smoothstep(-0.16, 0.24, sunElev);
    vec3 sunColor = mix(vec3(1.08, 1.02, 0.94), vec3(1.70, 0.85, 0.36), goldenHour) * smoothstep(-0.08, 0.15, sunElev);
    float h = clamp(p.y / 0.7, 0.0, 1.0);
    float rootAO = mix(0.55, 1.05, h);
    vec3 ambient = mix(vec3(0.035, 0.045, 0.06), mix(vec3(0.11, 0.15, 0.18), vec3(0.14, 0.12, 0.17), goldenHour), dayFactor);
    float diffuse = (abs(dot(worldN, sun)) * 0.55 + max(dot(up, sun), 0.0) * 0.45) * shadow;
    vec3 viewDir = position / max(length(position), 0.01);
    float translucency = pow(max(dot(viewDir, sun), 0.0), 1.4) * (0.35 + 0.65 * shadow) * mix(0.35, 1.0, h);
    vLight = (ambient + diffuse * sunColor) * rootAO + vec3(0.08, 0.12, 0.03) * translucency + localLighting(position, up);

    float n = fract(sin(orientation.w * 91.7) * 43758.5);
    float n2 = fract(orientation.w * 13.1);
    vec3 fresh = vec3(0.94, 0.98, 0.89);
    vec3 sunlit = vec3(1.02, 1.06, 0.78);
    vec3 deep = vec3(0.76, 0.98, 0.74);
    vTint = mix(mix(fresh, sunlit, n), deep, n2 * 0.45);
    float species = scene.parameters.w;
    if (species > 3.5) vTint = mix(vTint, vec3(1.08, 0.98, 0.72), 0.35);
    else if (species > 2.5) vTint = mix(vTint, vec3(0.96, 1.06, 0.74), 0.18);

    vUv = modelUv;
    vLayer = scene.parameters.x;
}
