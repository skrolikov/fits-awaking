#pragma once

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace fits {

constexpr std::size_t kMaxCharacterBones = 192;

struct SkinnedVertex {
    glm::vec3 position{};
    glm::vec3 normal{};
    glm::vec2 uv{};
    glm::uvec4 joints{0};
    glm::vec4 weights{1.0f, 0.0f, 0.0f, 0.0f};
};
static_assert(sizeof(SkinnedVertex) == 64);

struct BoneTransform {
    glm::vec3 translation{0.0f};
    glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
    glm::vec3 scale{1.0f};

    glm::mat4 toMatrix() const;
};

struct SkeletonBone {
    std::string name;
    int parent = -1;
    BoneTransform bindLocal;
    glm::mat4 bindGlobal{1.0f};
    glm::mat4 inverseBind{1.0f};
};

struct CharacterSkeleton {
    std::vector<SkeletonBone> bones;
    float unitScale = 0.01f;
    int upAxis = 2;

    int findBone(std::string_view name) const;
};

struct CharacterMeshData {
    CharacterSkeleton skeleton;
    std::vector<SkinnedVertex> vertices;
    std::vector<std::uint32_t> indices;
    glm::vec3 boundsMin{0.0f};
    glm::vec3 boundsMax{0.0f};
};

struct BoneAnimationTrack {
    int boneIndex = -1;
    std::vector<BoneTransform> samples;
};

struct CharacterAnimationClip {
    std::string name;
    float duration = 0.0f;
    float sampleRate = 30.0f;
    std::vector<BoneAnimationTrack> tracks;

    void samplePose(float timeSeconds, const CharacterSkeleton& skeleton, std::vector<BoneTransform>& outLocalPose) const;
};

void blendLocalPoses(const std::vector<BoneTransform>& poseA, const std::vector<BoneTransform>& poseB,
    float alpha, std::vector<BoneTransform>& outPose);
void evaluateGlobalPose(const CharacterSkeleton& skeleton, const std::vector<BoneTransform>& localPose, std::vector<glm::mat4>& outGlobalPose);
void computeSkinningPalette(const CharacterSkeleton& skeleton, const std::vector<glm::mat4>& globalPose, std::vector<glm::mat4>& outSkinMatrices);
void retargetPose(const CharacterSkeleton& sourceSkeleton, const std::vector<glm::mat4>& sourceGlobalPose,
    const CharacterSkeleton& targetSkeleton, std::vector<glm::mat4>& outTargetGlobalPose);

CharacterMeshData loadCharacterMeshFbx(const std::filesystem::path& path);
CharacterAnimationClip loadCharacterAnimationFbx(const std::filesystem::path& path, const CharacterSkeleton& skeleton);

}
