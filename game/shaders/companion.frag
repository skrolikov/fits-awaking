#version 450

layout(location = 0) in vec3 worldNormal;
layout(location = 1) in float terrainHeight;
layout(location = 2) in vec3 relativePosition;
layout(location = 3) in vec3 radialDirection;
layout(location = 7) flat in vec4 sunLight;
layout(location = 0) out vec4 outColor;

float hash(vec3 p) {
    p = fract(p * vec3(0.1031, 0.1030, 0.0973));
    p += dot(p, p.yxz + 33.33);
    return fract((p.x + p.y) * p.z);
}

float noise(vec3 p) {
    vec3 cell = floor(p);
    vec3 f = fract(p);
    vec3 t = f * f * (f * (f * 6.0 - 15.0) + 10.0);
    return mix(mix(mix(hash(cell), hash(cell + vec3(1, 0, 0)), t.x),
                   mix(hash(cell + vec3(0, 1, 0)), hash(cell + vec3(1, 1, 0)), t.x), t.y),
               mix(mix(hash(cell + vec3(0, 0, 1)), hash(cell + vec3(1, 0, 1)), t.x),
                   mix(hash(cell + vec3(0, 1, 1)), hash(cell + vec3(1, 1, 1)), t.x), t.y), t.z);
}

float fbm(vec3 p) {
    float value = 0.0;
    float amplitude = 0.5;
    for (int i = 0; i < 4; ++i) {
        value += noise(p) * amplitude;
        p = p * 2.05 + vec3(9.3, -7.1, 4.6);
        amplitude *= 0.5;
    }
    return value;
}

void main() {
    vec3 radial = normalize(radialDirection);
    vec3 normal = normalize(worldNormal);
    vec3 light = normalize(sunLight.xyz);
    float diffuse = max(dot(normal, light), 0.0);
    float land = smoothstep(-280.0, 900.0, terrainHeight);
    float latitude = abs(radial.y);
    float snowLine = mix(4300.0, 700.0, smoothstep(0.48, 0.90, latitude));
    float ice = max(smoothstep(0.94, 0.99, latitude),
                    smoothstep(snowLine, snowLine + 700.0, max(terrainHeight, 0.0)));
    vec3 albedo = mix(vec3(0.04, 0.14, 0.26), vec3(0.20, 0.28, 0.14), land);
    albedo = mix(albedo, vec3(0.84, 0.88, 0.92), ice);
    float cloud = smoothstep(0.42, 0.68, fbm(radial * 3.4));
    albedo = mix(albedo, vec3(0.95, 0.97, 0.98), cloud * 0.82);
    albedo = mix(albedo, vec3(0.10, 0.22, 0.16), (1.0 - cloud) * land * 0.35);

    int stage = clamp(int(round(sunLight.w)), 1, 11);
    if (stage == 1) {
        outColor = vec4(vec3(0.55, 0.62, 0.70) * (0.22 + 0.78 * diffuse), 1.0);
        return;
    }
    if (stage == 2) {
        outColor = vec4(albedo, 1.0);
        return;
    }

    float sunFace = dot(radial, light);
    float day = smoothstep(-0.32, 0.58, sunFace);
    day = day * day * (3.0 - 2.0 * day);
    float twilight = smoothstep(-0.62, 0.18, sunFace);
    float grazing = pow(1.0 - max(dot(radial, normalize(-relativePosition)), 0.0), 1.45);
    vec3 color = albedo * vec3(1.10, 1.02, 0.94) * diffuse * day;
    color += mix(vec3(0.08, 0.22, 0.55), vec3(0.32, 0.62, 1.0), 0.7) * grazing * twilight * 0.42;
    float alpha = clamp(day + grazing * twilight * 0.28, 0.0, 1.0);
    alpha *= mix(0.15, 1.0, smoothstep(0.0, 0.28, max(dot(radial, normalize(-relativePosition)), 0.0)));
    outColor = vec4(color, alpha);
}
