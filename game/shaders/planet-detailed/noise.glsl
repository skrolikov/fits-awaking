float hash(vec3 p) {
    p = fract(p * vec3(0.1031, 0.1030, 0.0973));
    p += dot(p, p.yxz + 33.33);
    return fract((p.x + p.y) * p.z);
}

float noise(vec3 p) {
    vec3 cell = floor(p);
    vec3 f = fract(p);
    vec3 t = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    return mix(mix(mix(hash(cell), hash(cell + vec3(1, 0, 0)), t.x),
                   mix(hash(cell + vec3(0, 1, 0)), hash(cell + vec3(1, 1, 0)), t.x), t.y),
               mix(mix(hash(cell + vec3(0, 0, 1)), hash(cell + vec3(1, 0, 1)), t.x),
                   mix(hash(cell + vec3(0, 1, 1)), hash(cell + vec3(1, 1, 1)), t.x), t.y), t.z);
}

float fbm(vec3 p) {
    float value = 0.0;
    float amp = 0.5;
    for (int i = 0; i < 4; ++i) {
        value += noise(p) * amp;
        p = p * 2.05 + vec3(9.3, -7.1, 4.6);
        amp *= 0.5;
    }
    return value;
}

float terrainHash(ivec3 cell, uint seed) {
    uvec3 p = uvec3(cell);
    uint h = p.x * 374761393u + p.y * 668265263u;
    h ^= p.z * 2246822519u + seed * 3266489917u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return float(h) / 4294967295.0 * 2.0 - 1.0;
}

float terrainSeededNoise(vec3 position, uint seed) {
    ivec3 cell = ivec3(floor(position));
    vec3 f = fract(position), t = f * f * (3.0 - 2.0 * f);
    float x00 = mix(terrainHash(cell, seed), terrainHash(cell + ivec3(1, 0, 0), seed), t.x);
    float x10 = mix(terrainHash(cell + ivec3(0, 1, 0), seed), terrainHash(cell + ivec3(1, 1, 0), seed), t.x);
    float x01 = mix(terrainHash(cell + ivec3(0, 0, 1), seed), terrainHash(cell + ivec3(1, 0, 1), seed), t.x);
    float x11 = mix(terrainHash(cell + ivec3(0, 1, 1), seed), terrainHash(cell + ivec3(1, 1, 1), seed), t.x);
    return mix(mix(x00, x10, t.y), mix(x01, x11, t.y), t.z);
}

float terrainMicroRelief(vec3 position) {
    uint seed = uint(sceneUBO.material.z) | (uint(sceneUBO.material.w) << 16);
    return terrainSeededNoise(position / 180.0, seed + 101u) * 8.0
        + terrainSeededNoise(position / 45.0, seed + 102u) * 2.5
        + terrainSeededNoise(position / 12.0, seed + 103u) * 0.55;
}

ForestPattern terrainForest(vec3 position) {
    uint seed = (uint(sceneUBO.material.z) | (uint(sceneUBO.material.w) << 16)) + 0x9E3779B9u;
    seed ^= 4u * 0x85EBCA6Bu;
    seed = (seed ^ (seed >> 16)) * 0x7FEB352Du;
    seed = (seed ^ (seed >> 15)) * 0x846CA68Bu;
    seed ^= seed >> 16;
    return forestPattern(terrainSeededNoise(position * 0.004, seed + 733u),
        terrainSeededNoise(position * 0.0017, seed + 739u), 0.0);
}

