#include "world/Camera.h"
#include "world/CharacterAssets.h"
#include "world/PhysicalCharacter.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <filesystem>

namespace {

bool characterAssetsPresent() {
    const char* base = SDL_GetBasePath();
    if (!base) return false;
    const auto mesh = std::filesystem::path(base) / "assets" / "animations" / "Characters" / "UEFN_Mannequin" / "Meshes" / "SKM_UEFN_Mannequin.FBX";
    return std::filesystem::exists(mesh);
}

}

TEST_CASE("FBX character importer loads both UEFN Mannequin and High-Detail Mannequin with valid skeletons and skin weights") {
    if (!characterAssetsPresent()) SKIP("character assets are gitignored and are not in this checkout");
    const char* base = SDL_GetBasePath();
    REQUIRE(base != nullptr);
    const std::filesystem::path root(base);

    const auto uefnPath = root / "assets" / "animations" / "Characters" / "UEFN_Mannequin" / "Meshes" / "SKM_UEFN_Mannequin.FBX";
    const auto hdPath = root / "assets" / "models" / "characters" / "Mannequin.fbx";

    REQUIRE(std::filesystem::exists(uefnPath));
    REQUIRE(std::filesystem::exists(hdPath));

    const auto uefnMesh = fits::loadCharacterMeshFbx(uefnPath);
    REQUIRE(uefnMesh.vertices.size() > 100);
    REQUIRE(uefnMesh.indices.size() >= 300);
    REQUIRE(uefnMesh.skeleton.bones.size() >= 15);
    REQUIRE(uefnMesh.skeleton.findBone("pelvis") >= 0);
    REQUIRE(uefnMesh.skeleton.findBone("foot_l") >= 0);
    REQUIRE(uefnMesh.skeleton.findBone("foot_r") >= 0);

    const float uefnHeight = uefnMesh.boundsMax.y - uefnMesh.boundsMin.y;
    REQUIRE(uefnHeight > 1.2f);
    REQUIRE(uefnHeight < 2.5f);

    for (std::size_t i = 0; i < std::min<std::size_t>(uefnMesh.vertices.size(), 64); ++i) {
        const auto& v = uefnMesh.vertices[i];
        const float wSum = v.weights.x + v.weights.y + v.weights.z + v.weights.w;
        REQUIRE(wSum == Catch::Approx(1.0f).margin(1e-3f));
    }

    const auto hdMesh = fits::loadCharacterMeshFbx(hdPath);
    REQUIRE(hdMesh.vertices.size() > 1000);
    REQUIRE(hdMesh.indices.size() > 3000);
    REQUIRE(hdMesh.skeleton.bones.size() >= 15);

    const auto idlePath = root / "assets" / "animations" / "_FixedPistol" / "Idle" / "M_Neutral_Stand_Idle_Loop_Pistol.FBX";
    const auto walkPath = root / "assets" / "animations" / "_FixedPistol" / "Walk" / "M_Neutral_Walk_Loop_F_Pistol.FBX";
    REQUIRE(std::filesystem::exists(idlePath));
    REQUIRE(std::filesystem::exists(walkPath));

    const auto idleClip = fits::loadCharacterAnimationFbx(idlePath, uefnMesh.skeleton);
    const auto walkClip = fits::loadCharacterAnimationFbx(walkPath, uefnMesh.skeleton);
    REQUIRE(idleClip.duration > 0.1f);
    REQUIRE(!idleClip.tracks.empty());
    REQUIRE(walkClip.duration > 0.1f);
    REQUIRE(!walkClip.tracks.empty());

    std::vector<fits::BoneTransform> localPose;
    std::vector<glm::mat4> globalPose;
    std::vector<glm::mat4> hdRetargeted;
    walkClip.samplePose(0.25f, uefnMesh.skeleton, localPose);
    fits::evaluateGlobalPose(uefnMesh.skeleton, localPose, globalPose);
    fits::retargetPose(uefnMesh.skeleton, globalPose, hdMesh.skeleton, hdRetargeted);
    REQUIRE(hdRetargeted.size() == hdMesh.skeleton.bones.size());
}

TEST_CASE("Jolt Physics Active Ragdoll stands on inclined terrain, adapts feet via IK, leans into slope and recovers from push") {
    if (!characterAssetsPresent()) SKIP("character assets are gitignored and are not in this checkout");
    const char* base = SDL_GetBasePath();
    REQUIRE(base != nullptr);
    const std::filesystem::path root(base);

    const auto uefnPath = root / "assets" / "animations" / "Characters" / "UEFN_Mannequin" / "Meshes" / "SKM_UEFN_Mannequin.FBX";
    const auto idlePath = root / "assets" / "animations" / "_FixedPistol" / "Idle" / "M_Neutral_Stand_Idle_Loop_Pistol.FBX";
    const auto uefnMesh = fits::loadCharacterMeshFbx(uefnPath);
    const auto idleClip = fits::loadCharacterAnimationFbx(idlePath, uefnMesh.skeleton);

    const fits::PlanetConfig planet;
    fits::PhysicalCharacter character(planet, uefnMesh.skeleton);
    character.setAnimationClips({idleClip});

    character.setSyntheticSlope(0.0f, 0.0f);
    character.resetPose();
    for (int i = 0; i < 60; ++i) {
        character.stepFixed();
    }
    const float flatPelvisY = character.balanceState().centerOfMass.y;
    const float flatSpinePitch = character.balanceState().spinePitchCorrection;
    REQUIRE(flatPelvisY > 0.55f);
    REQUIRE(character.balanceState().balanced);

    character.setSyntheticSlope(18.0f, 6.0f);
    character.resetPose();
    for (int i = 0; i < 90; ++i) {
        character.stepFixed();
    }

    const auto& slope = character.terrainAnalysis();
    REQUIRE(slope.slopeAngleDegrees > 15.0f);
    REQUIRE(character.balanceState().spinePitchCorrection > flatSpinePitch + 0.08f);
    REQUIRE(character.balanceState().centerOfMass.y > 0.50f);
    REQUIRE(character.averageTrackingErrorMeters() < 0.35f);

    character.applyPushImpulse(glm::vec3(80.0f, 15.0f, -90.0f));
    for (int i = 0; i < 90; ++i) {
        character.stepFixed();
    }
    REQUIRE(character.balanceState().centerOfMass.y > 0.45f);
    REQUIRE(character.physicsSteps() == 240);
}

TEST_CASE("Playable character walks, sprints, crouches and jumps on the tangent frame") {
    if (!characterAssetsPresent()) SKIP("character assets are gitignored and are not in this checkout");
    const char* base = SDL_GetBasePath();
    REQUIRE(base != nullptr);
    const std::filesystem::path root(base);
    const auto mesh = fits::loadCharacterMeshFbx(root / "assets" / "animations" / "Characters" / "UEFN_Mannequin" / "Meshes" / "SKM_UEFN_Mannequin.FBX");
    const auto idle = fits::loadCharacterAnimationFbx(root / "assets" / "animations" / "_FixedPistol" / "Idle" / "M_Neutral_Stand_Idle_Loop_Pistol.FBX", mesh.skeleton);
    const auto walk = fits::loadCharacterAnimationFbx(root / "assets" / "animations" / "_FixedPistol" / "Walk" / "M_Neutral_Walk_Loop_F_Pistol.FBX", mesh.skeleton);
    const auto sprint = fits::loadCharacterAnimationFbx(root / "assets" / "animations" / "_FixedPistol" / "Sprint" / "M_Neutral_Sprint_Loop_F_Pistol.FBX", mesh.skeleton);
    const auto crouch = fits::loadCharacterAnimationFbx(root / "assets" / "animations" / "_FixedPistol" / "Idle" / "M_Neutral_Crouch_Idle_Loop_Pistol.FBX", mesh.skeleton);
    REQUIRE(walk.duration > 0.1f);
    REQUIRE(sprint.duration > 0.1f);

    fits::PhysicalCharacter character(fits::PlanetConfig{}, mesh.skeleton);
    character.setAnimationClips({idle, walk, sprint, crouch});
    character.setSyntheticSlope(0.0f, 0.0f);
    character.setPlayable(true);

    fits::CharacterCommand command;
    command.forward = 1.0f;
    character.setCommand(command);
    for (int i = 0; i < 120; ++i) character.stepFixed();
    const float walked = glm::length(character.localPlanarOffset());
    REQUIRE(walked > 0.7f);
    REQUIRE(character.locomotion().gait == fits::LocomotionGait::Walk);
    REQUIRE(character.locomotion().grounded);
    REQUIRE(character.locomotion().airHeight == Catch::Approx(0.0f).margin(1e-3f));
    REQUIRE(std::abs(character.balanceState().centerOfMass.x) < 0.35f);
    REQUIRE(std::abs(character.balanceState().centerOfMass.z) < 0.35f);
    REQUIRE(character.balanceState().centerOfMass.y > 0.7f);
    REQUIRE(character.balanceState().centerOfMass.y < 1.35f);
    const int footL = mesh.skeleton.findBone("foot_l");
    const int footR = mesh.skeleton.findBone("foot_r");
    const float lowerFoot = std::min(character.currentGlobalPose()[footL][3].y, character.currentGlobalPose()[footR][3].y);
    REQUIRE(lowerFoot > -0.05f);
    REQUIRE(lowerFoot < 0.22f);

    character.setPlayable(false);
    character.setOriginOnPlanet(character.planetUp(), 0.0f);
    character.setSyntheticSlope(0.0f, 0.0f);
    character.setPlayable(true);
    command.sprint = true;
    character.setCommand(command);
    for (int i = 0; i < 120; ++i) character.stepFixed();
    const float rushed = glm::length(character.localPlanarOffset());
    REQUIRE(rushed > walked * 1.6f);
    REQUIRE(character.locomotion().gait == fits::LocomotionGait::Sprint);

    command = {};
    character.setCommand(command);
    for (int i = 0; i < 100; ++i) character.stepFixed();
    const double standEye = glm::dot(character.aimFocus() - character.worldOrigin(), character.planetUp());
    command.crouch = true;
    character.setCommand(command);
    for (int i = 0; i < 20; ++i) character.stepFixed();
    const double crouchEye = glm::dot(character.aimFocus() - character.worldOrigin(), character.planetUp());
    REQUIRE(standEye - crouchEye > 0.25);
    REQUIRE(character.locomotion().crouching);
    REQUIRE(character.locomotion().gait == fits::LocomotionGait::Crouch);

    character.setPlayable(false);
    character.setOriginOnPlanet(character.planetUp(), 0.0f);
    character.setSyntheticSlope(0.0f, 0.0f);
    character.setPlayable(true);
    command = {};
    command.jumpPressed = true;
    character.setCommand(command);
    bool leftGround = false;
    float maxAir = 0.0f;
    float minPoseY = 10.0f;
    for (int i = 0; i < 170; ++i) {
        character.stepFixed();
        if (i == 0) {
            command.jumpPressed = false;
            character.setCommand(command);
        }
        maxAir = std::max(maxAir, character.locomotion().airHeight);
        if (!character.locomotion().grounded) leftGround = true;
        for (const glm::mat4& bone : character.currentGlobalPose()) {
            minPoseY = std::min(minPoseY, bone[3].y);
        }
    }
    REQUIRE(leftGround);
    REQUIRE(maxAir > 0.6f);
    REQUIRE(character.locomotion().grounded);
    REQUIRE(character.locomotion().airHeight == Catch::Approx(0.0f).margin(1e-3f));
    REQUIRE(minPoseY > -0.2f);
    float landedTop = -10.0f;
    for (const glm::mat4& bone : character.currentGlobalPose()) landedTop = std::max(landedTop, bone[3].y);
    REQUIRE(landedTop < 1.95f);
}

TEST_CASE("Playable slope walk keeps the body on the surface") {
    if (!characterAssetsPresent()) SKIP("character assets are gitignored and are not in this checkout");
    const char* base = SDL_GetBasePath();
    REQUIRE(base != nullptr);
    const auto mesh = fits::loadCharacterMeshFbx(std::filesystem::path(base) / "assets" / "animations" / "Characters" / "UEFN_Mannequin" / "Meshes" / "SKM_UEFN_Mannequin.FBX");
    const auto walk = fits::loadCharacterAnimationFbx(std::filesystem::path(base) / "assets" / "animations" / "_FixedPistol" / "Walk" / "M_Neutral_Walk_Loop_F_Pistol.FBX", mesh.skeleton);
    fits::PhysicalCharacter character(fits::PlanetConfig{}, mesh.skeleton);
    character.setAnimationClips({walk});
    character.setPlayable(true);
    fits::CharacterCommand command;
    command.forward = 1.0f;

    auto topOf = [](const fits::PhysicalCharacter& body) {
        float top = -10.0f;
        for (const glm::mat4& bone : body.currentGlobalPose()) top = std::max(top, bone[3].y);
        return top;
    };

    character.setSyntheticSlope(-22.0f, 0.0f);
    character.setCommand(command);
    for (int i = 0; i < 90; ++i) character.stepFixed();
    const float downhillTop = topOf(character);
    REQUIRE(downhillTop > 1.35f);
    REQUIRE(downhillTop < 2.05f);

    character.setPlayable(false);
    character.setOriginOnPlanet(character.planetUp(), 0.0f);
    character.setPlayable(true);
    character.setSyntheticSlope(22.0f, 0.0f);
    character.setCommand(command);
    const int thighL = mesh.skeleton.findBone("thigh_l");
    const int calfL = mesh.skeleton.findBone("calf_l");
    const int footL = mesh.skeleton.findBone("foot_l");
    const int thighR = mesh.skeleton.findBone("thigh_r");
    const int calfR = mesh.skeleton.findBone("calf_r");
    const int footR = mesh.skeleton.findBone("foot_r");
    REQUIRE(thighL >= 0);
    REQUIRE(calfL >= 0);
    REQUIRE(footL >= 0);
    REQUIRE(thighR >= 0);
    REQUIRE(calfR >= 0);
    REQUIRE(footR >= 0);
    auto kneeForward = [](const glm::vec3& hip, const glm::vec3& knee, const glm::vec3& ankle) {
        const glm::vec3 chord = ankle - hip;
        const float len2 = glm::dot(chord, chord);
        if (len2 < 1e-6f) return 0.0f;
        const glm::vec3 off = (knee - hip) - chord * (glm::dot(knee - hip, chord) / len2);
        return off.z;
    };
    float worstKnee = 1.0f;
    float maxFootY = -10.0f;
    for (int i = 0; i < 600; ++i) {
        character.stepFixed();
        const auto& pose = character.desiredGlobalPose();
        if (i < 120) {
            worstKnee = std::min(worstKnee, kneeForward(glm::vec3(pose[thighL][3]), glm::vec3(pose[calfL][3]), glm::vec3(pose[footL][3])));
            worstKnee = std::min(worstKnee, kneeForward(glm::vec3(pose[thighR][3]), glm::vec3(pose[calfR][3]), glm::vec3(pose[footR][3])));
        }
        maxFootY = std::max(maxFootY, std::max(pose[footL][3].y, pose[footR][3].y));
    }
    REQUIRE(worstKnee > -0.02f);
    REQUIRE(maxFootY < 0.75f);
    const float uphillTop = topOf(character);
    REQUIRE(uphillTop > 1.25f);
    REQUIRE(uphillTop < 2.05f);
    REQUIRE(std::abs(uphillTop - downhillTop) < 0.35f);
}

TEST_CASE("Walking keeps the character facing while the tangent frame moves") {
    if (!characterAssetsPresent()) SKIP("character assets are gitignored and are not in this checkout");
    const char* base = SDL_GetBasePath();
    REQUIRE(base != nullptr);
    const auto mesh = fits::loadCharacterMeshFbx(std::filesystem::path(base) / "assets" / "animations" / "Characters" / "UEFN_Mannequin" / "Meshes" / "SKM_UEFN_Mannequin.FBX");
    fits::PhysicalCharacter character(fits::PlanetConfig{}, mesh.skeleton);
    character.clearSyntheticSlope();
    character.setOriginOnPlanet(character.planetUp(), 1.15f);
    character.setPlayable(true);
    const glm::dvec3 forward0 = character.facingDirection();
    const float heading0 = character.headingRadians();
    const glm::dvec3 origin0 = character.worldOrigin();
    fits::CharacterCommand command;
    command.forward = 1.0f;
    character.setCommand(command);
    for (int i = 0; i < 180; ++i) character.stepFixed();
    const glm::dvec3 forward1 = character.facingDirection();
    float headingDelta = std::abs(character.headingRadians() - heading0);
    headingDelta = std::min(headingDelta, 6.2831853f - headingDelta);
    REQUIRE(glm::dot(forward0, forward1) > 0.98);
    REQUIRE(headingDelta < 0.08f);
    REQUIRE(glm::length(character.worldOrigin() - origin0) > 1.0);
}

TEST_CASE("Third-person camera stays behind the focus and above the terrain") {
    const fits::PlanetConfig planet;
    fits::Camera camera(planet);
    const glm::dvec3 up = glm::normalize(glm::dvec3(0.2, 0.15, 1.0));
    const glm::dvec3 east = glm::normalize(glm::cross(glm::dvec3(0.0, 1.0, 0.0), up));
    fits::Camera::ThirdPersonView view;
    view.focus = fits::surfacePosition(up, planet) + up * 1.5;
    view.up = up;
    view.facing = glm::normalize(glm::cross(up, east));
    camera.beginThirdPerson(view, planet);
    REQUIRE(glm::dot(view.focus - camera.position, view.facing) > 1.0);
    REQUIRE(glm::length(camera.position) > glm::length(fits::surfacePosition(camera.position, planet)) + 0.3);

    view.sprinting = true;
    for (int i = 0; i < 40; ++i) camera.updateThirdPerson(view, 0.016, planet);
    REQUIRE(camera.focalLengthMm < 26.0);
    const double sprintFocal = camera.focalLengthMm;

    camera.addThirdPersonPitch(-2.0);
    for (int i = 0; i < 30; ++i) camera.updateThirdPerson(view, 0.016, planet);
    REQUIRE(glm::length(camera.position) >= glm::length(fits::surfacePosition(camera.position, planet)) + 0.35);

    view.sprinting = false;
    view.crouching = true;
    for (int i = 0; i < 45; ++i) camera.updateThirdPerson(view, 0.016, planet);
    REQUIRE(camera.focalLengthMm > sprintFocal + 4.0);
}
