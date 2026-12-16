#version 450
#extension GL_GOOGLE_include_directive : require

#include "planet/palettes.glsl"
#include "planet/tone-map.glsl"
#include "planet/lunar-material.glsl"

layout(location = 0) in vec3 worldNormal;
layout(location = 1) in float terrainHeight;
layout(location = 2) in vec3 relativePosition;
layout(location = 3) in vec3 radialDirection;
layout(location = 4) flat in float lodColor;
layout(location = 5) in vec3 terrainPosition;
layout(location = 6) in float cavityWeight;
layout(location = 7) flat in vec4 sunLight;
layout(location = 8) in vec3 biomeBlend;
layout(location = 16) in vec3 surfaceBiomes;
layout(location = 0) out vec4 outColor;
layout(set = 0, binding = 3) uniform sampler2DArray terrainAlbedoRough;

void main() {
    int stage = clamp(int(round(sunLight.w)), 1, 13);
#include "planet/surface-state.glsl"
#include "planet/geometry-diagnostic.glsl"
    if (surfaceBiomes.x < -0.5 && stage <= 4 && stage != 1) {
        vec3 lunar = lunarAlbedo(terrainPosition);
        if (stage == 2) {
            outColor = vec4(toneMap(lunar), 1.0);
            return;
        }
        float lunarDiffuse = max(dot(normal, light), 0.0);
        vec3 lunarColor = lunar * (vec3(0.10) + lunarDiffuse * vec3(0.92, 0.90, 0.86));
        outColor = vec4(toneMap(lunarColor), 1.0);
        return;
    }
#include "planet/material-selection.glsl"
    if (stage == 12) {
        outColor = vec4(float(role == 0), float(role == 1), float(role == 2), 1.0);
        return;
    }
#include "planet/material-sampling.glsl"
    if (stage == 13) {
        outColor = vec4(toneMap(albedo), 1.0);
        return;
    }
#include "planet/material-diagnostic.glsl"
#include "planet/lighting.glsl"
}
