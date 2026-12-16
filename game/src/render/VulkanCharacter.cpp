#include "render/VulkanRenderer.h"
#include "render/ShaderTypes.h"
#include "render/VulkanSupport.h"
#include <SDL3/SDL.h>
#include <spdlog/spdlog.h>
#include <algorithm>
#include <array>
#include <cstring>
#include <stdexcept>
#include <utility>
#include <vector>
#include <cstddef>
#include <cstdint>

namespace fits {

using render_detail::CharacterPushConstants;
using render_detail::check;
using render_detail::ShaderModule;

void VulkanRenderer::loadCharacterAssets(const PlanetConfig& config) {
    const char* base = SDL_GetBasePath();
    if (!base) throw std::runtime_error(SDL_GetError());
    const std::filesystem::path root(base);

    const std::array<std::filesystem::path, 2> meshPaths{{
        root / "assets" / "animations" / "Characters" / "UEFN_Mannequin" / "Meshes" / "SKM_UEFN_Mannequin.FBX",
        root / "assets" / "models" / "characters" / "Mannequin.fbx"
    }};

    for (std::size_t i = 0; i < meshPaths.size(); ++i) {
        if (!std::filesystem::exists(meshPaths[i])) continue;
        auto data = loadCharacterMeshFbx(meshPaths[i]);
        if (data.vertices.empty() || data.indices.empty()) continue;
        auto& gpuMesh = characterMeshes_[i];
        gpuMesh.skeleton = std::move(data.skeleton);
        gpuMesh.name = meshPaths[i].stem().string();
        gpuMesh.indexCount = static_cast<std::uint32_t>(data.indices.size());
        const auto vBytes = data.vertices.size() * sizeof(SkinnedVertex);
        const auto iBytes = data.indices.size() * sizeof(std::uint32_t);
        gpuMesh.vertices = createBuffer(vBytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
        gpuMesh.indices = createBuffer(iBytes, VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
        std::memcpy(gpuMesh.vertices.mapped, data.vertices.data(), vBytes);
        std::memcpy(gpuMesh.indices.mapped, data.indices.data(), iBytes);
        check(vmaFlushAllocation(allocator_, gpuMesh.vertices.allocation, 0, VK_WHOLE_SIZE), "Flush character vertices");
        check(vmaFlushAllocation(allocator_, gpuMesh.indices.allocation, 0, VK_WHOLE_SIZE), "Flush character indices");
        spdlog::info("Character mesh [{}]: {} ({} verts, {} tris, {} bones)",
            i, gpuMesh.name, data.vertices.size(), data.indices.size() / 3, gpuMesh.skeleton.bones.size());
    }

    const auto& primarySkel = !characterMeshes_[0].skeleton.bones.empty()
        ? characterMeshes_[0].skeleton
        : characterMeshes_[1].skeleton;
    if (primarySkel.bones.empty()) return;

    character_ = std::make_unique<PhysicalCharacter>(config, primarySkel);

    const std::array<std::filesystem::path, 20> clipPaths{{
        root / "assets" / "animations" / "_FixedPistol" / "Idle" / "M_Neutral_Stand_Idle_Loop_Pistol.FBX",
        root / "assets" / "animations" / "_FixedPistol" / "Idle" / "M_Neutral_Crouch_Idle_Loop_Pistol.FBX",
        root / "assets" / "animations" / "_FixedPistol" / "Crouch" / "M_Neutral_Crouch_Loop_F_Pistol.FBX",
        root / "assets" / "animations" / "_FixedPistol" / "Crouch" / "M_Neutral_Crouch_Loop_B_Pistol.FBX",
        root / "assets" / "animations" / "_FixedPistol" / "Crouch" / "M_Neutral_Crouch_Loop_LL_Pistol.FBX",
        root / "assets" / "animations" / "_FixedPistol" / "Crouch" / "M_Neutral_Crouch_Loop_RR_Pistol.FBX",
        root / "assets" / "animations" / "_FixedPistol" / "Walk" / "M_Neutral_Walk_Loop_F_Pistol.FBX",
        root / "assets" / "animations" / "_FixedPistol" / "Walk" / "M_Neutral_Walk_Loop_B_Pistol.FBX",
        root / "assets" / "animations" / "_FixedPistol" / "Walk" / "M_Neutral_Walk_Loop_LL_Pistol.FBX",
        root / "assets" / "animations" / "_FixedPistol" / "Walk" / "M_Neutral_Walk_Loop_RR_Pistol.FBX",
        root / "assets" / "animations" / "_FixedPistol" / "Run" / "M_Neutral_Run_Loop_F_Pistol.FBX",
        root / "assets" / "animations" / "_FixedPistol" / "Run" / "M_Neutral_Run_Loop_B_Pistol.FBX",
        root / "assets" / "animations" / "_FixedPistol" / "Run" / "M_Neutral_Run_Loop_LL_Pistol.FBX",
        root / "assets" / "animations" / "_FixedPistol" / "Run" / "M_Neutral_Run_Loop_RR_Pistol.FBX",
        root / "assets" / "animations" / "_FixedPistol" / "Sprint" / "M_Neutral_Sprint_Loop_F_Pistol.FBX",
        root / "assets" / "animations" / "_FixedPistol" / "Jump" / "M_Neutral_Jump_F_Start_Run_Lfoot_Pistol.FBX",
        root / "assets" / "animations" / "_FixedPistol" / "Jump" / "M_Neutral_Jump_Loop_Fall_Pistol.FBX",
        root / "assets" / "animations" / "_FixedPistol" / "Jump" / "M_Neutral_Jump_F_Land_Stand_Light_Lfoot_Pistol.FBX",
        root / "assets" / "animations" / "_FixedRifle" / "Idle" / "M_Neutral_Stand_Idle_Loop_Rifle.FBX",
        root / "assets" / "animations" / "_FixedRifle" / "Walk" / "M_Neutral_Walk_Loop_F_Rifle.FBX"
    }};

    std::vector<CharacterAnimationClip> clips;
    for (const auto& cp : clipPaths) {
        if (!std::filesystem::exists(cp)) continue;
        auto clip = loadCharacterAnimationFbx(cp, primarySkel);
        if (!clip.tracks.empty()) {
            clips.push_back(std::move(clip));
        }
    }
    character_->setAnimationClips(std::move(clips));
    character_->resetPose();
    for (int i = 0; i < 30; ++i) character_->stepFixed();

    const auto& slope = character_->terrainAnalysis();
    spdlog::info("Jolt Active Ragdoll ready: {} clips, terrain slope {:.1f} deg (pitch {:.1f} deg, roll {:.1f} deg)",
        character_->clipCount(), slope.slopeAngleDegrees,
        glm::degrees(slope.forwardPitchRadians), glm::degrees(slope.lateralRollRadians));
}

void VulkanRenderer::stepCharacter(double deltaSeconds) {
    if (character_) character_->update(deltaSeconds);
}

void VulkanRenderer::setCharacterPlayable(bool enabled) {
    if (character_) character_->setPlayable(enabled);
}

void VulkanRenderer::placeCharacter(glm::dvec3 direction) {
    if (!character_) return;
    character_->setPlayable(false);
    character_->setOriginOnPlanet(direction);
    character_->clearSyntheticSlope();
    character_->resetPose();
    shadowInitialized_ = false;
}

void VulkanRenderer::setCharacterCommand(const CharacterCommand& command) {
    if (character_) character_->setCommand(command);
}

void VulkanRenderer::addCharacterYaw(float radians) {
    if (character_) character_->addYaw(radians);
}

void VulkanRenderer::cycleCharacterModel() {
    const int next = (activeCharacterMesh_ + 1) % int(characterMeshes_.size());
    if (characterMeshes_[next].indexCount > 0) {
        activeCharacterMesh_ = next;
        spdlog::info("Character model switched to [{}]: {}", activeCharacterMesh_, characterMeshes_[activeCharacterMesh_].name);
    }
}

void VulkanRenderer::cycleCharacterClip() {
    if (!character_ || character_->clipCount() == 0) return;
    const int next = (character_->activeClipIndex() + 1) % int(character_->clipCount());
    character_->selectClip(next);
    spdlog::info("Character animation clip switched to [{}]: {}", next, character_->activeClipName());
}

void VulkanRenderer::pushCharacter() {
    if (!character_) return;
    character_->applyPushImpulse(glm::vec3(115.0f, 25.0f, -135.0f));
    spdlog::info("Applied external push impulse to Active Ragdoll");
}

void VulkanRenderer::toggleCharacterRagdoll() {
    if (!character_) return;
    character_->setActiveRagdollEnabled(!character_->activeRagdollEnabled());
    if (character_->activeRagdollEnabled()) character_->resetPose();
    spdlog::info("Character mode: {}", character_->activeRagdollEnabled() ? "ACTIVE RAGDOLL (Motors ON)" : "PASSIVE RAGDOLL (Motors OFF)");
}

void VulkanRenderer::drawCharacter(const Camera& camera, const PlanetConfig& config, bool shadowPass, const glm::mat4& shadowVP) {
    if (!character_ || camera.onMoon) return;
    const auto& gpuMesh = characterMeshes_[activeCharacterMesh_];
    if (!gpuMesh.vertices.handle || !gpuMesh.indices.handle || gpuMesh.indexCount == 0) return;

    const glm::dvec3 anchor = shadowPass ? shadowAnchor_ : camera.position;
    const glm::vec3 originRel = cameraRelative(character_->worldOrigin(), anchor);
    const float dist = glm::length(originRel);
    if (dist > (shadowPass ? 160.0f : 450.0f)) return;

    if (!shadowPass) updateCharacterBones();

    const VkPipeline pipe = shadowPass ? shadowCharacterPipeline_ : characterPipeline_;
    if (!pipe) return;
    vkCmdBindPipeline(commandBuffer_, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
    const VkDescriptorSet sets[]{cloudSet_, characterSet_};
    vkCmdBindDescriptorSets(commandBuffer_, VK_PIPELINE_BIND_POINT_GRAPHICS, characterPipelineLayout_, 0, 2, sets, 0, nullptr);

    const VkDeviceSize offset = 0;
    vkCmdBindVertexBuffers(commandBuffer_, 0, 1, &gpuMesh.vertices.handle, &offset);
    vkCmdBindIndexBuffer(commandBuffer_, gpuMesh.indices.handle, 0, VK_INDEX_TYPE_UINT32);

    const glm::mat3 basis = character_->localToWorldRotation();
    CharacterPushConstants push{};
    push.viewProjection = shadowPass ? shadowVP : frameVP_;
    push.originRelative = glm::vec4(originRel, float(renderStage_));
    push.basisRight = glm::vec4(basis[0], 0.0f);
    push.basisUp = glm::vec4(basis[1], 0.0f);
    push.basisForward = glm::vec4(basis[2], 0.0f);
    vkCmdPushConstants(commandBuffer_, characterPipelineLayout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(push), &push);
    vkCmdDrawIndexed(commandBuffer_, gpuMesh.indexCount, 1, 0, 0, 0);
}

void VulkanRenderer::updateCharacterBones() {
    if (!character_ || !characterBoneUbo_.mapped) return;
    const auto& gpuMesh = characterMeshes_[activeCharacterMesh_];
    character_->buildSkinningMatrices(gpuMesh.skeleton, characterPaletteScratch_);
    const std::size_t count = std::min(characterPaletteScratch_.size(), kMaxCharacterBones);
    if (!count) return;
    std::memcpy(characterBoneUbo_.mapped, characterPaletteScratch_.data(), count * sizeof(glm::mat4));
    check(vmaFlushAllocation(allocator_, characterBoneUbo_.allocation, 0, count * sizeof(glm::mat4)), "Flush character palette");
}

void VulkanRenderer::createCharacterPipeline() {
    const char* base = SDL_GetBasePath();
    if (!base) throw std::runtime_error(SDL_GetError());
    const auto shaderPath = std::filesystem::path(base) / "shaders";
    const ShaderModule vertex(device_, shaderPath / "character.vert.spv");
    const ShaderModule fragment(device_, shaderPath / "character.frag.spv");
    std::array<VkPipelineShaderStageCreateInfo, 2> stages{};
    for (auto& stage : stages) { stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO; stage.pName = "main"; }
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vertex.handle;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fragment.handle;
    const VkVertexInputBindingDescription binding{0, sizeof(SkinnedVertex), VK_VERTEX_INPUT_RATE_VERTEX};
    const std::array<VkVertexInputAttributeDescription, 5> attributes{{
        {0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(SkinnedVertex, position)},
        {1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(SkinnedVertex, normal)},
        {2, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(SkinnedVertex, uv)},
        {3, 0, VK_FORMAT_R32G32B32A32_UINT, offsetof(SkinnedVertex, joints)},
        {4, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(SkinnedVertex, weights)}}};
    VkPipelineVertexInputStateCreateInfo input{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    input.vertexBindingDescriptionCount = 1;
    input.pVertexBindingDescriptions = &binding;
    input.vertexAttributeDescriptionCount = std::uint32_t(attributes.size());
    input.pVertexAttributeDescriptions = attributes.data();
    VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    viewport.viewportCount = 1;
    viewport.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    raster.polygonMode = VK_POLYGON_MODE_FILL;
    raster.cullMode = VK_CULL_MODE_NONE;
    raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    raster.lineWidth = 1;
    VkPipelineMultisampleStateCreateInfo samples{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    samples.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineDepthStencilStateCreateInfo depth{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    depth.depthTestEnable = VK_TRUE;
    depth.depthWriteEnable = VK_TRUE;
    depth.depthCompareOp = VK_COMPARE_OP_GREATER_OR_EQUAL;
    VkPipelineColorBlendAttachmentState blendAttachment{};
    blendAttachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    blend.attachmentCount = 1;
    blend.pAttachments = &blendAttachment;
    const VkDynamicState dynamicStates[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dynamic.dynamicStateCount = 2;
    dynamic.pDynamicStates = dynamicStates;
    VkPipelineRenderingCreateInfo rendering{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    rendering.colorAttachmentCount = 1;
    rendering.pColorAttachmentFormats = &sceneFormat_;
    rendering.depthAttachmentFormat = VK_FORMAT_D32_SFLOAT;
    VkGraphicsPipelineCreateInfo pipeline{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    pipeline.pNext = &rendering;
    pipeline.stageCount = 2;
    pipeline.pStages = stages.data();
    pipeline.pVertexInputState = &input;
    pipeline.pInputAssemblyState = &assembly;
    pipeline.pViewportState = &viewport;
    pipeline.pRasterizationState = &raster;
    pipeline.pMultisampleState = &samples;
    pipeline.pDepthStencilState = &depth;
    pipeline.pColorBlendState = &blend;
    pipeline.pDynamicState = &dynamic;
    pipeline.layout = characterPipelineLayout_;
    check(vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &pipeline, nullptr, &characterPipeline_), "Create character pipeline");
}

}
