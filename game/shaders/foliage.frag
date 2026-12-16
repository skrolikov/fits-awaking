#version 450

layout(set = 0, binding = 0) uniform sampler2DArray barkMaps;
layout(set = 0, binding = 1) uniform sampler2DArray leafMaps;
layout(set = 0, binding = 6) uniform sampler2DArray impostorMaps;
layout(set = 0, binding = 7) uniform sampler2DArray impostorNormals;
layout(set = 0, binding = 2) uniform sampler2DArray shadowMap;
layout(set = 0, binding = 5) uniform sampler2DArray localShadowMap;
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

layout(location = 0) in vec3 ambientLight;
layout(location = 1) in vec3 directSunLight;
layout(location = 2) in vec2 uv;
layout(location = 3) flat in float part;
layout(location = 4) flat in float species;
layout(location = 6) in vec3 sssLight;
layout(location = 7) in vec3 relativePosition;
layout(location = 8) in vec3 leafNormal;
layout(location = 9) flat in float cheapShade;
layout(location = 10) flat in float variant;
layout(location = 11) flat in float transition;
layout(location = 0) out vec4 outColor;

vec3 acesFilm(vec3 x) { return x; }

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
        float nd = max(dot(n, ldir), 0.0) * 0.75 + 0.25;
        float window = clamp(1.0 - dist / radius, 0.0, 1.0);
        float atten = window * window / (1.0 + dist * dist * 0.055);
        int layer = int(sceneUBO.locals[i].colorLayer.w + 0.5) + face;
        vec4 sc = sceneUBO.locals[i].faceVP[face] * vec4(fromLight, 1.0);
        vec3 proj = sc.xyz / max(sc.w, 1e-5);
        vec2 uvShadow = proj.xy * 0.5 + 0.5;
        float shadow = 1.0;
        if (uvShadow.x > 0.02 && uvShadow.x < 0.98 && uvShadow.y > 0.02 && uvShadow.y < 0.98 && proj.z > 0.0 && proj.z < 1.0)
            shadow = proj.z - 0.0024 <= texture(localShadowMap, vec3(uvShadow, float(layer))).r ? 1.0 : 0.0;
        sum += sceneUBO.locals[i].colorLayer.rgb * atten * nd * shadow;
    }
    return sum;
}

void main() {
    if (transition != 0.0) {
        float coverageNoise = fract(52.9829189 * fract(dot(floor(gl_FragCoord.xy), vec2(0.06711056, 0.00583715))));
        if (transition > 0.0 && coverageNoise < transition) discard;
        if (transition <= -1.0 && coverageNoise >= -transition - 1.0) discard;
    }
    int layer = clamp(int(species + 0.5), 0, 6);
    bool impostor = part > 1.5;
    float impostorLayer = float(layer * 6) + variant;
    vec4 albedo = impostor ? texture(impostorMaps, vec3(uv, impostorLayer))
        : (part > 0.5 ? texture(leafMaps, vec3(uv, layer)) : texture(barkMaps, vec3(uv, layer)));
    if (part > 0.5 && albedo.a < (impostor ? 0.25 : 0.48)) discard;

    float shadow = 1.0;
    float dist = length(relativePosition);
    float reach = sceneUBO.cascadeRadius.y;
    if (cheapShade < 0.5 && dist < reach) {
        int id = dist < sceneUBO.cascadeRadius.x ? 0 : 1;
        vec4 sc = sceneUBO.cascadeVP[id] * vec4(relativePosition, 1.0);
        vec3 proj = sc.xyz / sc.w;
        vec2 suv = proj.xy * 0.5 + 0.5;
        if (suv.x > 0.01 && suv.x < 0.99 && suv.y > 0.01 && suv.y < 0.99 && proj.z > 0.0 && proj.z < 1.0) {
            float s = 0.0;
            if (sceneUBO.localCount.y < 0.5) {
                s = (proj.z - 0.0014 <= texture(shadowMap, vec3(suv, float(id))).r) ? 1.0 : 0.0;
            } else {
                vec2 texel = vec2(max(sceneUBO.localCount.z, 1.0 / 4096.0));
                s += (proj.z - 0.0014 <= texture(shadowMap, vec3(suv + vec2(-texel.x, -texel.y), id)).r) ? 0.25 : 0.0;
                s += (proj.z - 0.0014 <= texture(shadowMap, vec3(suv + vec2( texel.x, -texel.y), id)).r) ? 0.25 : 0.0;
                s += (proj.z - 0.0014 <= texture(shadowMap, vec3(suv + vec2(-texel.x,  texel.y), id)).r) ? 0.25 : 0.0;
                s += (proj.z - 0.0014 <= texture(shadowMap, vec3(suv + vec2( texel.x,  texel.y), id)).r) ? 0.25 : 0.0;
            }
            shadow = mix(s, 1.0, smoothstep(reach * 0.72, reach, dist));
        }
    }

    vec3 lamps = cheapShade < 0.5 ? localLighting(relativePosition, normalize(leafNormal)) : vec3(0.0);
    vec3 lit = albedo.rgb * (ambientLight + directSunLight * shadow + sssLight * (0.35 + 0.65 * shadow) + lamps);
    if (impostor) {
        vec3 up = normalize(sceneUBO.earthCenterRadius.xyz);
        vec3 forward = normalize(leafNormal);
        vec3 right = normalize(cross(up, forward));
        vec3 baked = texture(impostorNormals, vec3(uv, impostorLayer)).xyz * 2.0 - 1.0;
        vec3 normal = normalize(mat3(right, up, forward) * baked);
        vec3 sun = normalize(sceneUBO.sunDirectionExposure.xyz);
        float sunElevation = dot(up, sun);
        float golden = smoothstep(-0.08, 0.14, sunElevation) * (1.0 - smoothstep(0.16, 0.42, sunElevation));
        vec3 sunColor = mix(vec3(1.08, 1.02, 0.94), vec3(1.70, 0.85, 0.36), golden)
            * smoothstep(-0.08, 0.15, sunElevation);
        float diffuse = max(dot(normal, sun), 0.0) * 0.8 + max(dot(up, sun), 0.0) * 0.12;
        lit = albedo.rgb * (ambientLight + sunColor * diffuse * shadow + sssLight * 0.4);
    }
    float daylight = smoothstep(-0.16, 0.24, dot(normalize(sceneUBO.earthCenterRadius.xyz), normalize(sceneUBO.sunDirectionExposure.xyz)));
    float haze = (1.0 - exp(-dist * 0.000025)) * daylight;
    lit = mix(lit, vec3(0.18, 0.24, 0.30), haze);
    float exposure = max(sceneUBO.sunDirectionExposure.w, 0.25);
    outColor = vec4(acesFilm(lit * exposure), 1.0);
}
