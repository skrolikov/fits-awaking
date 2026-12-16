#version 450

layout(location = 0) in vec2 inPosition;
layout(location = 1) in vec2 inUv;
layout(location = 2) in vec4 inColor;

layout(location = 0) out vec2 uv;
layout(location = 1) out vec4 color;

layout(push_constant) uniform Push {
    vec4 screen;
} push;

void main() {
    uv = inUv;
    color = inColor;
    vec2 ndc = vec2(inPosition.x / push.screen.x * 2.0 - 1.0, inPosition.y / push.screen.y * 2.0 - 1.0);
    gl_Position = vec4(ndc, 0.0, 1.0);
}
