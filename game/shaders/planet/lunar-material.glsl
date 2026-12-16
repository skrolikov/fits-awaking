float lunarHash(vec3 p) {
    p = fract(p * vec3(0.1031, 0.1030, 0.0973));
    p += dot(p, p.yxz + 33.33);
    return fract((p.x + p.y) * p.z);
}

float lunarNoise(vec3 p) {
    vec3 cell = floor(p);
    vec3 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = mix(lunarHash(cell), lunarHash(cell + vec3(1, 0, 0)), f.x);
    float b = mix(lunarHash(cell + vec3(0, 1, 0)), lunarHash(cell + vec3(1, 1, 0)), f.x);
    float c = mix(lunarHash(cell + vec3(0, 0, 1)), lunarHash(cell + vec3(1, 0, 1)), f.x);
    float d = mix(lunarHash(cell + vec3(0, 1, 1)), lunarHash(cell + vec3(1, 1, 1)), f.x);
    return mix(mix(a, b, f.y), mix(c, d, f.y), f.z);
}

vec3 lunarAlbedo(vec3 position) {
    float broad = lunarNoise(position * 0.00022) - 0.5;
    float medium = lunarNoise(position * 0.0025) - 0.5;
    float fine = lunarNoise(position * 0.025) - 0.5;
    float value = 0.31 + broad * 0.10 + medium * 0.055 + fine * 0.025;
    return vec3(value * 1.015, value, value * 0.975);
}
