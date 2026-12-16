#version 450

layout(push_constant) uniform Prop {
    mat4 viewProjection;
    vec4 originTime;
} prop;

layout(location = 0) in vec2 vUv;
layout(location = 1) in float vHeight;
layout(location = 0) out vec4 outColor;

void main() {
    float time = prop.originTime.w;
    float edge = smoothstep(0.0, 0.18, vUv.x) * smoothstep(1.0, 0.72, vUv.x);
    float tongue = sin(vUv.y * 18.0 - time * 14.0 + vUv.x * 9.0);
    float body = edge * smoothstep(0.0, 0.05, vUv.y) * pow(1.0 - vUv.y, 0.55 + 0.15 * tongue);
    body *= 0.72 + 0.28 * sin(time * 23.0 + vUv.y * 12.0);
    if (body < 0.04) discard;
    vec3 hot = vec3(16.0, 12.0, 6.0);
    vec3 mid = vec3(6.5, 1.6, 0.18);
    vec3 smoke = vec3(0.18, 0.16, 0.14);
    vec3 color = mix(mid, hot, pow(1.0 - vUv.y, 1.8));
    color = mix(color, smoke, smoothstep(0.62, 1.0, vUv.y));
    outColor = vec4(color * body, body);
}
