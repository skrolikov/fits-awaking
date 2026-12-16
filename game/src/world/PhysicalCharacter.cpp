#include "world/PhysicalCharacter.h"
#include "world/TerrainDensity.h"

#include <Jolt/Jolt.h>
#include <Jolt/RegisterTypes.h>
#include <Jolt/Core/Factory.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Core/JobSystemSingleThreaded.h>
#include <Jolt/Physics/PhysicsSettings.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Constraints/SwingTwistConstraint.h>
#include <Jolt/Physics/Constraints/SixDOFConstraint.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyLockMulti.h>
#include <Jolt/Physics/Ragdoll/Ragdoll.h>
#include <Jolt/Skeleton/Skeleton.h>
#include <Jolt/Skeleton/SkeletonPose.h>

#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <mutex>

namespace fits {
namespace {

namespace Layers {
    static constexpr JPH::ObjectLayer NON_MOVING = 0;
    static constexpr JPH::ObjectLayer MOVING = 1;
    static constexpr JPH::ObjectLayer NUM_LAYERS = 2;
}

namespace BroadPhaseLayers {
    static constexpr JPH::BroadPhaseLayer NON_MOVING(0);
    static constexpr JPH::BroadPhaseLayer MOVING(1);
    static constexpr JPH::uint NUM_LAYERS = 2;
}

class BPLayerInterfaceImpl final : public JPH::BroadPhaseLayerInterface {
public:
    BPLayerInterfaceImpl() {
        mObjectToBroadPhase[Layers::NON_MOVING] = BroadPhaseLayers::NON_MOVING;
        mObjectToBroadPhase[Layers::MOVING] = BroadPhaseLayers::MOVING;
    }
    JPH::uint GetNumBroadPhaseLayers() const override { return BroadPhaseLayers::NUM_LAYERS; }
    JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer inLayer) const override {
        return mObjectToBroadPhase[inLayer];
    }
#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
    const char* GetBroadPhaseLayerName(JPH::BroadPhaseLayer inLayer) const override {
        switch (static_cast<JPH::BroadPhaseLayer::Type>(inLayer)) {
        case static_cast<JPH::BroadPhaseLayer::Type>(BroadPhaseLayers::NON_MOVING): return "NON_MOVING";
        case static_cast<JPH::BroadPhaseLayer::Type>(BroadPhaseLayers::MOVING): return "MOVING";
        default: return "INVALID";
        }
    }
#endif
private:
    JPH::BroadPhaseLayer mObjectToBroadPhase[Layers::NUM_LAYERS];
};

class ObjectVsBroadPhaseLayerFilterImpl final : public JPH::ObjectVsBroadPhaseLayerFilter {
public:
    bool ShouldCollide(JPH::ObjectLayer inLayer1, JPH::BroadPhaseLayer inLayer2) const override {
        if (inLayer1 == Layers::NON_MOVING) return inLayer2 == BroadPhaseLayers::MOVING;
        return true;
    }
};

class ObjectLayerPairFilterImpl final : public JPH::ObjectLayerPairFilter {
public:
    bool ShouldCollide(JPH::ObjectLayer inObject1, JPH::ObjectLayer inObject2) const override {
        if (inObject1 == Layers::NON_MOVING) return inObject2 == Layers::MOVING;
        return true;
    }
};

void ensureJoltInitialized() {
    static std::once_flag once;
    std::call_once(once, [] {
        JPH::RegisterDefaultAllocator();
        if (!JPH::Factory::sInstance) {
            JPH::Factory::sInstance = new JPH::Factory();
        }
        JPH::RegisterTypes();
    });
}

JPH::Vec3 toJph(const glm::vec3& v) { return JPH::Vec3(v.x, v.y, v.z); }
glm::vec3 toGlm(const JPH::Vec3& v) { return glm::vec3(v.GetX(), v.GetY(), v.GetZ()); }
JPH::Quat toJph(const glm::quat& q) { return JPH::Quat(q.x, q.y, q.z, q.w).Normalized(); }
glm::quat toGlm(const JPH::Quat& q) { return glm::normalize(glm::quat(q.GetW(), q.GetX(), q.GetY(), q.GetZ())); }

JPH::Mat44 toJphMat44(const glm::mat4& m) {
    return JPH::Mat44(
        JPH::Vec4(m[0][0], m[0][1], m[0][2], m[0][3]),
        JPH::Vec4(m[1][0], m[1][1], m[1][2], m[1][3]),
        JPH::Vec4(m[2][0], m[2][1], m[2][2], m[2][3]),
        JPH::Vec4(m[3][0], m[3][1], m[3][2], m[3][3]));
}

glm::mat4 toGlmMat4(const JPH::Mat44& m) {
    glm::mat4 out(1.0f);
    for (int col = 0; col < 4; ++col) {
        const JPH::Vec4 c = m.GetColumn4(col);
        out[col] = glm::vec4(c.GetX(), c.GetY(), c.GetZ(), c.GetW());
    }
    return out;
}

int findFirstBoneAlias(const CharacterSkeleton& skel, std::initializer_list<std::string_view> names) {
    for (std::string_view name : names) {
        const int idx = skel.findBone(name);
        if (idx >= 0) return idx;
    }
    return -1;
}

glm::quat quatFromMat4(const glm::mat4& m) {
    glm::mat3 r(1.0f);
    const float sx = glm::length(glm::vec3(m[0]));
    const float sy = glm::length(glm::vec3(m[1]));
    const float sz = glm::length(glm::vec3(m[2]));
    if (sx > 1e-6f) r[0] = glm::vec3(m[0]) / sx;
    if (sy > 1e-6f) r[1] = glm::vec3(m[1]) / sy;
    if (sz > 1e-6f) r[2] = glm::vec3(m[2]) / sz;
    return glm::normalize(glm::quat_cast(r));
}

glm::mat4 makeMat4(const glm::vec3& pos, const glm::quat& rot) {
    glm::mat4 m = glm::mat4_cast(glm::normalize(rot));
    m[3] = glm::vec4(pos, 1.0f);
    return m;
}

}

struct PhysicalCharacter::JoltImpl {
    BPLayerInterfaceImpl bpLayerInterface;
    ObjectVsBroadPhaseLayerFilterImpl objVsBpFilter;
    ObjectLayerPairFilterImpl objPairFilter;
    JPH::TempAllocatorImpl tempAllocator{4 * 1024 * 1024};
    JPH::JobSystemSingleThreaded jobSystem{JPH::cMaxPhysicsJobs};
    JPH::PhysicsSystem physicsSystem;

    JPH::BodyID floorBodyId;
    JPH::Ref<JPH::RagdollSettings> ragdollSettings;
    JPH::Ref<JPH::Ragdoll> ragdoll;
    JPH::SkeletonPose targetPose;
    JPH::SkeletonPose prevTargetPose;
    JPH::SkeletonPose actualPose;
    bool hasPrevPose = false;

    struct PartMapping {
        std::string name;
        int ragdollParent = -1;
        int skelBoneIndex = -1;
        float halfHeight = 0.1f;
        float radius = 0.05f;
        float massKg = 5.0f;
        glm::mat4 bindWorld{1.0f};
        glm::mat4 invBindWorld{1.0f};
    };
    std::vector<PartMapping> parts;

    JoltImpl() {
        physicsSystem.Init(256, 0, 1024, 1024, bpLayerInterface, objVsBpFilter, objPairFilter);
        physicsSystem.SetGravity(JPH::Vec3(0.0f, -9.81f, 0.0f));
    }

    ~JoltImpl() {
        if (ragdoll) {
            ragdoll->RemoveFromPhysicsSystem();
            ragdoll = nullptr;
        }
        if (!floorBodyId.IsInvalid()) {
            JPH::BodyInterface& bi = physicsSystem.GetBodyInterface();
            bi.RemoveBody(floorBodyId);
            bi.DestroyBody(floorBodyId);
        }
    }
};

glm::dvec3 defaultCharacterSlopeDirection(const PlanetConfig& config) {
    const auto baseSite = makeCaveSite(config).up;
    const auto east = glm::normalize(glm::cross(glm::dvec3(0, 1, 0), baseSite));
    const auto north = glm::normalize(glm::cross(east, baseSite));
    const glm::dvec2 valleyAxis(-0.8848, 0.4659);
    const glm::dvec2 valleyPerp(-valleyAxis.y, valleyAxis.x);
    const glm::dvec2 valleyCenter = valleyAxis * 5200.0 + valleyPerp * 2600.0;
    const glm::dvec2 slopePoint = valleyCenter - valleyAxis * 1865.0 + valleyPerp * 412.0;
    return glm::normalize(baseSite * config.radius + east * slopePoint.x + north * slopePoint.y);
}

PhysicalCharacter::PhysicalCharacter(const PlanetConfig& planet, const CharacterSkeleton& primarySkeleton)
    : planet_(planet), skeleton_(primarySkeleton) {
    ensureJoltInitialized();
    impl_ = std::make_unique<JoltImpl>();

    idxRoot_ = findFirstBoneAlias(skeleton_, {"root"});
    idxPelvis_ = findFirstBoneAlias(skeleton_, {"pelvis", "hips"});
    idxSpine01_ = findFirstBoneAlias(skeleton_, {"spine_01", "spine1", "spine"});
    idxSpine02_ = findFirstBoneAlias(skeleton_, {"spine_02", "spine2"});
    idxSpine03_ = findFirstBoneAlias(skeleton_, {"spine_03", "spine3", "chest"});
    idxNeck_ = findFirstBoneAlias(skeleton_, {"neck_01", "neck"});
    idxHead_ = findFirstBoneAlias(skeleton_, {"head"});
    idxThighL_ = findFirstBoneAlias(skeleton_, {"thigh_l", "leftupleg"});
    idxCalfL_ = findFirstBoneAlias(skeleton_, {"calf_l", "leftleg"});
    idxFootL_ = findFirstBoneAlias(skeleton_, {"foot_l", "leftfoot"});
    idxThighR_ = findFirstBoneAlias(skeleton_, {"thigh_r", "rightupleg"});
    idxCalfR_ = findFirstBoneAlias(skeleton_, {"calf_r", "rightleg"});
    idxFootR_ = findFirstBoneAlias(skeleton_, {"foot_r", "rightfoot"});
    idxUpperArmL_ = findFirstBoneAlias(skeleton_, {"upperarm_l", "leftarm"});
    idxLowerArmL_ = findFirstBoneAlias(skeleton_, {"lowerarm_l", "leftforearm"});
    idxHandL_ = findFirstBoneAlias(skeleton_, {"hand_l", "lefthand"});
    idxUpperArmR_ = findFirstBoneAlias(skeleton_, {"upperarm_r", "rightarm"});
    idxLowerArmR_ = findFirstBoneAlias(skeleton_, {"lowerarm_r", "rightforearm"});
    idxHandR_ = findFirstBoneAlias(skeleton_, {"hand_r", "righthand"});

    auto boneBindPos = [&](int idx, glm::vec3 fallback) -> glm::vec3 {
        if (idx >= 0 && static_cast<std::size_t>(idx) < skeleton_.bones.size()) {
            return glm::vec3(skeleton_.bones[idx].bindGlobal[3]);
        }
        return fallback;
    };
    auto boneBindMat = [&](int idx, glm::vec3 fallbackPos) -> glm::mat4 {
        if (idx >= 0 && static_cast<std::size_t>(idx) < skeleton_.bones.size()) {
            glm::mat4 m = makeMat4(glm::vec3(skeleton_.bones[idx].bindGlobal[3]), quatFromMat4(skeleton_.bones[idx].bindGlobal));
            return m;
        }
        return makeMat4(fallbackPos, glm::quat(1.0f, 0.0f, 0.0f, 0.0f));
    };

    bindPelvisHeight_ = std::max(0.55f, boneBindPos(idxPelvis_, glm::vec3(0.0f, 0.96f, 0.0f)).y);
    bindFootHeightL_ = std::max(0.02f, boneBindPos(idxFootL_, glm::vec3(-0.14f, 0.09f, 0.0f)).y);
    bindFootHeightR_ = std::max(0.02f, boneBindPos(idxFootR_, glm::vec3(0.14f, 0.09f, 0.0f)).y);

    struct LimbSpec {
        const char* name;
        int parentPart;
        int skelIdx;
        glm::vec3 fallbackPos;
        float halfH;
        float radius;
        float massKg;
        float coneDeg;
        float twistDeg;
    };

    const int spineMidIdx = idxSpine02_ >= 0 ? idxSpine02_ : idxSpine01_;
    const int chestIdx = idxSpine03_ >= 0 ? idxSpine03_ : spineMidIdx;

    const std::array<LimbSpec, 14> specs{{
        {"Pelvis",     -1, idxPelvis_,    { 0.00f, 0.96f, 0.00f}, 0.08f, 0.11f, 14.0f,  0.0f,  0.0f},
        {"Spine",       0, spineMidIdx,   { 0.00f, 1.16f, 0.00f}, 0.09f, 0.10f, 12.0f, 22.0f, 18.0f},
        {"Chest",       1, chestIdx,      { 0.00f, 1.36f, 0.00f}, 0.10f, 0.11f, 14.0f, 22.0f, 18.0f},
        {"Head",        2, idxHead_,      { 0.00f, 1.64f, 0.00f}, 0.07f, 0.09f,  5.0f, 35.0f, 40.0f},
        {"UpperArmL",   2, idxUpperArmL_, {-0.20f, 1.44f, 0.00f}, 0.11f, 0.048f, 2.8f, 65.0f, 45.0f},
        {"LowerArmL",   4, idxLowerArmL_, {-0.44f, 1.44f, 0.00f}, 0.11f, 0.040f, 1.8f, 65.0f, 30.0f},
        {"UpperArmR",   2, idxUpperArmR_, { 0.20f, 1.44f, 0.00f}, 0.11f, 0.048f, 2.8f, 65.0f, 45.0f},
        {"LowerArmR",   6, idxLowerArmR_, { 0.44f, 1.44f, 0.00f}, 0.11f, 0.040f, 1.8f, 65.0f, 30.0f},
        {"ThighL",      0, idxThighL_,    {-0.11f, 0.90f, 0.00f}, 0.16f, 0.068f, 8.5f, 55.0f, 25.0f},
        {"CalfL",       8, idxCalfL_,     {-0.11f, 0.49f, 0.00f}, 0.16f, 0.052f, 4.5f, 65.0f, 15.0f},
        {"FootL",       9, idxFootL_,     {-0.11f, 0.09f, 0.03f}, 0.05f, 0.045f, 1.5f, 35.0f, 15.0f},
        {"ThighR",      0, idxThighR_,    { 0.11f, 0.90f, 0.00f}, 0.16f, 0.068f, 8.5f, 55.0f, 25.0f},
        {"CalfR",      11, idxCalfR_,     { 0.11f, 0.49f, 0.00f}, 0.16f, 0.052f, 4.5f, 65.0f, 15.0f},
        {"FootR",      12, idxFootR_,     { 0.11f, 0.09f, 0.03f}, 0.05f, 0.045f, 1.5f, 35.0f, 15.0f},
    }};

    JPH::Ref<JPH::Skeleton> joltSkel = new JPH::Skeleton();
    impl_->parts.resize(specs.size());
    for (std::size_t i = 0; i < specs.size(); ++i) {
        const auto& s = specs[i];
        joltSkel->AddJoint(s.name, s.parentPart);
        auto& pm = impl_->parts[i];
        pm.name = s.name;
        pm.ragdollParent = s.parentPart;
        pm.skelBoneIndex = s.skelIdx;
        pm.halfHeight = s.halfH;
        pm.radius = s.radius;
        pm.massKg = s.massKg;
        pm.bindWorld = boneBindMat(s.skelIdx, s.fallbackPos);
        pm.invBindWorld = glm::inverse(pm.bindWorld);
    }
    joltSkel->CalculateParentJointIndices();

    impl_->ragdollSettings = new JPH::RagdollSettings();
    impl_->ragdollSettings->mSkeleton = joltSkel;
    impl_->ragdollSettings->mParts.resize(specs.size());

    std::vector<JPH::Mat44> bindJoltMats(specs.size());
    for (std::size_t i = 0; i < specs.size(); ++i) {
        const auto& s = specs[i];
        const auto& pm = impl_->parts[i];
        const glm::vec3 jointPos = glm::vec3(pm.bindWorld[3]);
        const glm::quat jointRot = quatFromMat4(pm.bindWorld);
        bindJoltMats[i] = toJphMat44(pm.bindWorld);

        glm::vec3 childOffset(0.0f);
        int childCount = 0;
        for (std::size_t c = 0; c < specs.size(); ++c) {
            if (specs[c].parentPart == static_cast<int>(i)) {
                childOffset += glm::vec3(impl_->parts[c].bindWorld[3]) - jointPos;
                ++childCount;
            }
        }
        glm::vec3 localCenter(0.0f);
        if (childCount == 1 && glm::length(childOffset) > 0.04f) {
            localCenter = glm::conjugate(jointRot) * (childOffset * 0.45f);
        } else if (s.name == std::string_view("FootL") || s.name == std::string_view("FootR")) {
            localCenter = glm::conjugate(jointRot) * glm::vec3(0.0f, -0.02f, 0.04f);
        }

        JPH::Ref<JPH::Shape> baseCapsule = new JPH::CapsuleShape(s.halfH, s.radius);
        JPH::Ref<JPH::Shape> shape = baseCapsule;
        if (glm::length(localCenter) > 1e-3f) {
            JPH::RotatedTranslatedShapeSettings rtSettings(toJph(localCenter), JPH::Quat::sIdentity(), baseCapsule);
            shape = rtSettings.Create().Get();
        }

        JPH::RagdollSettings::Part& part = impl_->ragdollSettings->mParts[i];
        part.SetShape(shape);
        part.mPosition = JPH::RVec3(jointPos.x, jointPos.y, jointPos.z);
        part.mRotation = toJph(jointRot);
        part.mMotionType = JPH::EMotionType::Dynamic;
        part.mObjectLayer = Layers::MOVING;
        part.mLinearDamping = 0.5f;
        part.mAngularDamping = 0.8f;
        part.mFriction = 0.85f;
        part.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
        part.mMassPropertiesOverride.mMass = s.massKg;

        if (s.parentPart >= 0) {
            const glm::vec3 parentPos = glm::vec3(impl_->parts[s.parentPart].bindWorld[3]);
            glm::vec3 axis = jointPos - parentPos;
            if (glm::length(axis) < 1e-4f) axis = glm::vec3(0.0f, 1.0f, 0.0f);
            else axis = glm::normalize(axis);
            glm::vec3 perp = std::abs(axis.z) < 0.9f ? glm::normalize(glm::cross(axis, glm::vec3(0, 0, 1)))
                                                     : glm::normalize(glm::cross(axis, glm::vec3(1, 0, 0)));

            JPH::Ref<JPH::SwingTwistConstraintSettings> st = new JPH::SwingTwistConstraintSettings();
            st->mSpace = JPH::EConstraintSpace::WorldSpace;
            st->mPosition1 = st->mPosition2 = JPH::RVec3(jointPos.x, jointPos.y, jointPos.z);
            st->mTwistAxis1 = st->mTwistAxis2 = toJph(axis);
            st->mPlaneAxis1 = st->mPlaneAxis2 = toJph(perp);
            st->mNormalHalfConeAngle = JPH::DegreesToRadians(s.coneDeg);
            st->mPlaneHalfConeAngle = JPH::DegreesToRadians(s.coneDeg);
            st->mTwistMinAngle = -JPH::DegreesToRadians(s.twistDeg);
            st->mTwistMaxAngle = JPH::DegreesToRadians(s.twistDeg);
            st->mMaxFrictionTorque = 3.5f;
            st->mSwingMotorSettings = JPH::MotorSettings(22.0f, 1.0f, 1800.0f, 1200.0f);
            st->mTwistMotorSettings = JPH::MotorSettings(22.0f, 1.0f, 1800.0f, 1200.0f);
            part.mToParent = st;
        }
    }

    impl_->ragdollSettings->Stabilize();
    impl_->ragdollSettings->CalculateConstraintPriorities();
    impl_->ragdollSettings->DisableParentChildCollisions(bindJoltMats.data(), 0.04f);
    impl_->ragdollSettings->CalculateBodyIndexToConstraintIndex();
    impl_->ragdollSettings->CalculateConstraintIndexToBodyIdxPair();

    JPH::BodyInterface& bi = impl_->physicsSystem.GetBodyInterface();
    JPH::Ref<JPH::BoxShape> floorShape = new JPH::BoxShape(JPH::Vec3(25.0f, 1.0f, 25.0f));
    JPH::BodyCreationSettings floorSettings(floorShape, JPH::RVec3(0.0f, -1.0f, 0.0f), JPH::Quat::sIdentity(),
        JPH::EMotionType::Kinematic, Layers::NON_MOVING);
    floorSettings.mFriction = 0.9f;
    impl_->floorBodyId = bi.CreateAndAddBody(floorSettings, JPH::EActivation::DontActivate);

    impl_->ragdoll = impl_->ragdollSettings->CreateRagdoll(1, 0, &impl_->physicsSystem);
    impl_->ragdoll->AddToPhysicsSystem(JPH::EActivation::Activate);

    impl_->targetPose.SetSkeleton(joltSkel);
    impl_->prevTargetPose.SetSkeleton(joltSkel);
    impl_->actualPose.SetSkeleton(joltSkel);

    setOriginOnPlanet(defaultCharacterSlopeDirection(planet_), 0.35f);
    resetPose();
}

PhysicalCharacter::~PhysicalCharacter() = default;

void PhysicalCharacter::setOriginOnPlanet(glm::dvec3 planetRadialDir, float headingRadians) {
    planetUp_ = glm::normalize(planetRadialDir);
    planetEast_ = glm::normalize(glm::cross(std::abs(planetUp_.y) < 0.95 ? glm::dvec3(0, 1, 0) : glm::dvec3(1, 0, 0), planetUp_));
    planetNorth_ = glm::normalize(glm::cross(planetEast_, planetUp_));
    worldOrigin_ = surfacePosition(planetUp_, planet_);
    headingRadians_ = headingRadians;
    localPositionXZ_ = {0.0f, 0.0f};
}

void PhysicalCharacter::setSyntheticSlope(float pitchDegrees, float rollDegrees) {
    useSyntheticSlope_ = true;
    syntheticPitchRad_ = glm::radians(std::clamp(pitchDegrees, -35.0f, 35.0f));
    syntheticRollRad_ = glm::radians(std::clamp(rollDegrees, -35.0f, 35.0f));
}

void PhysicalCharacter::clearSyntheticSlope() {
    useSyntheticSlope_ = false;
    syntheticPitchRad_ = 0.0f;
    syntheticRollRad_ = 0.0f;
}

void PhysicalCharacter::setAnimationClips(std::vector<CharacterAnimationClip> clips) {
    clips_ = std::move(clips);
    activeClip_ = 0;
    animTime_ = 0.0f;
    resolveLocomotionClips();
}

int PhysicalCharacter::clipByToken(std::string_view token) const {
    for (int i = 0; i < static_cast<int>(clips_.size()); ++i) {
        if (clips_[i].name.find(token) != std::string::npos) return i;
    }
    return -1;
}

void PhysicalCharacter::resolveLocomotionClips() {
    loco_ = {};
    loco_.idle = clipByToken("Stand_Idle");
    loco_.crouchIdle = clipByToken("Crouch_Idle");
    loco_.crouchF = clipByToken("Crouch_Loop_F_");
    loco_.crouchB = clipByToken("Crouch_Loop_B_");
    loco_.crouchL = clipByToken("Crouch_Loop_LL");
    loco_.crouchR = clipByToken("Crouch_Loop_RR");
    loco_.walkF = clipByToken("Walk_Loop_F_");
    loco_.walkB = clipByToken("Walk_Loop_B_");
    loco_.walkL = clipByToken("Walk_Loop_LL");
    loco_.walkR = clipByToken("Walk_Loop_RR");
    loco_.runF = clipByToken("Run_Loop_F_");
    loco_.runB = clipByToken("Run_Loop_B_");
    loco_.runL = clipByToken("Run_Loop_LL");
    loco_.runR = clipByToken("Run_Loop_RR");
    loco_.sprintF = clipByToken("Sprint_Loop_F_");
    loco_.jumpStart = clipByToken("Jump_F_Start");
    loco_.jumpFall = clipByToken("Jump_Loop_Fall");
    loco_.jumpLand = clipByToken("Jump_F_Land");
}

void PhysicalCharacter::setPlayable(bool enabled) {
    if (playable_ == enabled) return;
    playable_ = enabled;
    planarSpeed_ = 0.0f;
    verticalSpeed_ = 0.0f;
    airHeight_ = 0.0f;
    sprintHold_ = 0.0f;
    landTimer_ = 0.0f;
    actionTime_ = 0.0f;
    leanPitch_ = 0.0f;
    leanRoll_ = 0.0f;
    gaitBlend_ = 1.0f;
    locomotion_ = {};
    command_ = {};
    blendedGait_ = LocomotionGait::Idle;
}

void PhysicalCharacter::setCommand(const CharacterCommand& command) {
    command_ = command;
    command_.forward = std::clamp(command_.forward, -1.0f, 1.0f);
    command_.strafe = std::clamp(command_.strafe, -1.0f, 1.0f);
}

void PhysicalCharacter::addYaw(float radians) {
    if (!std::isfinite(radians)) return;
    headingRadians_ += radians;
    const float turn = 6.28318530718f;
    headingRadians_ -= std::floor(headingRadians_ / turn) * turn;
}

glm::dvec3 PhysicalCharacter::facingDirection() const {
    const float c = std::cos(headingRadians_);
    const float s = std::sin(headingRadians_);
    return glm::normalize(planetEast_ * static_cast<double>(s) + planetNorth_ * static_cast<double>(c));
}

glm::dvec3 PhysicalCharacter::aimFocus() const {
    const float eye = (locomotion_.crouching ? 1.12f : 1.52f) + airHeight_;
    return worldOrigin_ + planetUp_ * static_cast<double>(eye)
        + planetEast_ * static_cast<double>(localPositionXZ_.x)
        + planetNorth_ * static_cast<double>(localPositionXZ_.y);
}

void PhysicalCharacter::reprojectOrigin() {
    if (useSyntheticSlope_) return;
    const double x = localPositionXZ_.x;
    const double z = localPositionXZ_.y;
    if (x * x + z * z < 1e-10) return;
    const glm::dvec3 shifted = worldOrigin_ + planetEast_ * x + planetNorth_ * z;
    const double len = glm::length(shifted);
    if (len < 1.0) return;
    const glm::dvec3 up = shifted / len;
    const float c = std::cos(headingRadians_);
    const float s = std::sin(headingRadians_);
    glm::dvec3 forward = planetEast_ * static_cast<double>(s) + planetNorth_ * static_cast<double>(c);
    forward -= up * glm::dot(forward, up);
    if (glm::dot(forward, forward) < 1e-10) forward = planetNorth_ - up * glm::dot(planetNorth_, up);
    forward = glm::normalize(forward);

    glm::dvec3 east = planetEast_ - up * glm::dot(planetEast_, up);
    if (glm::dot(east, east) < 1e-10) east = glm::cross(up, forward);
    east = glm::normalize(east);
    glm::dvec3 north = glm::cross(east, up);
    if (glm::dot(north, north) < 1e-10) return;
    north = glm::normalize(north);

    planetUp_ = up;
    planetEast_ = east;
    planetNorth_ = north;
    headingRadians_ = std::atan2(static_cast<float>(glm::dot(forward, planetEast_)), static_cast<float>(glm::dot(forward, planetNorth_)));
    worldOrigin_ = surfacePosition(up, planet_);
    localPositionXZ_ = {0.0f, 0.0f};
}

void PhysicalCharacter::integrateLocomotion(float dt) {
    if (!playable_ || dt <= 0.0f) return;
    const float forward = command_.forward;
    const float strafe = command_.strafe;
    const float inputMag = std::min(1.0f, std::sqrt(forward * forward + strafe * strafe));
    const bool wantsMove = inputMag > 0.08f;
    const bool crouchHeld = command_.crouch && locomotion_.grounded && airHeight_ <= 0.02f;

    if (command_.sprint && forward > 0.55f && std::abs(strafe) < 0.45f && locomotion_.grounded && !crouchHeld) sprintHold_ += dt;
    else sprintHold_ = std::max(0.0f, sprintHold_ - dt * 1.5f);

    if (!locomotion_.grounded) {
        verticalSpeed_ -= static_cast<float>(planet_.surfaceGravity) * dt;
        airHeight_ += verticalSpeed_ * dt;
        if (airHeight_ <= 0.0f && verticalSpeed_ <= 0.0f) {
            airHeight_ = 0.0f;
            verticalSpeed_ = 0.0f;
            locomotion_.grounded = true;
            landTimer_ = 0.34f;
            actionTime_ = 0.0f;
            locomotion_.gait = LocomotionGait::Land;
        } else if (verticalSpeed_ < 1.15f) {
            if (locomotion_.gait != LocomotionGait::Fall) actionTime_ = 0.0f;
            locomotion_.gait = LocomotionGait::Fall;
            actionTime_ += dt;
        } else {
            locomotion_.gait = LocomotionGait::Jump;
            actionTime_ += dt;
        }
    } else if (landTimer_ > 0.0f) {
        landTimer_ -= dt;
        actionTime_ += dt;
        locomotion_.gait = LocomotionGait::Land;
    }

    if (locomotion_.grounded && command_.jumpPressed && !crouchHeld && landTimer_ <= 0.0f) {
        verticalSpeed_ = 5.15f;
        airHeight_ = 0.02f;
        locomotion_.grounded = false;
        locomotion_.gait = LocomotionGait::Jump;
        actionTime_ = 0.0f;
        landTimer_ = 0.0f;
    }
    command_.jumpPressed = false;

    float targetSpeed = 0.0f;
    if (wantsMove) {
        if (!locomotion_.grounded) targetSpeed = 4.2f * inputMag;
        else if (crouchHeld) targetSpeed = 1.15f * inputMag;
        else if (sprintHold_ > 0.40f) targetSpeed = 6.6f * std::max(forward, 0.0f);
        else if (command_.sprint) targetSpeed = 4.0f * inputMag;
        else targetSpeed = 1.65f * inputMag;
        targetSpeed *= std::clamp(1.0f - std::max(0.0f, terrain_.forwardPitchRadians) * 0.5f, 0.55f, 1.12f);
    }
    const float accel = locomotion_.grounded ? 10.0f : 3.2f;
    planarSpeed_ += std::clamp(targetSpeed - planarSpeed_, -accel * dt, accel * dt);
    if (planarSpeed_ < 0.0f) planarSpeed_ = 0.0f;

    if (wantsMove) {
        moveDir_ = glm::vec2(strafe, forward);
        const float dirLen = glm::length(moveDir_);
        if (dirLen > 1e-4f) moveDir_ /= dirLen;
    }
    if (planarSpeed_ > 0.02f) {
        const float c = std::cos(headingRadians_);
        const float s = std::sin(headingRadians_);
        const glm::vec2 right(c, -s);
        const glm::vec2 ahead(s, c);
        const glm::vec2 dir = wantsMove ? moveDir_ : glm::vec2(0.0f, 1.0f);
        localPositionXZ_ += (right * dir.x + ahead * dir.y) * planarSpeed_ * dt;
        reprojectOrigin();
    }

    leanRoll_ = glm::mix(leanRoll_, std::clamp(-strafe * planarSpeed_ * 0.04f, -0.22f, 0.22f), std::clamp(dt * 8.0f, 0.0f, 1.0f));
    leanPitch_ = glm::mix(leanPitch_, std::clamp((planarSpeed_ - targetSpeed) * 0.035f, -0.14f, 0.16f), std::clamp(dt * 8.0f, 0.0f, 1.0f));

    if (locomotion_.grounded && landTimer_ <= 0.0f) {
        if (!wantsMove) locomotion_.gait = crouchHeld ? LocomotionGait::Crouch : LocomotionGait::Idle;
        else if (crouchHeld) locomotion_.gait = LocomotionGait::Crouch;
        else if (sprintHold_ > 0.40f && forward > 0.55f) locomotion_.gait = LocomotionGait::Sprint;
        else if (command_.sprint) locomotion_.gait = LocomotionGait::Run;
        else locomotion_.gait = LocomotionGait::Walk;
    }
    locomotion_.crouching = crouchHeld;
    locomotion_.planarSpeed = planarSpeed_;
    locomotion_.verticalSpeed = verticalSpeed_;
    locomotion_.airHeight = airHeight_;
}

void PhysicalCharacter::sampleLocomotionPose(float dt) {
    auto bindPose = [&](std::vector<BoneTransform>& out) {
        out.resize(skeleton_.bones.size());
        for (std::size_t i = 0; i < skeleton_.bones.size(); ++i) out[i] = skeleton_.bones[i].bindLocal;
    };
    auto sampleAt = [&](int index, float time, std::vector<BoneTransform>& out) -> bool {
        if (index < 0 || static_cast<std::size_t>(index) >= clips_.size()) return false;
        clips_[index].samplePose(time, skeleton_, out);
        return true;
    };
    auto blendCardinal = [&](int f, int b, int l, int r, float forward, float strafe, float time, std::vector<BoneTransform>& out) {
        struct Item { int index; float weight; };
        Item items[]{{f, std::max(forward, 0.0f)}, {b, std::max(-forward, 0.0f)}, {r, std::max(strafe, 0.0f)}, {l, std::max(-strafe, 0.0f)}};
        float sum = 0.0f;
        for (auto& item : items) {
            if (item.index < 0) item.weight = 0.0f;
            sum += item.weight;
        }
        if (sum < 1e-4f) {
            if (!sampleAt(loco_.idle, time, out)) bindPose(out);
            return;
        }
        bool started = false;
        float accumulated = 0.0f;
        std::vector<BoneTransform> sampled;
        for (const auto& item : items) {
            if (item.weight <= 0.0f) continue;
            if (!sampleAt(item.index, time, sampled)) continue;
            if (!started) {
                out = sampled;
                started = true;
                accumulated = item.weight;
            } else {
                accumulated += item.weight;
                blendLocalPoses(out, sampled, item.weight / accumulated, out);
            }
        }
        if (!started) bindPose(out);
    };

    const LocomotionGait gait = locomotion_.gait;
    if (blendedGait_ != gait) {
        if (!desiredLocalPose_.empty()) prevLocoPose_ = desiredLocalPose_;
        gaitBlend_ = prevLocoPose_.empty() ? 1.0f : 0.0f;
        blendedGait_ = gait;
    }

    float rate = 1.0f;
    if (gait == LocomotionGait::Walk) rate = std::clamp(planarSpeed_ / 1.55f, 0.35f, 1.8f);
    else if (gait == LocomotionGait::Run) rate = std::clamp(planarSpeed_ / 3.7f, 0.45f, 1.6f);
    else if (gait == LocomotionGait::Sprint) rate = std::clamp(planarSpeed_ / 6.2f, 0.55f, 1.5f);
    else if (gait == LocomotionGait::Crouch && planarSpeed_ > 0.2f) rate = std::clamp(planarSpeed_ / 1.05f, 0.4f, 1.6f);
    if (gait != LocomotionGait::Jump && gait != LocomotionGait::Fall && gait != LocomotionGait::Land) locoTime_ += dt * rate;

    const float forward = moveDir_.y;
    const float strafe = moveDir_.x;
    std::vector<BoneTransform> posed;
    if (gait == LocomotionGait::Jump && loco_.jumpStart >= 0) {
        const float held = std::min(actionTime_, std::max(0.0f, clips_[loco_.jumpStart].duration - 0.02f));
        sampleAt(loco_.jumpStart, held, posed);
    } else if (gait == LocomotionGait::Fall && loco_.jumpFall >= 0) {
        sampleAt(loco_.jumpFall, actionTime_, posed);
    } else if (gait == LocomotionGait::Land && loco_.jumpLand >= 0) {
        const float held = std::min(actionTime_, std::max(0.0f, clips_[loco_.jumpLand].duration - 0.02f));
        sampleAt(loco_.jumpLand, held, posed);
    } else if (gait == LocomotionGait::Crouch) {
        if (planarSpeed_ < 0.18f) {
            if (!sampleAt(loco_.crouchIdle, locoTime_, posed)) blendCardinal(loco_.crouchF, loco_.crouchB, loco_.crouchL, loco_.crouchR, forward, strafe, locoTime_, posed);
        } else blendCardinal(loco_.crouchF, loco_.crouchB, loco_.crouchL, loco_.crouchR, forward, strafe, locoTime_, posed);
    } else if (gait == LocomotionGait::Sprint) {
        if (!sampleAt(loco_.sprintF, locoTime_, posed)) blendCardinal(loco_.runF, loco_.runB, loco_.runL, loco_.runR, 1.0f, 0.0f, locoTime_, posed);
    } else if (gait == LocomotionGait::Run) {
        blendCardinal(loco_.runF, loco_.runB, loco_.runL, loco_.runR, forward, strafe, locoTime_, posed);
    } else if (gait == LocomotionGait::Walk) {
        blendCardinal(loco_.walkF, loco_.walkB, loco_.walkL, loco_.walkR, forward, strafe, locoTime_, posed);
    } else if (!sampleAt(loco_.idle >= 0 ? loco_.idle : activeClip_, locoTime_, posed)) {
        bindPose(posed);
    }

    gaitBlend_ = std::min(1.0f, gaitBlend_ + dt / 0.16f);
    if (gaitBlend_ < 0.999f && prevLocoPose_.size() == posed.size()) blendLocalPoses(prevLocoPose_, posed, gaitBlend_, desiredLocalPose_);
    else desiredLocalPose_ = std::move(posed);
}

void PhysicalCharacter::selectClip(int clipIndex) {
    if (clips_.empty()) return;
    activeClip_ = std::clamp(clipIndex, 0, static_cast<int>(clips_.size()) - 1);
}

std::string_view PhysicalCharacter::activeClipName() const {
    if (activeClip_ >= 0 && static_cast<std::size_t>(activeClip_) < clips_.size()) {
        return clips_[activeClip_].name;
    }
    return "bind_pose";
}

glm::mat3 PhysicalCharacter::localToWorldRotation() const {
    const float c = std::cos(headingRadians_);
    const float s = std::sin(headingRadians_);
    const glm::vec3 east(planetEast_);
    const glm::vec3 up(planetUp_);
    const glm::vec3 north(planetNorth_);
    const glm::vec3 right = east * c - north * s;
    const glm::vec3 forward = east * s + north * c;
    return glm::mat3(right, up, forward);
}

glm::dvec3 PhysicalCharacter::characterWorldPosition() const {
    const glm::mat3 basis = localToWorldRotation();
    const glm::vec3 pelvisLocal = (!finalGlobalPose_.empty() && idxPelvis_ >= 0)
        ? glm::vec3(finalGlobalPose_[idxPelvis_][3])
        : glm::vec3(localPositionXZ_.x, terrain_.groundHeightCenter + bindPelvisHeight_, localPositionXZ_.y);
    return worldOrigin_ + glm::dvec3(basis * glm::vec3(pelvisLocal.x, terrain_.groundHeightCenter, pelvisLocal.z));
}

float PhysicalCharacter::sampleLocalGroundHeight(float localX, float localZ) const {
    if (useSyntheticSlope_) {
        return std::tan(syntheticPitchRad_) * localZ + std::tan(syntheticRollRad_) * localX;
    }
    const glm::mat3 basis = localToWorldRotation();
    const glm::dvec3 offsetWorld = glm::dvec3(basis * glm::vec3(localX, 0.0f, localZ));
    const glm::dvec3 sampleDir = glm::normalize(worldOrigin_ + offsetWorld);
    const glm::dvec3 surfPoint = surfacePosition(sampleDir, planet_);
    return static_cast<float>(glm::dot(surfPoint - worldOrigin_, planetUp_));
}

TerrainSlopeAnalysis PhysicalCharacter::analyzeTerrainSlope(glm::vec3 footLeftLocal, glm::vec3 footRightLocal) const {
    TerrainSlopeAnalysis out{};
    const float cx = localPositionXZ_.x;
    const float cz = localPositionXZ_.y;
    out.groundHeightCenter = sampleLocalGroundHeight(cx, cz);
    out.groundHeightLeftFoot = sampleLocalGroundHeight(footLeftLocal.x, footLeftLocal.z);
    out.groundHeightRightFoot = sampleLocalGroundHeight(footRightLocal.x, footRightLocal.z);

    constexpr float eps = 0.25f;
    const float hxPos = sampleLocalGroundHeight(cx + eps, cz);
    const float hxNeg = sampleLocalGroundHeight(cx - eps, cz);
    const float hzPos = sampleLocalGroundHeight(cx, cz + eps);
    const float hzNeg = sampleLocalGroundHeight(cx, cz - eps);
    const float dhdx = (hxPos - hxNeg) / (2.0f * eps);
    const float dhdz = (hzPos - hzNeg) / (2.0f * eps);

    out.groundNormal = glm::normalize(glm::vec3(-dhdx, 1.0f, -dhdz));
    out.slopeAngleDegrees = glm::degrees(std::acos(std::clamp(out.groundNormal.y, -1.0f, 1.0f)));
    out.forwardPitchRadians = std::atan2(dhdz, 1.0f);
    out.lateralRollRadians = std::atan2(dhdx, 1.0f);
    return out;
}

void PhysicalCharacter::solveTwoBoneIK(glm::vec3 rootPos, glm::vec3 midPos, glm::vec3 endPos,
    glm::vec3 targetPos, glm::vec3 poleVector,
    glm::quat& ioRootGlobalRot, glm::quat& ioMidGlobalRot) {
    const float lenA = glm::length(midPos - rootPos);
    const float lenB = glm::length(endPos - midPos);
    if (lenA < 1e-4f || lenB < 1e-4f) return;

    const float maxReach = (lenA + lenB) * 0.995f;
    const float minReach = std::abs(lenA - lenB) + 0.02f;

    glm::vec3 toTarget = targetPos - rootPos;
    float dist = glm::length(toTarget);
    if (dist < 1e-4f) return;
    if (dist > maxReach) {
        targetPos = rootPos + (toTarget / dist) * maxReach;
        dist = maxReach;
    } else if (dist < minReach) {
        targetPos = rootPos + (toTarget / dist) * minReach;
        dist = minReach;
    }
    toTarget = targetPos - rootPos;
    const glm::vec3 dir = toTarget / dist;

    glm::vec3 ahead(poleVector.x, 0.0f, poleVector.z);
    if (glm::length(ahead) < 1e-4f) ahead = glm::vec3(0.0f, 0.0f, 1.0f);
    else ahead = glm::normalize(ahead);
    const glm::vec3 forward = glm::length(poleVector) > 1e-4f ? glm::normalize(poleVector) : glm::vec3(0.0f, -0.25f, 1.0f);
    const glm::vec3 animOffset = midPos - rootPos;
    const glm::vec3 animPerp = animOffset - dir * glm::dot(animOffset, dir);
    glm::vec3 pole = forward;
    if (glm::dot(animPerp, ahead) > 0.02f) pole = animPerp;

    glm::vec3 bend = pole - dir * glm::dot(pole, dir);
    if (glm::length(bend) < 1e-4f) bend = glm::vec3(0.0f, -1.0f, 0.0f);
    else bend = glm::normalize(bend);
    if (glm::dot(bend, ahead) < 0.0f) bend = -bend;
    if (std::abs(glm::dot(bend, ahead)) < 1e-3f && bend.y > 0.0f) bend = -bend;

    const float cosHip = std::clamp((lenA * lenA + dist * dist - lenB * lenB) / (2.0f * lenA * dist), -1.0f, 1.0f);
    const float sinHip = std::sqrt(std::max(0.0f, 1.0f - cosHip * cosHip));
    const glm::vec3 newMid = rootPos + dir * (lenA * cosHip) + bend * (lenA * sinHip);
    const glm::vec3 newThigh = newMid - rootPos;
    const glm::vec3 newShin = targetPos - newMid;

    auto rotateFromTo = [](glm::vec3 from, glm::vec3 to) {
        const float fromLen = glm::length(from);
        const float toLen = glm::length(to);
        if (fromLen < 1e-5f || toLen < 1e-5f) return glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
        from /= fromLen;
        to /= toLen;
        const float cosine = std::clamp(glm::dot(from, to), -1.0f, 1.0f);
        if (cosine > 0.9999f) return glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
        if (cosine < -0.9999f) {
            glm::vec3 axis = glm::cross(from, glm::vec3(1.0f, 0.0f, 0.0f));
            if (glm::length(axis) < 1e-4f) axis = glm::cross(from, glm::vec3(0.0f, 1.0f, 0.0f));
            return glm::angleAxis(3.14159265f, glm::normalize(axis));
        }
        return glm::angleAxis(std::acos(cosine), glm::normalize(glm::cross(from, to)));
    };

    ioRootGlobalRot = glm::normalize(rotateFromTo(midPos - rootPos, newThigh) * ioRootGlobalRot);
    ioMidGlobalRot = glm::normalize(rotateFromTo(endPos - midPos, newShin) * ioMidGlobalRot);
}

void PhysicalCharacter::generateDesiredPose(float dt) {
    if (playable_) {
        sampleLocomotionPose(dt);
    } else if (activeClip_ >= 0 && static_cast<std::size_t>(activeClip_) < clips_.size()) {
        const float slopeSpeedScale = std::clamp(1.0f - std::abs(terrain_.forwardPitchRadians) * 0.35f, 0.65f, 1.15f);
        animTime_ += dt * slopeSpeedScale;
        clips_[activeClip_].samplePose(animTime_, skeleton_, desiredLocalPose_);
    } else {
        desiredLocalPose_.resize(skeleton_.bones.size());
        for (std::size_t i = 0; i < skeleton_.bones.size(); ++i) {
            desiredLocalPose_[i] = skeleton_.bones[i].bindLocal;
        }
    }

    evaluateGlobalPose(skeleton_, desiredLocalPose_, desiredGlobalPose_);

    if (playable_ && idxPelvis_ >= 0 && static_cast<std::size_t>(idxPelvis_) < desiredGlobalPose_.size()) {
        const float lockX = desiredGlobalPose_[idxPelvis_][3].x;
        const float lockZ = desiredGlobalPose_[idxPelvis_][3].z;
        for (auto& bone : desiredGlobalPose_) {
            bone[3].x -= lockX;
            bone[3].z -= lockZ;
        }
    }

    const glm::vec3 animFootL = (idxFootL_ >= 0) ? glm::vec3(desiredGlobalPose_[idxFootL_][3]) : glm::vec3(-0.12f, bindFootHeightL_, 0.0f);
    const glm::vec3 animFootR = (idxFootR_ >= 0) ? glm::vec3(desiredGlobalPose_[idxFootR_][3]) : glm::vec3(0.12f, bindFootHeightR_, 0.0f);
    terrain_ = analyzeTerrainSlope(animFootL, animFootR);

    const float strideScale = std::clamp(1.0f - std::abs(terrain_.forwardPitchRadians) * 0.45f, 0.68f, 1.05f);
    float footLiftL = std::max(0.0f, animFootL.y - bindFootHeightL_);
    float footLiftR = std::max(0.0f, animFootR.y - bindFootHeightR_);

    const float targetFootX_L = animFootL.x;
    const float targetFootZ_L = animFootL.z * strideScale;
    const float targetFootX_R = animFootR.x;
    const float targetFootZ_R = animFootR.z * strideScale;

    const float groundL = sampleLocalGroundHeight(targetFootX_L, targetFootZ_L);
    const float groundR = sampleLocalGroundHeight(targetFootX_R, targetFootZ_R);

    if (playable_ && idxFootL_ >= 0 && idxFootR_ >= 0) {
        const float supportY = std::min(animFootL.y, animFootR.y);
        footLiftL = std::max(0.0f, animFootL.y - supportY);
        footLiftR = std::max(0.0f, animFootR.y - supportY);
        if (airHeight_ > 0.0f) {
            const float bindSupport = animFootL.y <= animFootR.y ? bindFootHeightL_ : bindFootHeightR_;
            const float plantShift = terrain_.groundHeightCenter + bindSupport + airHeight_ - supportY;
            for (auto& bone : desiredGlobalPose_) bone[3].y += plantShift;
        }
    }

    const float clearanceUphillL = (terrain_.forwardPitchRadians > 0.05f && footLiftL > 0.015f)
        ? std::sin(terrain_.forwardPitchRadians) * 0.08f : 0.0f;
    const float clearanceUphillR = (terrain_.forwardPitchRadians > 0.05f && footLiftR > 0.015f)
        ? std::sin(terrain_.forwardPitchRadians) * 0.08f : 0.0f;

    const glm::vec3 ikTargetFootL(targetFootX_L, groundL + bindFootHeightL_ + footLiftL + clearanceUphillL, targetFootZ_L);
    const glm::vec3 ikTargetFootR(targetFootX_R, groundR + bindFootHeightR_ + footLiftR + clearanceUphillR, targetFootZ_R);

    const float footDeltaL = groundL;
    const float footDeltaR = groundR;
    const float lowestFootOffset = std::min(footDeltaL, footDeltaR);
    const float slopeKneel = -std::abs(terrain_.forwardPitchRadians) * 0.06f;
    const float targetPelvisDrop = lowestFootOffset + slopeKneel;
    const bool airbornePose = playable_ && airHeight_ > 0.05f;
    balance_.pelvisDrop = glm::mix(balance_.pelvisDrop, airbornePose ? 0.0f : targetPelvisDrop, std::clamp(dt * 14.0f, 0.0f, 1.0f));

    if (!playable_ && !airbornePose && idxPelvis_ >= 0) {
        const glm::vec3 pelvisShift(0.0f, balance_.pelvisDrop, -std::sin(terrain_.forwardPitchRadians) * 0.04f);
        for (std::size_t i = 0; i < desiredGlobalPose_.size(); ++i) {
            if (static_cast<int>(i) == idxRoot_) continue;
            desiredGlobalPose_[i][3] += glm::vec4(pelvisShift, 0.0f);
        }
    }

    const float slopeLeanPitch = terrain_.forwardPitchRadians * 0.55f;
    const float slopeLeanRoll = -terrain_.lateralRollRadians * 0.35f;
    const float turnPitch = playable_ ? leanPitch_ * 0.35f : 0.0f;
    const float turnRoll = playable_ ? leanRoll_ * 0.35f : 0.0f;

    balance_.spinePitchCorrection = glm::mix(balance_.spinePitchCorrection, slopeLeanPitch + turnPitch, std::clamp(dt * 8.0f, 0.0f, 1.0f));
    balance_.spineRollCorrection = glm::mix(balance_.spineRollCorrection, slopeLeanRoll + turnRoll, std::clamp(dt * 8.0f, 0.0f, 1.0f));

    const int spinePivotIdx = idxSpine01_ >= 0 ? idxSpine01_ : idxPelvis_;
    if (spinePivotIdx >= 0) {
        const glm::vec3 pivot = glm::vec3(desiredGlobalPose_[spinePivotIdx][3]);
        const glm::quat leanQuat = glm::angleAxis(balance_.spinePitchCorrection, glm::vec3(1.0f, 0.0f, 0.0f))
                                 * glm::angleAxis(balance_.spineRollCorrection, glm::vec3(0.0f, 0.0f, 1.0f));
        const glm::mat4 leanMat = glm::translate(glm::mat4(1.0f), pivot)
                                * glm::mat4_cast(leanQuat)
                                * glm::translate(glm::mat4(1.0f), -pivot);

        auto isUpperBody = [&](int boneIdx) -> bool {
            int cur = boneIdx;
            while (cur >= 0) {
                if (cur == spinePivotIdx) return true;
                cur = skeleton_.bones[cur].parent;
            }
            return false;
        };
        for (std::size_t i = 0; i < desiredGlobalPose_.size(); ++i) {
            if (isUpperBody(static_cast<int>(i))) {
                desiredGlobalPose_[i] = leanMat * desiredGlobalPose_[i];
            }
        }
    }

    auto applyLegIK = [&](int thighIdx, int calfIdx, int footIdx, const glm::vec3& targetFootPos) {
        if (thighIdx < 0 || calfIdx < 0 || footIdx < 0) return;
        const glm::vec3 hipPos = glm::vec3(desiredGlobalPose_[thighIdx][3]);
        const glm::vec3 kneePos = glm::vec3(desiredGlobalPose_[calfIdx][3]);
        const glm::vec3 anklePos = glm::vec3(desiredGlobalPose_[footIdx][3]);

        glm::quat thighRot = quatFromMat4(desiredGlobalPose_[thighIdx]);
        glm::quat calfRot = quatFromMat4(desiredGlobalPose_[calfIdx]);
        const glm::quat origThighRot = thighRot;
        const glm::quat origCalfRot = calfRot;
        const glm::quat origFootRot = quatFromMat4(desiredGlobalPose_[footIdx]);

        solveTwoBoneIK(hipPos, kneePos, anklePos, targetFootPos, glm::vec3(0.0f, -0.25f, 1.0f), thighRot, calfRot);

        const glm::quat deltaThigh = thighRot * glm::conjugate(origThighRot);
        const glm::vec3 newKneePos = hipPos + deltaThigh * (kneePos - hipPos);
        const glm::quat deltaCalf = calfRot * glm::conjugate(origCalfRot);
        const glm::vec3 newAnklePos = newKneePos + deltaCalf * (anklePos - kneePos);

        const glm::vec3 upAxis(0.0f, 1.0f, 0.0f);
        const glm::vec3 alignedNormal = glm::normalize(glm::mix(upAxis, terrain_.groundNormal, 0.75f));
        glm::vec3 AlignCross = glm::cross(upAxis, alignedNormal);
        glm::quat slopeAlignQuat(1.0f, 0.0f, 0.0f, 0.0f);
        if (glm::length(AlignCross) > 1e-4f) {
            const float angle = std::acos(glm::clamp(glm::dot(upAxis, alignedNormal), -1.0f, 1.0f));
            slopeAlignQuat = glm::angleAxis(angle, glm::normalize(AlignCross));
        }
        const glm::quat newFootRot = glm::normalize(slopeAlignQuat * origFootRot);

        desiredGlobalPose_[thighIdx] = makeMat4(hipPos, thighRot);
        desiredGlobalPose_[calfIdx] = makeMat4(newKneePos, calfRot);
        desiredGlobalPose_[footIdx] = makeMat4(newAnklePos, newFootRot);

        for (std::size_t i = 0; i < desiredGlobalPose_.size(); ++i) {
            if (skeleton_.bones[i].parent == footIdx) {
                const glm::mat4 localChild = skeleton_.bones[i].bindLocal.toMatrix();
                desiredGlobalPose_[i] = desiredGlobalPose_[footIdx] * localChild;
            }
        }
    };

    if (!airbornePose) {
        applyLegIK(idxThighL_, idxCalfL_, idxFootL_, ikTargetFootL);
        applyLegIK(idxThighR_, idxCalfR_, idxFootR_, ikTargetFootR);
    }

    for (std::size_t i = 0; i < skeleton_.bones.size(); ++i) {
        const int p = skeleton_.bones[i].parent;
        if (p == idxThighL_ && static_cast<int>(i) != idxCalfL_) {
            desiredGlobalPose_[i] = desiredGlobalPose_[idxThighL_] * skeleton_.bones[i].bindLocal.toMatrix();
        } else if (p == idxCalfL_ && static_cast<int>(i) != idxFootL_) {
            desiredGlobalPose_[i] = desiredGlobalPose_[idxCalfL_] * skeleton_.bones[i].bindLocal.toMatrix();
        } else if (p == idxThighR_ && static_cast<int>(i) != idxCalfR_) {
            desiredGlobalPose_[i] = desiredGlobalPose_[idxThighR_] * skeleton_.bones[i].bindLocal.toMatrix();
        } else if (p == idxCalfR_ && static_cast<int>(i) != idxFootR_) {
            desiredGlobalPose_[i] = desiredGlobalPose_[idxCalfR_] * skeleton_.bones[i].bindLocal.toMatrix();
        }
    }
}

void PhysicalCharacter::resetPose() {
    animTime_ = 0.0f;
    balance_ = {};
    contacts_ = {};
    generateDesiredPose(0.0f);
    finalGlobalPose_ = desiredGlobalPose_;

    if (!impl_ || !impl_->ragdoll) return;

    JPH::BodyInterface& bi = impl_->physicsSystem.GetBodyInterface();
    const glm::quat slopeQuat = glm::angleAxis(terrain_.forwardPitchRadians, glm::vec3(1.0f, 0.0f, 0.0f))
                              * glm::angleAxis(-terrain_.lateralRollRadians, glm::vec3(0.0f, 0.0f, 1.0f));
    const glm::vec3 floorNormal = glm::normalize(terrain_.groundNormal);
    const glm::vec3 floorCenter = glm::vec3(0.0f, terrain_.groundHeightCenter, 0.0f) - floorNormal * 1.0f;
    bi.SetPositionAndRotation(impl_->floorBodyId, toJph(floorCenter), toJph(slopeQuat), JPH::EActivation::DontActivate);

    for (std::size_t p = 0; p < impl_->parts.size(); ++p) {
        const auto& pm = impl_->parts[p];
        glm::mat4 partWorld = pm.bindWorld;
        if (pm.skelBoneIndex >= 0 && static_cast<std::size_t>(pm.skelBoneIndex) < desiredGlobalPose_.size()) {
            partWorld = desiredGlobalPose_[pm.skelBoneIndex];
        }
        impl_->targetPose.GetJointMatrix(static_cast<int>(p)) = toJphMat44(partWorld);
    }
    impl_->targetPose.SetRootOffset(JPH::RVec3::sZero());
    impl_->targetPose.CalculateJointStates();
    impl_->prevTargetPose = impl_->targetPose;
    impl_->hasPrevPose = true;

    impl_->ragdoll->SetPose(impl_->targetPose);
    impl_->ragdoll->SetLinearAndAngularVelocity(JPH::Vec3::sZero(), JPH::Vec3::sZero());
    impl_->ragdoll->ResetWarmStart();
    impl_->ragdoll->Activate();
}

void PhysicalCharacter::applyPushImpulse(glm::vec3 localImpulse) {
    if (!impl_ || !impl_->ragdoll) return;
    JPH::BodyInterface& bi = impl_->physicsSystem.GetBodyInterface();
    for (std::size_t p = 0; p < impl_->parts.size(); ++p) {
        float weight = (p <= 2) ? 0.30f : 0.05f;
        bi.AddImpulse(impl_->ragdoll->GetBodyID(static_cast<int>(p)), toJph(localImpulse * weight));
    }
    impl_->ragdoll->Activate();
}

void PhysicalCharacter::update(double deltaSeconds) {
    if (deltaSeconds <= 0.0 || !std::isfinite(deltaSeconds)) return;
    accumulator_ = std::min(accumulator_ + deltaSeconds, 0.1);
    while (accumulator_ >= kFixedStepSeconds) {
        stepFixed(kFixedStepSeconds);
        accumulator_ -= kFixedStepSeconds;
    }
}

void PhysicalCharacter::stepFixed(float dt) {
    if (dt <= 0.0f || !impl_ || !impl_->ragdoll) return;

    integrateLocomotion(dt);
    generateDesiredPose(dt);

    JPH::BodyInterface& bi = impl_->physicsSystem.GetBodyInterface();
    const glm::quat slopeQuat = glm::angleAxis(terrain_.forwardPitchRadians, glm::vec3(1.0f, 0.0f, 0.0f))
                              * glm::angleAxis(-terrain_.lateralRollRadians, glm::vec3(0.0f, 0.0f, 1.0f));
    const glm::vec3 floorNormal = glm::normalize(terrain_.groundNormal);
    const glm::vec3 floorCenter = glm::vec3(0.0f, terrain_.groundHeightCenter, 0.0f) - floorNormal * 1.0f;
    bi.SetPositionAndRotation(impl_->floorBodyId, toJph(floorCenter), toJph(slopeQuat), JPH::EActivation::DontActivate);

    const glm::mat4 rootDesiredMat = (idxPelvis_ >= 0 && static_cast<std::size_t>(idxPelvis_) < desiredGlobalPose_.size())
        ? desiredGlobalPose_[idxPelvis_]
        : impl_->parts[0].bindWorld;
    const glm::vec3 rootDesiredPos = glm::vec3(rootDesiredMat[3]);
    const glm::quat rootDesiredRot = quatFromMat4(rootDesiredMat);
    const glm::vec3 anchoredRoot(0.0f, rootDesiredPos.y, 0.0f);

    for (std::size_t p = 0; p < impl_->parts.size(); ++p) {
        const auto& pm = impl_->parts[p];
        glm::mat4 partWorld = pm.bindWorld;
        if (pm.skelBoneIndex >= 0 && static_cast<std::size_t>(pm.skelBoneIndex) < desiredGlobalPose_.size()) {
            partWorld = desiredGlobalPose_[pm.skelBoneIndex];
        }
        partWorld[3] -= glm::vec4(rootDesiredPos, 0.0f);
        impl_->targetPose.GetJointMatrix(static_cast<int>(p)) = toJphMat44(partWorld);
    }
    impl_->targetPose.SetRootOffset(JPH::RVec3(anchoredRoot.x, anchoredRoot.y, anchoredRoot.z));
    impl_->targetPose.CalculateJointStates();

    if (!impl_->hasPrevPose) {
        impl_->prevTargetPose = impl_->targetPose;
        impl_->hasPrevPose = true;
    }

    if (activeMotors_) {
        const JPH::BodyID pelvisBodyId = impl_->ragdoll->GetBodyID(0);
        glm::vec3 curPelvisPos = toGlm(JPH::Vec3(bi.GetPosition(pelvisBodyId)));
        glm::quat curPelvisRot = toGlm(bi.GetRotation(pelvisBodyId));
        glm::vec3 curPelvisLinVel = toGlm(bi.GetLinearVelocity(pelvisBodyId));
        glm::vec3 curPelvisAngVel = toGlm(bi.GetAngularVelocity(pelvisBodyId));
        const glm::vec3 pelvisUp = curPelvisRot * glm::vec3(0.0f, 1.0f, 0.0f);
        float upright = glm::dot(pelvisUp, glm::vec3(0.0f, 1.0f, 0.0f));
        if (upright < 0.35f && airHeight_ < 0.2f) {
            impl_->ragdoll->SetPose(impl_->targetPose);
            impl_->ragdoll->SetLinearAndAngularVelocity(JPH::Vec3::sZero(), JPH::Vec3::sZero());
            impl_->ragdoll->ResetWarmStart();
            impl_->prevTargetPose = impl_->targetPose;
            curPelvisPos = anchoredRoot;
            curPelvisRot = rootDesiredRot;
            curPelvisLinVel = glm::vec3(0.0f);
            curPelvisAngVel = glm::vec3(0.0f);
            upright = 1.0f;
        }

        impl_->ragdoll->DriveToPoseUsingMotors(impl_->prevTargetPose, impl_->targetPose, dt);

        const glm::vec3 posError = anchoredRoot - curPelvisPos;
        const float pelvisMass = 14.0f;
        const glm::vec3 stiffness(6400.0f, 4200.0f, 6400.0f);
        const glm::vec3 damping(980.0f, 620.0f, 980.0f);
        glm::vec3 balanceForce = posError * stiffness - curPelvisLinVel * damping;
        const float support = glm::clamp((upright - 0.2f) / 0.8f, 0.0f, 1.0f)
            * (1.0f - glm::smoothstep(0.1f, 0.45f, glm::length(posError)));
        float bodyMass = 0.0f;
        for (const auto& part : impl_->parts) bodyMass += part.massKg;
        balanceForce.y += bodyMass * static_cast<float>(planet_.surfaceGravity) * support;
        balanceForce.y += pelvisMass * static_cast<float>(planet_.surfaceGravity) * (1.0f - support);
        bi.AddForce(pelvisBodyId, toJph(balanceForce));

        glm::quat rotErr = rootDesiredRot * glm::conjugate(curPelvisRot);
        if (rotErr.w < 0.0f) rotErr = -rotErr;
        const glm::vec3 rotAxis(rotErr.x, rotErr.y, rotErr.z);
        const float sinHalf = glm::length(rotAxis);
        glm::vec3 torque(0.0f);
        if (sinHalf > 1e-5f) {
            const float angle = 2.0f * std::atan2(sinHalf, rotErr.w);
            torque = (rotAxis / sinHalf) * (angle * 1400.0f);
        }
        torque -= curPelvisAngVel * 190.0f;
        bi.AddTorque(pelvisBodyId, toJph(torque));
    } else {
        for (std::size_t c = 0; c < impl_->ragdoll->GetConstraintCount(); ++c) {
            auto* constraint = impl_->ragdoll->GetConstraint(static_cast<int>(c));
            if (constraint->GetSubType() == JPH::EConstraintSubType::SwingTwist) {
                auto* st = static_cast<JPH::SwingTwistConstraint*>(constraint);
                st->SetSwingMotorState(JPH::EMotorState::Off);
                st->SetTwistMotorState(JPH::EMotorState::Off);
            }
        }
    }

    impl_->prevTargetPose = impl_->targetPose;
    impl_->physicsSystem.Update(dt, 2, &impl_->tempAllocator, &impl_->jobSystem);
    ++stepCount_;

    impl_->ragdoll->GetPose(impl_->actualPose);
    const glm::vec3 actualRootOffset = toGlm(JPH::Vec3(impl_->actualPose.GetRootOffset()));

    glm::vec3 comSum(0.0f);
    glm::vec3 comVelSum(0.0f);
    float totalMass = 0.0f;
    float errSum = 0.0f;

    std::vector<glm::mat4> actualPartWorld(impl_->parts.size(), glm::mat4(1.0f));
    for (std::size_t p = 0; p < impl_->parts.size(); ++p) {
        glm::mat4 m = toGlmMat4(impl_->actualPose.GetJointMatrix(static_cast<int>(p)));
        m[3] += glm::vec4(actualRootOffset, 0.0f);
        actualPartWorld[p] = m;

        const JPH::BodyID bid = impl_->ragdoll->GetBodyID(static_cast<int>(p));
        const glm::vec3 bPos = toGlm(JPH::Vec3(bi.GetCenterOfMassPosition(bid)));
        const glm::vec3 bVel = toGlm(bi.GetLinearVelocity(bid));
        const float mass = impl_->parts[p].massKg;
        comSum += bPos * mass;
        comVelSum += bVel * mass;
        totalMass += mass;

        const glm::mat4 desM = toGlmMat4(impl_->targetPose.GetJointMatrix(static_cast<int>(p)));
        const glm::vec3 desPos = glm::vec3(desM[3]) + anchoredRoot;
        errSum += glm::length(glm::vec3(m[3]) - desPos);
    }

    avgTrackingError_ = errSum / static_cast<float>(std::max<std::size_t>(1, impl_->parts.size()));
    balance_.centerOfMass = totalMass > 0.0f ? (comSum / totalMass) : rootDesiredPos;
    balance_.centerOfMassVelocity = totalMass > 0.0f ? (comVelSum / totalMass) : glm::vec3(0.0f);

    const glm::vec3 footPosL = glm::vec3(actualPartWorld[10][3]);
    const glm::vec3 footPosR = glm::vec3(actualPartWorld[13][3]);
    const float gL = sampleLocalGroundHeight(footPosL.x, footPosL.z);
    const float gR = sampleLocalGroundHeight(footPosR.x, footPosR.z);

    contacts_.leftContactPoint = {footPosL.x, gL, footPosL.z};
    contacts_.rightContactPoint = {footPosR.x, gR, footPosR.z};
    contacts_.leftGrounded = (footPosL.y - gL) <= (bindFootHeightL_ + 0.06f);
    contacts_.rightGrounded = (footPosR.y - gR) <= (bindFootHeightR_ + 0.06f);
    contacts_.leftFootForce = contacts_.leftGrounded ? (totalMass * 9.81f * 0.5f) : 0.0f;
    contacts_.rightFootForce = contacts_.rightGrounded ? (totalMass * 9.81f * 0.5f) : 0.0f;

    if (contacts_.leftGrounded && contacts_.rightGrounded) {
        balance_.supportCenter = 0.5f * (contacts_.leftContactPoint + contacts_.rightContactPoint);
    } else if (contacts_.leftGrounded) {
        balance_.supportCenter = contacts_.leftContactPoint;
    } else if (contacts_.rightGrounded) {
        balance_.supportCenter = contacts_.rightContactPoint;
    } else {
        balance_.supportCenter = 0.5f * (contacts_.leftContactPoint + contacts_.rightContactPoint);
    }
    balance_.comSupportOffset = {
        balance_.centerOfMass.x - balance_.supportCenter.x,
        balance_.centerOfMass.z - balance_.supportCenter.z
    };
    balance_.balanced = glm::length(balance_.comSupportOffset) < 0.35f;

    finalGlobalPose_ = desiredGlobalPose_;
    std::vector<int> boneToPart(skeleton_.bones.size(), -1);
    for (std::size_t p = 0; p < impl_->parts.size(); ++p) {
        const int b = impl_->parts[p].skelBoneIndex;
        if (b >= 0 && static_cast<std::size_t>(b) < boneToPart.size()) {
            boneToPart[b] = static_cast<int>(p);
        }
    }

    std::vector<glm::mat4> desiredLocalFromGlobal(skeleton_.bones.size(), glm::mat4(1.0f));
    for (std::size_t b = 0; b < skeleton_.bones.size(); ++b) {
        const int parent = skeleton_.bones[b].parent;
        if (parent >= 0) {
            desiredLocalFromGlobal[b] = glm::inverse(desiredGlobalPose_[parent]) * desiredGlobalPose_[b];
        } else {
            desiredLocalFromGlobal[b] = desiredGlobalPose_[b];
        }
    }

    for (std::size_t b = 0; b < skeleton_.bones.size(); ++b) {
        const int partIdx = boneToPart[b];
        if (partIdx >= 0) {
            const glm::mat4& actualBone = actualPartWorld[partIdx];
            const glm::mat4& desiredBone = desiredGlobalPose_[b];
            if (playable_ && activeMotors_) {
                const glm::vec3 desiredPos = glm::vec3(desiredBone[3]);
                const glm::vec3 actualPos = glm::vec3(actualBone[3]);
                glm::vec3 delta = actualPos - desiredPos;
                delta.x = std::clamp(delta.x, -0.035f, 0.035f);
                delta.z = std::clamp(delta.z, -0.035f, 0.035f);
                delta.y = std::clamp(delta.y, -0.08f, 0.025f);
                const glm::quat shownRot = glm::normalize(glm::slerp(quatFromMat4(desiredBone), quatFromMat4(actualBone), 0.18f));
                finalGlobalPose_[b] = makeMat4(desiredPos + delta, shownRot);
            } else {
                finalGlobalPose_[b] = actualBone;
            }
        } else {
            const int parent = skeleton_.bones[b].parent;
            if (parent >= 0 && parent < static_cast<int>(b)) {
                finalGlobalPose_[b] = finalGlobalPose_[parent] * desiredLocalFromGlobal[b];
            } else {
                finalGlobalPose_[b] = desiredLocalFromGlobal[b];
            }
        }
    }
}

std::vector<PhysicalLimbDebug> PhysicalCharacter::limbStates() const {
    std::vector<PhysicalLimbDebug> out;
    if (!impl_ || !impl_->ragdoll) return out;
    out.reserve(impl_->parts.size());
    const JPH::BodyInterface& bi = impl_->physicsSystem.GetBodyInterface();
    for (std::size_t p = 0; p < impl_->parts.size(); ++p) {
        const auto& pm = impl_->parts[p];
        const JPH::BodyID bid = impl_->ragdoll->GetBodyID(static_cast<int>(p));
        PhysicalLimbDebug d{};
        d.name = pm.name;
        d.skeletonBoneIndex = pm.skelBoneIndex;
        d.worldPosition = toGlm(JPH::Vec3(bi.GetPosition(bid)));
        d.worldRotation = toGlm(bi.GetRotation(bid));
        d.halfHeight = pm.halfHeight;
        d.radius = pm.radius;
        out.push_back(d);
    }
    return out;
}

void PhysicalCharacter::buildSkinningMatrices(const CharacterSkeleton& targetSkeleton, std::vector<glm::mat4>& outPalette) const {
    if (targetSkeleton.bones.size() == skeleton_.bones.size()) {
        computeSkinningPalette(skeleton_, finalGlobalPose_, outPalette);
        return;
    }
    std::vector<glm::mat4> retargetedGlobal;
    retargetPose(skeleton_, finalGlobalPose_, targetSkeleton, retargetedGlobal);
    computeSkinningPalette(targetSkeleton, retargetedGlobal, outPalette);
}

}
