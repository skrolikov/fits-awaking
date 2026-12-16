#version 450

layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec2 inUV;
layout(location = 3) in uvec4 inJoints;
layout(location = 4) in vec4 inWeights;

layout(set = 1, binding = 0, std140) uniform CharacterBonePalette {
    mat4 bones[192];
} skin;

layout(push_constant) uniform CharacterPush {
    mat4 viewProjection;
    vec4 originRelative;
    vec4 basisRight;
    vec4 basisUp;
    vec4 basisForward;
} character;

layout(location = 0) out vec3 worldNormal;
layout(location = 1) out vec3 relativePosition;
layout(location = 2) out vec2 fragUV;
layout(location = 3) out float heightLocal;
layout(location = 4) flat out uint primaryBone;

void main() {
    float weightSum = inWeights.x + inWeights.y + inWeights.z + inWeights.w;
    mat4 skinMat = mat4(1.0);
    if (weightSum > 1e-4) {
        vec4 w = inWeights / weightSum;
        skinMat = skin.bones[min(inJoints.x, 191u)] * w.x
                + skin.bones[min(inJoints.y, 191u)] * w.y
                + skin.bones[min(inJoints.z, 191u)] * w.z
                + skin.bones[min(inJoints.w, 191u)] * w.w;
    }

    vec3 skinnedLocalPos = (skinMat * vec4(inPosition, 1.0)).xyz;
    vec3 skinnedLocalNrm = normalize(mat3(skinMat) * inNormal);

    mat3 localToWorld = mat3(character.basisRight.xyz, character.basisUp.xyz, character.basisForward.xyz);
    vec3 worldOffset = localToWorld * skinnedLocalPos;

    relativePosition = character.originRelative.xyz + worldOffset;
    worldNormal = normalize(localToWorld * skinnedLocalNrm);
    fragUV = inUV;
    heightLocal = skinnedLocalPos.y;
    primaryBone = inJoints.x;

    gl_Position = character.viewProjection * vec4(relativePosition, 1.0);
}
