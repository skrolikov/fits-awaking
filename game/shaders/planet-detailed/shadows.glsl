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
    if (dist >= radii.z) return 1.0;
    int id = dist < radii.x ? 0 : (dist < radii.y ? 1 : 2);
    float radius = id == 0 ? radii.x : (id == 1 ? radii.y : radii.z);
    vec4 sc = sceneUBO.cascadeVP[id] * vec4(relPos, 1.0);
    vec3 proj = sc.xyz / max(sc.w, 1e-5);
    vec2 uv = proj.xy * 0.5 + 0.5;
    if (uv.x <= 0.01 || uv.x >= 0.99 || uv.y <= 0.01 || uv.y >= 0.99 || proj.z <= 0.0 || proj.z >= 1.0)
        return 1.0;
    float bias = (id == 0 ? 0.00012 : id == 1 ? 0.00055 : 0.0015) * max(1.0 - ndotl, 0.30);
    float shadow = shadowPcf(id, uv, proj.z, bias);
    float edge = smoothstep(radius * 0.76, radius, dist);
    if (edge > 0.001 && id < 2) {
        vec4 sc2 = sceneUBO.cascadeVP[id + 1] * vec4(relPos, 1.0);
        vec3 proj2 = sc2.xyz / max(sc2.w, 1e-5);
        vec2 uv2 = proj2.xy * 0.5 + 0.5;
        if (uv2.x > 0.01 && uv2.x < 0.99 && uv2.y > 0.01 && uv2.y < 0.99 && proj2.z > 0.0 && proj2.z < 1.0)
            shadow = mix(shadow, shadowPcf(id + 1, uv2, proj2.z, bias * 1.35), edge);
    }
    float fade = 1.0 - smoothstep(radii.z * 0.84, radii.z, dist);
    return mix(1.0, shadow, fade);
}

int localFace(vec3 fromLight) {
    vec3 a = abs(fromLight);
    if (a.x >= a.y && a.x >= a.z) return fromLight.x >= 0.0 ? 0 : 1;
    if (a.y >= a.z) return fromLight.y >= 0.0 ? 2 : 3;
    return fromLight.z >= 0.0 ? 4 : 5;
}

float sampleLocalShadow(int layer, mat4 vp, vec3 fromLight) {
    vec4 sc = vp * vec4(fromLight, 1.0);
    vec3 proj = sc.xyz / max(sc.w, 1e-5);
    vec2 uv = proj.xy * 0.5 + 0.5;
    if (uv.x < 0.02 || uv.x > 0.98 || uv.y < 0.02 || uv.y > 0.98 || proj.z < 0.0 || proj.z > 1.0) return 1.0;
    return proj.z - 0.0022 <= texture(localShadowMap, vec3(uv, float(layer))).r ? 1.0 : 0.0;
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
        float nd = max(dot(n, ldir), 0.0) * 0.82 + 0.18;
        float window = clamp(1.0 - dist / radius, 0.0, 1.0);
        float atten = window * window / (1.0 + dist * dist * 0.055);
        int face = localFace(fromLight);
        int layer = int(sceneUBO.locals[i].colorLayer.w + 0.5) + face;
        float shadow = sampleLocalShadow(layer, sceneUBO.locals[i].faceVP[face], fromLight);
        sum += sceneUBO.locals[i].colorLayer.rgb * atten * nd * shadow;
    }
    return sum;
}

