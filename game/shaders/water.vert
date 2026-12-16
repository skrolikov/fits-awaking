#version 450

layout(location = 0) in vec3 position;
layout(location = 1) in float depth;
layout(location = 2) in vec3 normal;
layout(location = 3) in float edge;

layout(push_constant) uniform Scene {
    mat4 viewProjection;
    vec4 textureUp;
    vec4 originRelative;
} scene;

layout(location = 0) out vec3 relativePosition;
layout(location = 1) out float waterDepth;
layout(location = 2) out vec3 surfaceNormal;
layout(location = 3) out float shoreEdge;
layout(location = 4) flat out vec3 waveUp;

void main() {
    relativePosition = position + scene.originRelative.xyz;
    waterDepth = depth;
    surfaceNormal = normal;
    shoreEdge = edge;
    waveUp = scene.textureUp.xyz;
    gl_Position = scene.viewProjection * vec4(relativePosition, 1.0);
}
