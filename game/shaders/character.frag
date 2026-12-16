#version 450

layout(location = 0) in vec3 worldNormal;
layout(location = 1) in vec3 relativePosition;
layout(location = 2) in vec2 fragUV;
layout(location = 3) in float heightLocal;
layout(location = 4) flat in uint primaryBone;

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
} sceneUBO;

layout(push_constant) uniform CharacterPush {
    mat4 viewProjection;
    vec4 originRelative;
    vec4 basisRight;
    vec4 basisUp;
    vec4 basisForward;
} character;

vec3 acesFilm(vec3 x) { return x; }

int localFace(vec3 fromLight) {
    vec3 a = abs(fromLight);
    if (a.x >= a.y && a.x >= a.z) return fromLight.x >= 0.0 ? 0 : 1;
    if (a.y >= a.z) return fromLight.y >= 0.0 ? 2 : 3;
    return fromLight.z >= 0.0 ? 4 : 5;
}

vec3 localLighting(vec3 relPos, vec3 n) {
    vec3 sum = vec3(0.0);
    int count = int(sceneUBO.localCount.x + 0.5);
    for (int i = 0; i < 2; ++i) {
        if (i >= count) break;
        vec3 fromLight = relPos - sceneUBO.locals[i].positionRadius.xyz;
        float dist = length(fromLight);
        float radius = sceneUBO.locals[i].positionRadius.w;
        if (dist >= radius || dist < 1e-3) continue;
        vec3 ldir = -fromLight / dist;
        float nd = max(dot(n, ldir), 0.0) * 0.78 + 0.22;
        float window = clamp(1.0 - dist / radius, 0.0, 1.0);
        float atten = window * window / (1.0 + dist * dist * 0.055);
        int face = localFace(fromLight);
        int layer = int(sceneUBO.locals[i].colorLayer.w + 0.5) + face;
        vec4 sc = sceneUBO.locals[i].faceVP[face] * vec4(fromLight, 1.0);
        vec3 proj = sc.xyz / max(sc.w, 1e-5);
        vec2 uv = proj.xy * 0.5 + 0.5;
        float shadow = 1.0;
        if (uv.x > 0.02 && uv.x < 0.98 && uv.y > 0.02 && uv.y < 0.98 && proj.z > 0.0 && proj.z < 1.0)
            shadow = proj.z - 0.0022 <= texture(localShadowMap, vec3(uv, float(layer))).r ? 1.0 : 0.0;
        sum += sceneUBO.locals[i].colorLayer.rgb * atten * nd * shadow;
    }
    return sum;
}

float shadowPcf(int cascade, vec2 uv, float z, float bias) {
    if (sceneUBO.localCount.y < 0.5) {
        return (z - bias <= texture(shadowMap, vec3(uv, float(cascade))).r) ? 1.0 : 0.0;
    }
    vec2 texel = vec2(max(sceneUBO.localCount.z, 1.0 / 4096.0));
    float s = 0.0;
    s += (z - bias <= texture(shadowMap, vec3(uv + vec2(-texel.x, -texel.y), cascade)).r) ? 1.0 : 0.0;
    s += (z - bias <= texture(shadowMap, vec3(uv + vec2( texel.x, -texel.y), cascade)).r) ? 1.0 : 0.0;
    s += (z - bias <= texture(shadowMap, vec3(uv + vec2(-texel.x,  texel.y), cascade)).r) ? 1.0 : 0.0;
    s += (z - bias <= texture(shadowMap, vec3(uv + vec2( texel.x,  texel.y), cascade)).r) ? 1.0 : 0.0;
    return s * 0.25;
}

float sampleSunShadow(vec3 relPos, float ndotl) {
    float dist = length(relPos);
    vec3 radii = sceneUBO.cascadeRadius.xyz;
    if (dist >= radii.y) return 1.0;
    int id = dist < radii.x ? 0 : 1;
    vec4 sc = sceneUBO.cascadeVP[id] * vec4(relPos, 1.0);
    vec3 proj = sc.xyz / sc.w;
    vec2 uv = proj.xy * 0.5 + 0.5;
    if (uv.x <= 0.01 || uv.x >= 0.99 || uv.y <= 0.01 || uv.y >= 0.99 || proj.z <= 0.0 || proj.z >= 1.0)
        return 1.0;
    float bias = max(0.0007 * (1.0 - ndotl), 0.00022) * (1.0 + float(id));
    return shadowPcf(id, uv, proj.z, bias);
}

void main() {
    vec3 n = normalize(worldNormal);
    vec3 light = normalize(sceneUBO.sunDirectionExposure.xyz);
    float exposure = max(sceneUBO.sunDirectionExposure.w, 0.25);
    int stage = clamp(int(round(character.originRelative.w)), 1, 4);
    vec3 view = normalize(-relativePosition);
    vec3 up = normalize(character.basisUp.xyz);

    float ndotl = max(dot(n, light), 0.0);
    if (stage == 1) {
        float clayDiff = ndotl * 0.75 + 0.22;
        outColor = vec4(acesFilm(vec3(0.56, 0.54, 0.52) * clayDiff * exposure), 1.0);
        return;
    }

    float grid = smoothstep(0.46, 0.50, abs(fract(fragUV.x * 24.0) - 0.5))
               + smoothstep(0.46, 0.50, abs(fract(fragUV.y * 24.0) - 0.5));
    float jointBand = float((primaryBone % 5u) == 0u) * 0.18;
    vec3 baseArmor = mix(vec3(0.24, 0.27, 0.31), vec3(0.76, 0.38, 0.14), clamp(jointBand + grid * 0.12, 0.0, 1.0));
    float groundAo = smoothstep(0.0, 0.45, heightLocal) * 0.35 + 0.65;
    vec3 albedo = baseArmor * groundAo;

    if (stage == 2) {
        outColor = vec4(acesFilm(albedo * exposure * 1.3), 1.0);
        return;
    }

    float shadow = sampleSunShadow(relativePosition, ndotl);
    float planetSun = dot(up, light);
    float goldenHour = smoothstep(-0.08, 0.14, planetSun) * (1.0 - smoothstep(0.16, 0.42, planetSun));
    float dayFactor = smoothstep(-0.16, 0.24, planetSun);

    vec3 sunColor = mix(vec3(1.38, 1.24, 1.06), vec3(2.25, 0.96, 0.34), goldenHour) * smoothstep(-0.08, 0.15, planetSun);
    float skyHemi = 0.5 + 0.5 * dot(n, up);
    vec3 skyAmbient = mix(vec3(0.03, 0.05, 0.09), vec3(0.11, 0.16, 0.24), dayFactor) * skyHemi;

    vec3 halfVec = normalize(light + view);
    float spec = pow(max(dot(n, halfVec), 0.0), 42.0) * 0.35;
    float fresnelRim = pow(1.0 - max(dot(n, view), 0.0), 4.0) * 0.04;

    vec3 lit = albedo * (skyAmbient + ndotl * shadow * sunColor + localLighting(relativePosition, n))
             + (spec * shadow + fresnelRim) * sunColor;

    outColor = vec4(acesFilm(lit * exposure), 1.0);
}
