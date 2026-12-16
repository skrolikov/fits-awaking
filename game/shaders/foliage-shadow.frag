#version 450

layout(set = 0, binding = 1) uniform sampler2DArray leafMaps;
layout(set = 0, binding = 6) uniform sampler2DArray impostorMaps;
layout(location = 2) in vec2 uv;
layout(location = 3) flat in float part;
layout(location = 4) flat in float species;
layout(location = 10) flat in float variant;

void main() {
    if (part <= 0.5) return;
    float layer = clamp(floor(species + 0.5), 0.0, 6.0);
    bool impostor = part > 1.5;
    float alpha = impostor ? texture(impostorMaps, vec3(uv, layer * 6.0 + variant)).a
        : texture(leafMaps, vec3(uv, layer)).a;
    if (alpha < (impostor ? 0.25 : 0.48)) discard;
}
