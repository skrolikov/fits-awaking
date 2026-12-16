#version 450

layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec2 inUv;
layout(location = 2) in vec3 inRight;

layout(push_constant) uniform Prop {
    mat4 viewProjection;
    vec4 originTime;
} prop;

layout(location = 0) out vec2 vUv;
layout(location = 1) out float vHeight;

void main() {
    float time = prop.originTime.w;
    float lift = inUv.y * inUv.y;
    vec3 p = inPosition + inRight * sin(time * 9.0 + inUv.y * 7.5 + inUv.x * 4.0) * lift * 0.18;
    p += cross(inRight, normalize(inPosition + vec3(0.0, 1.0, 0.0))) * cos(time * 7.2 + inUv.y * 6.0) * lift * 0.08;
    vUv = inUv;
    vHeight = inUv.y;
    gl_Position = prop.viewProjection * vec4(prop.originTime.xyz + p, 1.0);
}
