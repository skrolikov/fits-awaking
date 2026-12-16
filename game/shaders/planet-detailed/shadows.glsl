float cascadeVisibility(int cascade, vec3 relPos, float biasTexels) {
    mat4 vp = sceneUBO.cascadeVP[cascade];
    vec4 clip = vp * vec4(relPos, 1.0);
    if (clip.w <= 0.0 || clip.z <= 0.0 || clip.z >= 1.0 || any(greaterThanEqual(abs(clip.xy), vec2(1.0))))
        return 1.0;

    vec2 uv = clip.xy * 0.5 + 0.5;
    vec2 size = vec2(textureSize(shadowMap, 0).xy);
    vec3 xRow = vec3(vp[0].x, vp[1].x, vp[2].x);
    vec3 zRow = vec3(vp[0].z, vp[1].z, vp[2].z);
    float depthPerTexel = (2.0 / size.x) * sqrt(dot(zRow, zRow) / dot(xRow, xRow));
    float receiver = clip.z - biasTexels * depthPerTexel;
    if (sceneUBO.localCount.y < 0.5)
        return step(receiver, texelFetch(shadowMap, ivec3(ivec2(uv * size), cascade), 0).r);

    vec4 visibility = step(vec4(receiver), textureGather(shadowMap, vec3(uv, float(cascade))));
    vec2 f = fract(uv * size - 0.5);
    return mix(mix(visibility.w, visibility.z, f.x), mix(visibility.x, visibility.y, f.x), f.y);
}

float sampleSunShadow(vec3 relPos, float ndotl) {
    float dist = length(relPos);
    vec3 radii = sceneUBO.cascadeRadius.xyz;
    if (dist >= radii.z) return 1.0;
    int id = dist < radii.x ? 0 : (dist < radii.y ? 1 : 2);
    float radius = radii[id];
    float biasTexels = mix(0.10, 0.60, 1.0 - clamp(ndotl, 0.0, 1.0));
    float shadow = cascadeVisibility(id, relPos, biasTexels);
    if (radius >= radii.z)
        return mix(shadow, 1.0, smoothstep(0.82 * radius, radius, dist));

    float blend = smoothstep(0.78 * radius, radius, dist);
    if (blend > 0.0)
        shadow = mix(shadow, cascadeVisibility(id + 1, relPos, biasTexels), blend);
    return shadow;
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

