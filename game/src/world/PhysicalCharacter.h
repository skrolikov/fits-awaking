#pragma once

#include "world/CharacterAssets.h"
#include "world/Planet.h"
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace fits {

struct TerrainSlopeAnalysis {
    float groundHeightCenter = 0.0f;
    float groundHeightLeftFoot = 0.0f;
    float groundHeightRightFoot = 0.0f;
    glm::vec3 groundNormal{0.0f, 1.0f, 0.0f};
    float slopeAngleDegrees = 0.0f;
    float forwardPitchRadians = 0.0f;
    float lateralRollRadians = 0.0f;
};

struct FootContactState {
    bool leftGrounded = true;
    bool rightGrounded = true;
    glm::vec3 leftContactPoint{0.0f};
    glm::vec3 rightContactPoint{0.0f};
    float leftFootForce = 0.0f;
    float rightFootForce = 0.0f;
};

struct BalanceState {
    glm::vec3 centerOfMass{0.0f, 1.0f, 0.0f};
    glm::vec3 centerOfMassVelocity{0.0f};
    glm::vec3 supportCenter{0.0f};
    glm::vec2 comSupportOffset{0.0f};
    float spinePitchCorrection = 0.0f;
    float spineRollCorrection = 0.0f;
    float pelvisDrop = 0.0f;
    bool balanced = true;
};

struct PhysicalLimbDebug {
    std::string name;
    int skeletonBoneIndex = -1;
    glm::vec3 worldPosition{0.0f};
    glm::quat worldRotation{1.0f, 0.0f, 0.0f, 0.0f};
    float halfHeight = 0.1f;
    float radius = 0.05f;
};

enum class LocomotionGait { Idle, Walk, Run, Sprint, Crouch, Jump, Fall, Land };

struct CharacterCommand {
    float strafe = 0.0f;
    float forward = 0.0f;
    bool sprint = false;
    bool crouch = false;
    bool jumpPressed = false;
};

struct LocomotionStatus {
    LocomotionGait gait = LocomotionGait::Idle;
    bool grounded = true;
    bool crouching = false;
    float planarSpeed = 0.0f;
    float verticalSpeed = 0.0f;
    float airHeight = 0.0f;
};

class PhysicalCharacter {
public:
    static constexpr float kFixedStepSeconds = 1.0f / 120.0f;

    PhysicalCharacter(const PlanetConfig& planet, const CharacterSkeleton& primarySkeleton);
    ~PhysicalCharacter();
    PhysicalCharacter(const PhysicalCharacter&) = delete;
    PhysicalCharacter& operator=(const PhysicalCharacter&) = delete;

    void setOriginOnPlanet(glm::dvec3 planetRadialDir, float headingRadians = 0.0f);
    void setSyntheticSlope(float pitchDegrees, float rollDegrees = 0.0f);
    void clearSyntheticSlope();

    void setAnimationClips(std::vector<CharacterAnimationClip> clips);
    void selectClip(int clipIndex);
    int activeClipIndex() const { return activeClip_; }
    std::size_t clipCount() const { return clips_.size(); }
    std::string_view activeClipName() const;

    void setActiveRagdollEnabled(bool enabled) { activeMotors_ = enabled; }
    bool activeRagdollEnabled() const { return activeMotors_; }

    void applyPushImpulse(glm::vec3 localImpulse);
    void resetPose();

    void setPlayable(bool enabled);
    bool playable() const { return playable_; }
    void setCommand(const CharacterCommand& command);
    void addYaw(float radians);
    const LocomotionStatus& locomotion() const { return locomotion_; }
    float headingRadians() const { return headingRadians_; }
    glm::dvec3 facingDirection() const;
    glm::dvec3 aimFocus() const;
    glm::vec2 localPlanarOffset() const { return localPositionXZ_; }

    void update(double deltaSeconds);
    void stepFixed(float dt = kFixedStepSeconds);

    glm::dvec3 worldOrigin() const { return worldOrigin_; }
    glm::dvec3 planetUp() const { return planetUp_; }
    glm::dvec3 planetEast() const { return planetEast_; }
    glm::dvec3 planetNorth() const { return planetNorth_; }
    glm::mat3 localToWorldRotation() const;
    glm::dvec3 characterWorldPosition() const;

    const TerrainSlopeAnalysis& terrainAnalysis() const { return terrain_; }
    const FootContactState& footContacts() const { return contacts_; }
    const BalanceState& balanceState() const { return balance_; }
    const std::vector<glm::mat4>& currentGlobalPose() const { return finalGlobalPose_; }
    const std::vector<glm::mat4>& desiredGlobalPose() const { return desiredGlobalPose_; }
    std::vector<PhysicalLimbDebug> limbStates() const;
    float averageTrackingErrorMeters() const { return avgTrackingError_; }
    std::uint64_t physicsSteps() const { return stepCount_; }

    void buildSkinningMatrices(const CharacterSkeleton& targetSkeleton, std::vector<glm::mat4>& outPalette) const;

    static void solveTwoBoneIK(glm::vec3 rootPos, glm::vec3 midPos, glm::vec3 endPos,
        glm::vec3 targetPos, glm::vec3 poleVector,
        glm::quat& ioRootGlobalRot, glm::quat& ioMidGlobalRot);

private:
    struct JoltImpl;
    std::unique_ptr<JoltImpl> impl_;

    PlanetConfig planet_;
    CharacterSkeleton skeleton_;
    std::vector<CharacterAnimationClip> clips_;
    int activeClip_ = 0;
    float animTime_ = 0.0f;
    double accumulator_ = 0.0;
    std::uint64_t stepCount_ = 0;
    bool activeMotors_ = true;

    glm::dvec3 worldOrigin_{0.0, 0.0, 640'000.0};
    glm::dvec3 planetUp_{0.0, 0.0, 1.0};
    glm::dvec3 planetEast_{1.0, 0.0, 0.0};
    glm::dvec3 planetNorth_{0.0, 1.0, 0.0};
    float headingRadians_ = 0.0f;
    glm::vec2 localPositionXZ_{0.0f, 0.0f};

    bool useSyntheticSlope_ = false;
    float syntheticPitchRad_ = 0.0f;
    float syntheticRollRad_ = 0.0f;

    int idxRoot_ = -1;
    int idxPelvis_ = -1;
    int idxSpine01_ = -1;
    int idxSpine02_ = -1;
    int idxSpine03_ = -1;
    int idxNeck_ = -1;
    int idxHead_ = -1;
    int idxThighL_ = -1;
    int idxCalfL_ = -1;
    int idxFootL_ = -1;
    int idxThighR_ = -1;
    int idxCalfR_ = -1;
    int idxFootR_ = -1;
    int idxUpperArmL_ = -1;
    int idxLowerArmL_ = -1;
    int idxHandL_ = -1;
    int idxUpperArmR_ = -1;
    int idxLowerArmR_ = -1;
    int idxHandR_ = -1;

    float bindPelvisHeight_ = 0.95f;
    float bindFootHeightL_ = 0.08f;
    float bindFootHeightR_ = 0.08f;

    TerrainSlopeAnalysis terrain_{};
    FootContactState contacts_{};
    BalanceState balance_{};
    float avgTrackingError_ = 0.0f;

    bool playable_ = false;
    CharacterCommand command_{};
    LocomotionStatus locomotion_{};
    float planarSpeed_ = 0.0f;
    float verticalSpeed_ = 0.0f;
    float airHeight_ = 0.0f;
    float sprintHold_ = 0.0f;
    float landTimer_ = 0.0f;
    float actionTime_ = 0.0f;
    float locoTime_ = 0.0f;
    float gaitBlend_ = 1.0f;
    float leanPitch_ = 0.0f;
    float leanRoll_ = 0.0f;
    LocomotionGait blendedGait_ = LocomotionGait::Idle;
    glm::vec2 moveDir_{0.0f, 1.0f};
    std::vector<BoneTransform> prevLocoPose_;
    struct LocoClips {
        int idle = -1;
        int crouchIdle = -1;
        int crouchF = -1, crouchB = -1, crouchL = -1, crouchR = -1;
        int walkF = -1, walkB = -1, walkL = -1, walkR = -1;
        int runF = -1, runB = -1, runL = -1, runR = -1;
        int sprintF = -1;
        int jumpStart = -1, jumpFall = -1, jumpLand = -1;
    } loco_;

    std::vector<BoneTransform> desiredLocalPose_;
    std::vector<glm::mat4> desiredGlobalPose_;
    std::vector<glm::mat4> finalGlobalPose_;

    float sampleLocalGroundHeight(float localX, float localZ) const;
    TerrainSlopeAnalysis analyzeTerrainSlope(glm::vec3 footLeftLocal, glm::vec3 footRightLocal) const;
    void generateDesiredPose(float dt);
    void resolveLocomotionClips();
    void integrateLocomotion(float dt);
    void reprojectOrigin();
    void sampleLocomotionPose(float dt);
    int clipByToken(std::string_view token) const;
};

glm::dvec3 defaultCharacterSlopeDirection(const PlanetConfig& config);

}
