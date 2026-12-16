struct SurfaceSample {
    vec3 albedo;
    float roughness;
    vec2 normalXY;
    vec3 normalLocal;
    float height;
    float ao;
};

float textureHash(vec2 p) {
    p = fract(p * vec2(0.1031, 0.1030));
    p += dot(p, p.yx + 33.33);
    return fract((p.x + p.y) * p.x);
}

float textureNoise(vec2 p) {
    vec2 cell = floor(p);
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(textureHash(cell), textureHash(cell + vec2(1.0, 0.0)), f.x),
        mix(textureHash(cell + vec2(0.0, 1.0)), textureHash(cell + vec2(1.0)), f.x), f.y);
}

const vec3 terrainMaterialMetrics[] = vec3[](
#define FITS_MATERIAL(index, path, tile, relief, directional, role) vec3(tile, relief, directional),
#include "../../src/world/TerrainMaterials.inc"
#undef FITS_MATERIAL
vec3(1.0)
);

vec3 materialMetrics(float layer) {
    return terrainMaterialMetrics[clamp(int(layer + 0.5), 0, terrainMaterialMetrics.length() - 2)];
}

mat2 textureRotation(vec2 cell, float layer, bool directional) {
    if (directional) return mat2(1.0);
    int sector = int(textureHash(cell + layer * 7.31) * 8.0);
    vec2 axis = (sector & 1) == 0 ? vec2(0.9238795, 0.3826834) : vec2(0.3826834, 0.9238795);
    int quadrant = sector >> 1;
    if (quadrant == 1) axis = vec2(-axis.y, axis.x);
    else if (quadrant == 2) axis = -axis;
    else if (quadrant == 3) axis = vec2(axis.y, -axis.x);
    return mat2(axis, vec2(-axis.y, axis.x));
}

vec3 patchTint;

void prepareTexturePatches(vec2 position) {
    float macro = textureNoise(position * 0.013);
    patchTint = mix(vec3(0.91, 0.93, 0.88), vec3(1.04, 1.02, 0.96), macro);
}

void textureTriangle(vec2 uv, out vec2 a, out vec2 b, out vec2 c, out vec3 weights) {
    vec2 grid = vec2(uv.x - uv.y * 0.577350269, uv.y * 1.154700538);
    vec2 cell = floor(grid), f = fract(grid);
    if (f.x + f.y <= 1.0) {
        a = cell; b = cell + vec2(1, 0); c = cell + vec2(0, 1);
        weights = vec3(1.0 - f.x - f.y, f.x, f.y);
    } else {
        a = cell + vec2(1); b = cell + vec2(0, 1); c = cell + vec2(1, 0);
        weights = vec3(f.x + f.y - 1.0, 1.0 - f.x, 1.0 - f.y);
    }
    weights = weights * weights * weights;
    weights /= max(dot(weights, vec3(1)), 1e-6);
    weights = max(weights - vec3(sceneUBO.material.x < 0.5 ? 0.12 : 0.04), vec3(0));
    weights /= max(dot(weights, vec3(1)), 1e-6);
}

void materialFootprint(inout vec2 dx, inout vec2 dy) {
    float a = dx.x * dx.x + dy.x * dy.x;
    float b = dx.x * dx.y + dy.x * dy.y;
    float c = dx.y * dx.y + dy.y * dy.y;
    float discriminant = sqrt(max((a - c) * (a - c) + 4.0 * b * b, 0.0));
    float major = max((a + c + discriminant) * 0.5, 1e-12);
    float minor = max((a + c - discriminant) * 0.5, 1e-12);
    vec2 axis = abs(b) > 1e-12 ? normalize(vec2(b, major - a))
        : (a >= c ? vec2(1, 0) : vec2(0, 1));
    float limit = sceneUBO.material.x > 1.5 ? 4.0 : (sceneUBO.material.x > 0.5 ? 2.0 : 1.0);
    dx = axis * sqrt(major);
    dy = vec2(-axis.y, axis.x) * sqrt(max(minor, major / (limit * limit)));
}

SurfaceSample stochasticMaterial(vec2 uv, float layer, vec2 dx, vec2 dy) {
    materialFootprint(dx, dy);
    if (dot(dy, dy) >= 1.0) {
        vec4 ar = textureGrad(terrainAlbedoRough, vec3(uv, layer), dx, dy);
        vec4 nha = sceneUBO.material.x < 0.5 ? vec4(0.5, 0.5, 0.5, 1.0)
            : textureGrad(terrainNormalHeightAo, vec3(uv, layer), dx, dy);
        SurfaceSample average;
        average.albedo = ar.rgb; average.roughness = ar.a; average.height = nha.b; average.ao = nha.a;
        average.normalXY = vec2(0); average.normalLocal = vec3(0);
        return average;
    }
    vec2 a, b, c;
    vec3 weights;
    textureTriangle(uv, a, b, c, weights);
    vec2 cells[3] = vec2[](a, b, c);
    bool directional = materialMetrics(layer).z > 0.5;
    SurfaceSample result;
    result.albedo = vec3(0); result.roughness = 0.0; result.normalXY = vec2(0);
    result.normalLocal = vec3(0); result.height = 0.0; result.ao = 0.0;
    for (int i = 0; i < 3; ++i) {
        if (weights[i] <= 0.0) continue;
        mat2 rotation = textureRotation(cells[i], layer, directional);
        vec2 offset = vec2(textureHash(cells[i] + layer * 3.71), textureHash(cells[i] + layer * 1.93 + 17.0)) * 31.0;
        vec2 sampleUv = rotation * uv + offset;
        vec4 ar = textureGrad(terrainAlbedoRough, vec3(sampleUv, layer), rotation * dx, rotation * dy);
        vec4 nha = sceneUBO.material.x < 0.5 ? vec4(0.5, 0.5, 0.5, 1.0)
            : textureGrad(terrainNormalHeightAo, vec3(sampleUv, layer), rotation * dx, rotation * dy);
        vec2 normal = transpose(rotation) * (nha.rg * 2.0 - 1.0);
        result.albedo += ar.rgb * weights[i];
        result.roughness += ar.a * weights[i];
        result.normalXY += normal * weights[i];
        result.height += nha.b * weights[i];
        result.ao += nha.a * weights[i];
    }
    result.normalXY *= 0.65;
    result.normalLocal = vec3(result.normalXY.x, 0, result.normalXY.y);
    return result;
}

vec2 planarDerivativeX;
vec2 planarDerivativeY;

SurfaceSample sampleHorizonPlanar(vec2 position, float layer, float derivativeScale) {
    float frequency = 1.0 / materialMetrics(layer).x;
    SurfaceSample value = stochasticMaterial(position * frequency, layer,
        planarDerivativeX * (derivativeScale * frequency), planarDerivativeY * (derivativeScale * frequency));
    value.albedo *= patchTint;
    return value;
}

SurfaceSample sampleHorizonPlanar(vec2 position, float layer) {
    return sampleHorizonPlanar(position, layer, 1.0);
}

