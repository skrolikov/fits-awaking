#version 450

layout(set = 0, binding = 5) uniform sampler2DArray grassMap;

layout(location = 0) in vec3 vLight;
layout(location = 1) in vec3 vTint;
layout(location = 2) in vec2 vUv;
layout(location = 3) in float vLayer;
layout(location = 4) in float vCoverage;
layout(location = 5) in vec3 vWorld;

layout(location = 0) out vec4 outColor;

vec3 acesFilm(vec3 x) { return x; }

void main() {
    vec4 albedo = texture(grassMap, vec3(vUv, vLayer));
    if (albedo.a < 0.06 || vCoverage < 0.02) discard;
    vec3 color = albedo.rgb * vTint * vLight;
    outColor = vec4(acesFilm(color), albedo.a * vCoverage);
}
