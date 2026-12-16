#version 450

layout(location = 0) in vec3 worldNormal;
layout(location = 1) in float terrainHeight;
layout(location = 2) in vec3 relativePosition;
layout(location = 3) in vec3 radialDirection;
layout(location = 7) flat in vec4 sunLight;
layout(location = 8) in vec3 biomeBlend;
layout(location = 0) out vec4 outColor;

layout(set = 0, binding = 0) uniform sampler2D cloudCover;

float hash(vec3 p) {
    p = fract(p * vec3(0.1031, 0.1030, 0.0973));
    p += dot(p, p.yxz + 33.33);
    return fract((p.x + p.y) * p.z);
}

float noise(vec3 p) {
    vec3 cell = floor(p);
    vec3 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = mix(hash(cell), hash(cell + vec3(1, 0, 0)), f.x);
    float b = mix(hash(cell + vec3(0, 1, 0)), hash(cell + vec3(1, 1, 0)), f.x);
    float c = mix(hash(cell + vec3(0, 0, 1)), hash(cell + vec3(1, 0, 1)), f.x);
    float d = mix(hash(cell + vec3(0, 1, 1)), hash(cell + vec3(1, 1, 1)), f.x);
    return mix(mix(a, b, f.y), mix(c, d, f.y), f.z);
}

float sampleCloudCover(vec3 direction) {
    float longitude = atan(direction.z, direction.x);
    float latitude = asin(clamp(direction.y, -1.0, 1.0));
    vec2 uv = vec2(longitude * 0.15915494309189535 + 0.5,
                   latitude * 0.3183098861837907 + 0.5);
    float synoptic = texture(cloudCover, uv).r;
    float detail = noise(direction * 7.0 + vec3(1.7, -2.3, 0.9));
    return smoothstep(0.60, 0.80, synoptic * 0.66 + detail * 0.34);
}

void main() {
    vec3 radial = normalize(radialDirection);
    vec3 normal = normalize(mix(radial, normalize(worldNormal), 0.25));
    vec3 light = normalize(sunLight.xyz);
    float sunFace = dot(radial, light);
    float land = smoothstep(-120.0, 380.0, terrainHeight);
    float polarIce = smoothstep(0.94, 0.99, abs(radial.y));
    float snowLine = mix(4300.0, 700.0, smoothstep(0.48, 0.90, abs(radial.y)));
    float mountainIce = smoothstep(snowLine, snowLine + 700.0, max(terrainHeight, 0.0));
    float ice = max(polarIce, mountainIce) * land;
    vec3 landTint = max(biomeBlend, vec3(0.0));
    vec3 albedo = mix(vec3(0.012, 0.045, 0.095), vec3(0.085, 0.115, 0.055) * landTint, land);
    albedo = mix(albedo, vec3(0.78, 0.83, 0.90), ice);
    float cloud = sampleCloudCover(radial);
    int stage = clamp(int(round(sunLight.w)), 1, 11);
    if (stage == 1) {
        float diffuse = max(dot(normal, light), 0.0) * 0.75 + 0.22;
        outColor = vec4(vec3(0.52, 0.50, 0.48) * diffuse, 1.0);
        return;
    }
    if (stage == 2) {
        outColor = vec4(mix(albedo, vec3(0.95), cloud * 0.8), 1.0);
        return;
    }

    float day = smoothstep(-0.22, 0.42, sunFace);
    day = day * day * (3.0 - 2.0 * day);
    float golden = smoothstep(-0.08, 0.14, sunFace) * (1.0 - smoothstep(0.16, 0.42, sunFace));
    float diffuse = max(dot(normal, light), 0.0);
    vec3 color = albedo * vec3(1.08, 1.02, 0.94) * (0.035 + diffuse * day);
    float specular = pow(max(dot(normal, normalize(light - normalize(relativePosition))), 0.0), mix(180.0, 64.0, golden))
        * (1.0 - land) * day;
    color += vec3(1.35, 1.22, 1.02) * specular * (0.45 + golden);
    vec3 cloudLit = mix(vec3(0.05, 0.07, 0.12),
        mix(vec3(0.88, 0.91, 0.95), vec3(0.92, 0.66, 0.43), golden * 0.7), day);
    color = mix(color, cloudLit, cloud * 0.24);
    float rim = pow(1.0 - max(dot(radial, normalize(-relativePosition)), 0.0), 3.6);
    color += mix(vec3(0.065, 0.20, 0.44), vec3(0.75, 0.36, 0.16), golden * 0.65)
        * rim * smoothstep(-0.18, 0.55, sunFace);
    float horizon = 1.0 - max(dot(radial, normalize(-relativePosition)), 0.0);
    float aerial = 0.18 * smoothstep(0.06, 0.82, horizon) * smoothstep(-0.16, 0.24, sunFace);
    color = mix(color, vec3(0.18, 0.24, 0.30), aerial);
    outColor = vec4(min(color, vec3(1.0)), 1.0);
}
