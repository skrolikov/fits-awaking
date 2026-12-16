#version 450

layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec2 inUv;
layout(location = 3) in float inMaterial;

layout(push_constant) uniform Prop {
    mat4 viewProjection;
    vec4 originTime;
} prop;

layout(location = 0) out vec3 vNormal;
layout(location = 1) out vec3 vRel;
layout(location = 2) out vec2 vUv;
layout(location = 3) flat out float vMaterial;
layout(location = 4) out vec3 vLocal;

void main() {
    vLocal = inPosition;
    vRel = prop.originTime.xyz + inPosition;
    vNormal = inNormal;
    vUv = inUv;
    vMaterial = inMaterial;
    gl_Position = prop.viewProjection * vec4(vRel, 1.0);
}
