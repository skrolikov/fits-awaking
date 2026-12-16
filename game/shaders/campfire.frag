#version 450

layout(set = 0, binding = 1) uniform sampler2DArray shadowMap;
layout(set = 0, binding = 6) uniform sampler2DArray localShadowMap;
layout(set = 0, binding = 7) uniform sampler2DArray campAlbedo;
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

layout(push_constant) uniform Prop {
    mat4 viewProjection;
    vec4 originTime;
} prop;

layout(location = 0) in vec3 vNormal;
layout(location = 1) in vec3 vRel;
layout(location = 2) in vec2 vUv;
layout(location = 3) flat in float vMaterial;
layout(location = 4) in vec3 vLocal;
layout(location = 0) out vec4 outColor;

float sampleSun(vec3 relPos, vec3 n) {
    float dist = length(relPos);
    vec3 radii = sceneUBO.cascadeRadius.xyz;
    if (dist >= radii.z) return 1.0;
    int id = dist < radii.x ? 0 : (dist < radii.y ? 1 : 2);
    vec4 sc = sceneUBO.cascadeVP[id] * vec4(relPos, 1.0);
    vec3 proj = sc.xyz / sc.w;
    vec2 uv = proj.xy * 0.5 + 0.5;
    if (uv.x <= 0.01 || uv.x >= 0.99 || uv.y <= 0.01 || uv.y >= 0.99 || proj.z <= 0.0 || proj.z >= 1.0) return 1.0;
    float ndotl = max(dot(n, normalize(sceneUBO.sunDirectionExposure.xyz)), 0.0);
    float bias = (id == 0 ? 0.00028 : 0.0008) * max(1.0 - ndotl, 0.3);
    return proj.z - bias <= texture(shadowMap, vec3(uv, float(id))).r ? 1.0 : 0.35;
}

vec3 localLighting(vec3 relPos, vec3 n) {
    vec3 sum = vec3(0.0);
    int count = int(sceneUBO.localCount.x + 0.5);
    for (int i = 0; i < 2; ++i) {
        if (i >= count) break;
        vec3 fromLight = relPos - sceneUBO.locals[i].positionRadius.xyz;
        float dist = length(fromLight);
        float radius = sceneUBO.locals[i].positionRadius.w;
        if (dist >= radius || dist < 0.05) continue;
        vec3 a = abs(fromLight);
        int face = a.x >= a.y && a.x >= a.z ? (fromLight.x >= 0.0 ? 0 : 1) : (a.y >= a.z ? (fromLight.y >= 0.0 ? 2 : 3) : (fromLight.z >= 0.0 ? 4 : 5));
        vec3 ldir = -fromLight / dist;
        float nd = max(dot(n, ldir), 0.0) * 0.8 + 0.2;
        float window = clamp(1.0 - dist / radius, 0.0, 1.0);
        float atten = window * window / (1.0 + dist * dist * 0.055);
        int layer = int(sceneUBO.locals[i].colorLayer.w + 0.5) + face;
        vec4 sc = sceneUBO.locals[i].faceVP[face] * vec4(fromLight, 1.0);
        vec3 proj = sc.xyz / max(sc.w, 1e-5);
        vec2 uv = proj.xy * 0.5 + 0.5;
        float shadow = 1.0;
        if (uv.x > 0.02 && uv.x < 0.98 && uv.y > 0.02 && uv.y < 0.98 && proj.z > 0.0 && proj.z < 1.0)
            shadow = proj.z - 0.0035 <= texture(localShadowMap, vec3(uv, float(layer))).r ? 1.0 : 0.0;
        sum += sceneUBO.locals[i].colorLayer.rgb * atten * nd * shadow;
    }
    return sum;
}

void main() {
    vec3 n = normalize(vNormal);
    vec3 albedo = texture(campAlbedo, vec3(vUv, vMaterial)).rgb;
    vec3 sunDir = normalize(sceneUBO.sunDirectionExposure.xyz);
    float day = smoothstep(-0.16, 0.24, dot(normalize(sceneUBO.earthCenterRadius.xyz), sunDir));
    vec3 ambient = mix(vec3(0.025, 0.04, 0.07), vec3(0.10, 0.13, 0.16), day);
    float ndotl = max(dot(n, sunDir), 0.0);
    vec3 sunColor = mix(vec3(1.15, 1.05, 0.92), vec3(1.9, 0.85, 0.32), smoothstep(0.0, 0.35, 1.0 - day));
    vec3 color = albedo * (ambient + sunColor * ndotl * sampleSun(vRel, n) + localLighting(vRel, n));
    vec3 up = normalize(sceneUBO.earthCenterRadius.xyz);
    vec3 radial = vLocal - up * dot(vLocal, up);
    float hearth = smoothstep(1.35, 0.15, length(radial)) * smoothstep(0.02, 0.45, dot(vLocal, up));
    float flicker = 0.78 + 0.22 * sin(prop.originTime.w * 11.0 + vLocal.x * 5.0);
    color += vec3(1.25, 0.42, 0.08) * hearth * flicker;
    outColor = vec4(color, 1.0);
}
