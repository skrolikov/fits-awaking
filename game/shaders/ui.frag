#version 450

layout(set = 0, binding = 0) uniform sampler2D atlas;
layout(location = 0) in vec2 uv;
layout(location = 1) in vec4 color;
layout(location = 0) out vec4 outColor;

vec3 srgbToLinear(vec3 value) {
    vec3 lower = value / 12.92;
    vec3 upper = pow((value + 0.055) / 1.055, vec3(2.4));
    return mix(upper, lower, step(value, vec3(0.04045)));
}

void main() {
    float coverage = texture(atlas, uv).r;
    outColor = vec4(srgbToLinear(color.rgb), color.a * coverage);
}
