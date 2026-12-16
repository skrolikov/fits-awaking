vec3 tint = max(biomeBlend, vec3(0.18));
int biomeA = clamp(int(round(surfaceBiomes.x)), 0, 23);
int biomeB = clamp(int(round(surfaceBiomes.y)), 0, 23);
vec3 layerA = groundPalette(biomeA);
vec3 layerB = groundPalette(biomeB);
float biomeShare = clamp(surfaceBiomes.z, 0.0, 1.0);
float slope = 1.0 - max(dot(normalize(worldNormal), radial), 0.0);
float rock = smoothstep(0.16, 0.48, slope);
vec3 weights = vec3(0.20 + (1.0 - rock) * 0.60, 0.0, 0.20 + rock * 0.80);
if (terrainHeight < 28.0) weights = vec3(0.0, smoothstep(0.0, 28.0, terrainHeight), 1.0 - smoothstep(0.0, 28.0, terrainHeight));
if (snow > 0.01) weights.z += snow * 0.8;
weights.y += max(1.0 - weights.x - weights.z, 0.0);
weights = max(weights, 0.0);
weights /= max(dot(weights, vec3(1.0)), 1e-4);
int role = weights.x >= weights.y && weights.x >= weights.z ? 0
    : weights.y >= weights.z ? 1 : 2;
vec2 rockSnowA = rockSnowPalette(biomeA);
vec2 rockSnowB = rockSnowPalette(biomeB);
vec2 materialUv = vec2(dot(terrainPosition, normalize(cross(abs(radial.y) < 0.95 ? vec3(0, 1, 0) : vec3(1, 0, 0), radial))),
    dot(terrainPosition, cross(radial, normalize(cross(abs(radial.y) < 0.95 ? vec3(0, 1, 0) : vec3(1, 0, 0), radial))))) / 2.2;
