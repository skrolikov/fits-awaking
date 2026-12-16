#pragma once

#include <glm/glm.hpp>
#include <cstdint>

namespace fits::render_detail {

struct PushConstants {
    glm::mat4 viewProjection;
    glm::vec4 patchRelative;
    glm::vec4 patchDirection;
    glm::vec4 sunDirection;
    glm::vec4 spin;
};
static_assert(sizeof(PushConstants) == 128);

struct FoliagePushConstants {
    glm::mat4 viewProjection;
    glm::vec4 originRelative;
    glm::vec4 parameters;
    glm::vec4 limits;
};
static_assert(sizeof(FoliagePushConstants) == 112);

struct LocalLightGPU {
    glm::vec4 positionRadius;
    glm::vec4 colorLayer;
    glm::mat4 faceVP[6];
};
static_assert(sizeof(LocalLightGPU) == 416);

struct SceneLightingUBO {
    glm::mat4 cascadeVP[3];
    glm::vec4 sunDirectionExposure;
    glm::vec4 earthCenterRadius;
    glm::vec4 moonDirectionDistance;
    glm::vec4 fogAnchor;
    glm::vec4 cascadeRadius;
    glm::vec4 localCount;
    LocalLightGPU locals[2];
    glm::vec4 hydro;
    glm::vec4 material;
};
static_assert(sizeof(SceneLightingUBO) == 1152);

struct PropPush {
    glm::mat4 viewProjection;
    glm::vec4 originTime;
};
static_assert(sizeof(PropPush) == 80);

struct PropVertex {
    glm::vec3 position;
    glm::vec3 normal;
    glm::vec2 uv;
    float material;
};
static_assert(sizeof(PropVertex) == 36);

struct FlameVertex {
    glm::vec3 position;
    glm::vec2 uv;
    glm::vec3 right;
};
static_assert(sizeof(FlameVertex) == 32);

constexpr int kLocalLights = 2;
constexpr std::uint32_t kLocalShadowSize = 512;
constexpr int kLocalFaces = 6;
constexpr std::uint32_t kLocalLayers = 12;
constexpr float kLocalRadius = 13.5f;

struct PostPush {
    glm::mat4 invViewProjection;
    glm::mat4 prevViewProjection;
};
static_assert(sizeof(PostPush) == 128);

struct WaterViewUniforms {
    glm::mat4 viewProjection;
    glm::mat4 invViewProjection;
    glm::mat4 reflectionViewProjection;
    glm::vec4 reflectionPlane;
    glm::vec4 reflectionSettings;
};
static_assert(sizeof(WaterViewUniforms) == 224);

struct PostParamsData {
    glm::vec4 settings;
    glm::vec4 cameraDelta;
};
static_assert(sizeof(PostParamsData) == 32);

constexpr std::uint32_t kLumWidth = 96;
constexpr std::uint32_t kLumHeight = 64;

struct CharacterPushConstants {
    glm::mat4 viewProjection;
    glm::vec4 originRelative;
    glm::vec4 basisRight;
    glm::vec4 basisUp;
    glm::vec4 basisForward;
};
static_assert(sizeof(CharacterPushConstants) == 128);

}
