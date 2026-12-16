#include "world/CharacterAssets.h"
#include <ofbx.h>
#include <glm/gtc/matrix_inverse.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <fstream>
#include <limits>
#include <memory>
#include <stdexcept>
#include <unordered_map>

namespace fits {
namespace {

struct OfbxSceneDeleter {
    void operator()(ofbx::IScene* scene) const noexcept {
        if (scene) scene->destroy();
    }
};
using OfbxScenePtr = std::unique_ptr<ofbx::IScene, OfbxSceneDeleter>;

OfbxScenePtr openFbxFile(const std::filesystem::path& path, ofbx::LoadFlags flags) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) throw std::runtime_error("FBX file not found: " + path.string());
    const auto size = file.tellg();
    if (size <= 0) throw std::runtime_error("FBX file is empty: " + path.string());
    std::vector<ofbx::u8> buffer(static_cast<std::size_t>(size));
    file.seekg(0);
    if (!file.read(reinterpret_cast<char*>(buffer.data()), size))
        throw std::runtime_error("Failed to read FBX file: " + path.string());
    ofbx::IScene* raw = ofbx::load(buffer.data(), buffer.size(), static_cast<ofbx::u16>(flags));
    if (!raw) {
        const char* err = ofbx::getError();
        throw std::runtime_error("OpenFBX failed on " + path.string() + ": " + (err ? err : "unknown error"));
    }
    return OfbxScenePtr(raw);
}

glm::mat4 toGlmMat4(const ofbx::DMatrix& m) {
    glm::mat4 result(1.0f);
    for (int col = 0; col < 4; ++col) {
        for (int row = 0; row < 4; ++row) {
            result[col][row] = static_cast<float>(m.m[col * 4 + row]);
        }
    }
    return result;
}

glm::vec3 toGlmVec3(const ofbx::Vec3& v) {
    return {static_cast<float>(v.x), static_cast<float>(v.y), static_cast<float>(v.z)};
}

std::string normalizeBoneName(std::string_view raw) {
    if (const auto colon = raw.rfind(':'); colon != std::string_view::npos) {
        raw = raw.substr(colon + 1);
    }
    std::string out;
    out.reserve(raw.size());
    for (char c : raw) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    return out;
}

BoneTransform decomposeTransform(const glm::mat4& m) {
    BoneTransform result{};
    result.translation = glm::vec3(m[3]);
    glm::vec3 col0(m[0]);
    glm::vec3 col1(m[1]);
    glm::vec3 col2(m[2]);
    const float sx = glm::length(col0);
    const float sy = glm::length(col1);
    const float sz = glm::length(col2);
    result.scale = {sx > 1e-6f ? sx : 1.0f, sy > 1e-6f ? sy : 1.0f, sz > 1e-6f ? sz : 1.0f};
    glm::mat3 rotMat(1.0f);
    if (sx > 1e-6f) rotMat[0] = col0 / sx;
    if (sy > 1e-6f) rotMat[1] = col1 / sy;
    if (sz > 1e-6f) rotMat[2] = col2 / sz;
    if (glm::determinant(rotMat) < 0.0f) {
        result.scale.x = -result.scale.x;
        rotMat[0] = -rotMat[0];
    }
    result.rotation = glm::normalize(glm::quat_cast(rotMat));
    return result;
}

glm::mat4 buildBasisConversion(const ofbx::GlobalSettings* settings) {
    float unitScale = 0.01f;
    if (settings && settings->UnitScaleFactor > 0.0f && std::isfinite(settings->UnitScaleFactor)) {
        unitScale = settings->UnitScaleFactor * 0.01f;
    }
    glm::mat4 scaleMat = glm::scale(glm::mat4(1.0f), glm::vec3(unitScale));
    if (settings && settings->UpAxis == ofbx::UpVector_AxisZ) {
        glm::mat4 zUpToYUp(1.0f);
        zUpToYUp[0] = glm::vec4(1.0f, 0.0f, 0.0f, 0.0f);
        zUpToYUp[1] = glm::vec4(0.0f, 0.0f, -1.0f, 0.0f);
        zUpToYUp[2] = glm::vec4(0.0f, 1.0f, 0.0f, 0.0f);
        zUpToYUp[3] = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
        return zUpToYUp * scaleMat;
    }
    return scaleMat;
}

}

glm::mat4 BoneTransform::toMatrix() const {
    glm::mat4 m = glm::mat4_cast(rotation);
    m[0] *= scale.x;
    m[1] *= scale.y;
    m[2] *= scale.z;
    m[3] = glm::vec4(translation, 1.0f);
    return m;
}

int CharacterSkeleton::findBone(std::string_view name) const {
    const std::string target = normalizeBoneName(name);
    for (std::size_t i = 0; i < bones.size(); ++i) {
        if (normalizeBoneName(bones[i].name) == target) return static_cast<int>(i);
    }
    return -1;
}

void CharacterAnimationClip::samplePose(float timeSeconds, const CharacterSkeleton& skeleton, std::vector<BoneTransform>& outLocalPose) const {
    outLocalPose.resize(skeleton.bones.size());
    for (std::size_t i = 0; i < skeleton.bones.size(); ++i) {
        outLocalPose[i] = skeleton.bones[i].bindLocal;
    }
    if (tracks.empty() || duration <= 1e-5f) return;

    float wrapped = std::fmod(timeSeconds, duration);
    if (wrapped < 0.0f) wrapped += duration;
    const float frameFloat = wrapped * sampleRate;

    for (const auto& track : tracks) {
        if (track.boneIndex < 0 || static_cast<std::size_t>(track.boneIndex) >= outLocalPose.size() || track.samples.empty()) continue;
        if (track.samples.size() == 1) {
            outLocalPose[track.boneIndex] = track.samples.front();
            continue;
        }
        const int maxIdx = static_cast<int>(track.samples.size()) - 1;
        const int idx0 = std::clamp(static_cast<int>(std::floor(frameFloat)), 0, maxIdx);
        const int idx1 = std::min(idx0 + 1, maxIdx);
        const float alpha = std::clamp(frameFloat - static_cast<float>(idx0), 0.0f, 1.0f);
        const auto& s0 = track.samples[idx0];
        const auto& s1 = track.samples[idx1];

        BoneTransform blended{};
        blended.translation = glm::mix(s0.translation, s1.translation, alpha);
        blended.rotation = glm::normalize(glm::slerp(s0.rotation, s1.rotation, alpha));
        blended.scale = glm::mix(s0.scale, s1.scale, alpha);
        outLocalPose[track.boneIndex] = blended;
    }
}

void blendLocalPoses(const std::vector<BoneTransform>& poseA, const std::vector<BoneTransform>& poseB,
    float alpha, std::vector<BoneTransform>& outPose) {
    const float t = std::clamp(alpha, 0.0f, 1.0f);
    const std::size_t count = std::min(poseA.size(), poseB.size());
    outPose.resize(count);
    for (std::size_t i = 0; i < count; ++i) {
        outPose[i].translation = glm::mix(poseA[i].translation, poseB[i].translation, t);
        outPose[i].rotation = glm::normalize(glm::slerp(poseA[i].rotation, poseB[i].rotation, t));
        outPose[i].scale = glm::mix(poseA[i].scale, poseB[i].scale, t);
    }
}

void evaluateGlobalPose(const CharacterSkeleton& skeleton, const std::vector<BoneTransform>& localPose, std::vector<glm::mat4>& outGlobalPose) {
    const std::size_t count = skeleton.bones.size();
    outGlobalPose.resize(count, glm::mat4(1.0f));
    for (std::size_t i = 0; i < count; ++i) {
        const glm::mat4 local = (i < localPose.size()) ? localPose[i].toMatrix() : skeleton.bones[i].bindLocal.toMatrix();
        const int parent = skeleton.bones[i].parent;
        if (parent >= 0 && static_cast<std::size_t>(parent) < i) {
            outGlobalPose[i] = outGlobalPose[parent] * local;
        } else {
            outGlobalPose[i] = local;
        }
    }
}

void computeSkinningPalette(const CharacterSkeleton& skeleton, const std::vector<glm::mat4>& globalPose, std::vector<glm::mat4>& outSkinMatrices) {
    const std::size_t count = std::min(skeleton.bones.size(), kMaxCharacterBones);
    outSkinMatrices.resize(count, glm::mat4(1.0f));
    for (std::size_t i = 0; i < count; ++i) {
        const glm::mat4 global = (i < globalPose.size()) ? globalPose[i] : skeleton.bones[i].bindGlobal;
        outSkinMatrices[i] = global * skeleton.bones[i].inverseBind;
    }
}

void retargetPose(const CharacterSkeleton& sourceSkeleton, const std::vector<glm::mat4>& sourceGlobalPose,
    const CharacterSkeleton& targetSkeleton, std::vector<glm::mat4>& outTargetGlobalPose) {
    std::vector<BoneTransform> targetLocal(targetSkeleton.bones.size());
    for (std::size_t i = 0; i < targetSkeleton.bones.size(); ++i) {
        targetLocal[i] = targetSkeleton.bones[i].bindLocal;
    }

    for (std::size_t dstIdx = 0; dstIdx < targetSkeleton.bones.size(); ++dstIdx) {
        const int srcIdx = sourceSkeleton.findBone(targetSkeleton.bones[dstIdx].name);
        if (srcIdx < 0 || static_cast<std::size_t>(srcIdx) >= sourceGlobalPose.size()) continue;

        const glm::mat4 srcBindGlobal = sourceSkeleton.bones[srcIdx].bindGlobal;
        const glm::mat4 srcCurrGlobal = sourceGlobalPose[srcIdx];
        const glm::quat srcBindRot = decomposeTransform(srcBindGlobal).rotation;
        const glm::quat srcCurrRot = decomposeTransform(srcCurrGlobal).rotation;
        const glm::quat worldDeltaRot = srcCurrRot * glm::conjugate(srcBindRot);

        const glm::quat dstBindGlobalRot = decomposeTransform(targetSkeleton.bones[dstIdx].bindGlobal).rotation;
        const glm::quat dstDesiredGlobalRot = glm::normalize(worldDeltaRot * dstBindGlobalRot);

        const int dstParent = targetSkeleton.bones[dstIdx].parent;
        if (dstParent < 0) {
            targetLocal[dstIdx].rotation = dstDesiredGlobalRot;
            const glm::vec3 srcBindPos = glm::vec3(srcBindGlobal[3]);
            const glm::vec3 srcCurrPos = glm::vec3(srcCurrGlobal[3]);
            targetLocal[dstIdx].translation = targetSkeleton.bones[dstIdx].bindLocal.translation + (srcCurrPos - srcBindPos);
        } else {
            int srcParent = sourceSkeleton.bones[srcIdx].parent;
            glm::quat parentGlobalRot = decomposeTransform(targetSkeleton.bones[dstParent].bindGlobal).rotation;
            if (srcParent >= 0 && static_cast<std::size_t>(srcParent) < sourceGlobalPose.size()) {
                const glm::quat spBind = decomposeTransform(sourceSkeleton.bones[srcParent].bindGlobal).rotation;
                const glm::quat spCurr = decomposeTransform(sourceGlobalPose[srcParent]).rotation;
                parentGlobalRot = glm::normalize((spCurr * glm::conjugate(spBind)) * parentGlobalRot);
            }
            targetLocal[dstIdx].rotation = glm::normalize(glm::conjugate(parentGlobalRot) * dstDesiredGlobalRot);
        }
    }

    evaluateGlobalPose(targetSkeleton, targetLocal, outTargetGlobalPose);
}

CharacterMeshData loadCharacterMeshFbx(const std::filesystem::path& path) {
    auto scene = openFbxFile(path, ofbx::LoadFlags::IGNORE_ANIMATIONS | ofbx::LoadFlags::IGNORE_CAMERAS | ofbx::LoadFlags::IGNORE_LIGHTS);
    const ofbx::GlobalSettings* settings = scene->getGlobalSettings();
    const glm::mat4 basis = buildBasisConversion(settings);
    const glm::mat4 invBasis = glm::inverse(basis);

    CharacterMeshData result{};
    if (settings) {
        result.skeleton.unitScale = (settings->UnitScaleFactor > 0.0f ? settings->UnitScaleFactor : 1.0f) * 0.01f;
        result.skeleton.upAxis = static_cast<int>(settings->UpAxis);
    }

    const int objCount = scene->getAllObjectCount();
    const ofbx::Object* const* allObjects = scene->getAllObjects();

    std::unordered_map<const ofbx::Object*, int> boneToIndex;
    std::vector<const ofbx::Object*> boneObjects;

    const int meshCount = scene->getMeshCount();
    for (int m = 0; m < meshCount; ++m) {
        const ofbx::Mesh* mesh = scene->getMesh(m);
        if (!mesh) continue;
        const ofbx::Skin* skin = mesh->getSkin();
        if (!skin) continue;
        const int clusterCount = skin->getClusterCount();
        for (int c = 0; c < clusterCount; ++c) {
            const ofbx::Cluster* cluster = skin->getCluster(c);
            if (!cluster || !cluster->getLink()) continue;
            const ofbx::Object* cur = cluster->getLink();
            while (cur && cur != scene->getRoot()) {
                if (!boneToIndex.contains(cur)) {
                    boneToIndex.emplace(cur, static_cast<int>(boneObjects.size()));
                    boneObjects.push_back(cur);
                }
                cur = cur->getParent();
            }
        }
    }

    for (int i = 0; i < objCount; ++i) {
        const ofbx::Object* obj = allObjects[i];
        if (!obj) continue;
        if (obj->getType() == ofbx::Object::Type::LIMB_NODE) {
            const ofbx::Object* cur = obj;
            while (cur && cur != scene->getRoot()) {
                if (!boneToIndex.contains(cur)) {
                    boneToIndex.emplace(cur, static_cast<int>(boneObjects.size()));
                    boneObjects.push_back(cur);
                }
                cur = cur->getParent();
            }
        }
    }

    std::vector<const ofbx::Object*> orderedBones;
    orderedBones.reserve(boneObjects.size());
    std::unordered_map<const ofbx::Object*, int> orderedMap;

    auto visitBone = [&](auto& self, const ofbx::Object* b) -> void {
        if (!b || orderedMap.contains(b)) return;
        const ofbx::Object* p = b->getParent();
        if (p && boneToIndex.contains(p) && !orderedMap.contains(p)) {
            self(self, p);
        }
        if (orderedBones.size() >= kMaxCharacterBones) return;
        const int idx = static_cast<int>(orderedBones.size());
        orderedMap.emplace(b, idx);
        orderedBones.push_back(b);
    };
    for (const ofbx::Object* b : boneObjects) {
        visitBone(visitBone, b);
    }

    result.skeleton.bones.resize(orderedBones.size());
    for (std::size_t i = 0; i < orderedBones.size(); ++i) {
        const ofbx::Object* obj = orderedBones[i];
        auto& bone = result.skeleton.bones[i];
        bone.name = obj->name;
        const ofbx::Object* p = obj->getParent();
        if (p && orderedMap.contains(p)) {
            bone.parent = orderedMap.at(p);
        } else {
            bone.parent = -1;
        }
        const glm::mat4 globalFbx = toGlmMat4(obj->getGlobalTransform());
        bone.bindGlobal = basis * globalFbx * invBasis;
        bone.inverseBind = glm::inverse(bone.bindGlobal);
    }

    for (std::size_t i = 0; i < result.skeleton.bones.size(); ++i) {
        auto& bone = result.skeleton.bones[i];
        if (bone.parent >= 0) {
            const glm::mat4 localMat = glm::inverse(result.skeleton.bones[bone.parent].bindGlobal) * bone.bindGlobal;
            bone.bindLocal = decomposeTransform(localMat);
        } else {
            bone.bindLocal = decomposeTransform(bone.bindGlobal);
        }
    }

    result.boundsMin = glm::vec3(std::numeric_limits<float>::max());
    result.boundsMax = glm::vec3(std::numeric_limits<float>::lowest());

    for (int m = 0; m < meshCount; ++m) {
        const ofbx::Mesh* mesh = scene->getMesh(m);
        if (!mesh) continue;
        const ofbx::GeometryData& geom = mesh->getGeometryData();
        if (!geom.hasVertices()) continue;

        const ofbx::Vec3Attributes positions = geom.getPositions();
        const ofbx::Vec3Attributes normals = geom.getNormals();
        const ofbx::Vec2Attributes uvs = geom.getUVs(0);
        if (positions.count <= 0 || !positions.values) continue;

        const glm::mat4 meshGlobal = basis * toGlmMat4(mesh->getGlobalTransform()) * toGlmMat4(mesh->getGeometricMatrix());
        const glm::mat3 normalMat = glm::transpose(glm::inverse(glm::mat3(meshGlobal)));

        const int cpCount = positions.values_count > 0 ? positions.values_count : positions.count;
        struct InfluenceList {
            std::array<std::uint32_t, 4> joints{0, 0, 0, 0};
            std::array<float, 4> weights{0.0f, 0.0f, 0.0f, 0.0f};
            void add(std::uint32_t boneIdx, float w) {
                if (w <= 1e-5f) return;
                int minSlot = 0;
                for (int i = 1; i < 4; ++i) {
                    if (weights[i] < weights[minSlot]) minSlot = i;
                }
                if (w > weights[minSlot]) {
                    joints[minSlot] = boneIdx;
                    weights[minSlot] = w;
                }
            }
            void finalize() {
                float sum = weights[0] + weights[1] + weights[2] + weights[3];
                if (sum > 1e-6f) {
                    for (float& w : weights) w /= sum;
                } else {
                    joints = {0, 0, 0, 0};
                    weights = {1.0f, 0.0f, 0.0f, 0.0f};
                }
            }
        };
        std::vector<InfluenceList> cpInfluences(static_cast<std::size_t>(cpCount));

        if (const ofbx::Skin* skin = mesh->getSkin()) {
            const int clusterCount = skin->getClusterCount();
            for (int c = 0; c < clusterCount; ++c) {
                const ofbx::Cluster* cluster = skin->getCluster(c);
                if (!cluster || !cluster->getLink()) continue;
                auto it = orderedMap.find(cluster->getLink());
                if (it == orderedMap.end()) continue;
                const std::uint32_t boneIdx = static_cast<std::uint32_t>(it->second);

                const glm::mat4 linkGlobal = basis * toGlmMat4(cluster->getTransformLinkMatrix()) * invBasis;
                if (glm::length(glm::vec3(linkGlobal[0])) > 1e-5f) {
                    result.skeleton.bones[boneIdx].bindGlobal = linkGlobal;
                    result.skeleton.bones[boneIdx].inverseBind = glm::inverse(linkGlobal);
                }

                const int idxCount = std::min(cluster->getIndicesCount(), cluster->getWeightsCount());
                if (idxCount > 0) {
                    const int* indices = cluster->getIndices();
                    const double* weights = cluster->getWeights();
                    for (int k = 0; k < idxCount; ++k) {
                        const int cp = indices[k];
                        if (cp >= 0 && cp < cpCount) {
                            cpInfluences[cp].add(boneIdx, static_cast<float>(weights[k]));
                        }
                    }
                }
            }
        }
        for (auto& inf : cpInfluences) inf.finalize();

        const int partCount = geom.getPartitionCount();
        std::vector<int> triScratch;
        for (int p = 0; p < partCount; ++p) {
            const ofbx::GeometryPartition part = geom.getPartition(p);
            for (int polyIdx = 0; polyIdx < part.polygon_count; ++polyIdx) {
                const auto& poly = part.polygons[polyIdx];
                if (poly.vertex_count < 3) continue;
                triScratch.resize(static_cast<std::size_t>(poly.vertex_count - 2) * 3);
                const ofbx::u32 triVertexCount = ofbx::triangulate(geom, poly, triScratch.data());
                for (ofbx::u32 t = 0; t < triVertexCount; ++t) {
                    const int vtxSlot = triScratch[t];
                    if (vtxSlot < 0 || vtxSlot >= positions.count) continue;
                    const int cpIdx = positions.indices ? positions.indices[vtxSlot] : vtxSlot;

                    SkinnedVertex v{};
                    const glm::vec3 rawPos = toGlmVec3(positions.get(vtxSlot));
                    v.position = glm::vec3(meshGlobal * glm::vec4(rawPos, 1.0f));
                    if (normals.values && vtxSlot < normals.count) {
                        const glm::vec3 rawN = toGlmVec3(normals.get(vtxSlot));
                        const glm::vec3 worldN = normalMat * rawN;
                        const float nLen = glm::length(worldN);
                        v.normal = nLen > 1e-6f ? (worldN / nLen) : glm::vec3(0.0f, 1.0f, 0.0f);
                    } else {
                        v.normal = glm::vec3(0.0f, 1.0f, 0.0f);
                    }
                    if (uvs.values && vtxSlot < uvs.count) {
                        const ofbx::Vec2 uv = uvs.get(vtxSlot);
                        v.uv = {static_cast<float>(uv.x), static_cast<float>(uv.y)};
                    }
                    if (cpIdx >= 0 && cpIdx < cpCount) {
                        const auto& inf = cpInfluences[cpIdx];
                        v.joints = {inf.joints[0], inf.joints[1], inf.joints[2], inf.joints[3]};
                        v.weights = {inf.weights[0], inf.weights[1], inf.weights[2], inf.weights[3]};
                    }

                    result.boundsMin = glm::min(result.boundsMin, v.position);
                    result.boundsMax = glm::max(result.boundsMax, v.position);
                    result.indices.push_back(static_cast<std::uint32_t>(result.vertices.size()));
                    result.vertices.push_back(v);
                }
            }
        }
    }

    for (std::size_t i = 0; i < result.skeleton.bones.size(); ++i) {
        auto& bone = result.skeleton.bones[i];
        if (bone.parent >= 0) {
            const glm::mat4 localMat = glm::inverse(result.skeleton.bones[bone.parent].bindGlobal) * bone.bindGlobal;
            bone.bindLocal = decomposeTransform(localMat);
        } else {
            bone.bindLocal = decomposeTransform(bone.bindGlobal);
        }
    }

    return result;
}

CharacterAnimationClip loadCharacterAnimationFbx(const std::filesystem::path& path, const CharacterSkeleton& skeleton) {
    auto scene = openFbxFile(path, ofbx::LoadFlags::IGNORE_GEOMETRY | ofbx::LoadFlags::IGNORE_TEXTURES | ofbx::LoadFlags::IGNORE_MATERIALS);
    const ofbx::GlobalSettings* settings = scene->getGlobalSettings();
    const glm::mat4 basis = buildBasisConversion(settings);
    const glm::mat4 invBasis = glm::inverse(basis);

    CharacterAnimationClip clip{};
    clip.name = path.stem().string();
    float fps = scene->getSceneFrameRate();
    if (fps <= 0.0f || !std::isfinite(fps)) fps = 30.0f;
    clip.sampleRate = std::clamp(fps, 15.0f, 120.0f);

    if (scene->getAnimationStackCount() <= 0) return clip;
    const ofbx::AnimationStack* stack = scene->getAnimationStack(0);
    if (!stack) return clip;
    const ofbx::AnimationLayer* layer = stack->getLayer(0);
    if (!layer) return clip;

    double minTime = std::numeric_limits<double>::max();
    double maxTime = 0.0;
    for (int i = 0; const ofbx::AnimationCurveNode* cn = layer->getCurveNode(i); ++i) {
        for (int axis = 0; axis < 3; ++axis) {
            const ofbx::AnimationCurve* curve = cn->getCurve(axis);
            if (!curve || curve->getKeyCount() <= 0) continue;
            const ofbx::i64* keyTimes = curve->getKeyTime();
            minTime = std::min(minTime, ofbx::fbxTimeToSeconds(keyTimes[0]));
            maxTime = std::max(maxTime, ofbx::fbxTimeToSeconds(keyTimes[curve->getKeyCount() - 1]));
        }
    }
    if (maxTime <= minTime) {
        minTime = 0.0;
        maxTime = 1.0;
    }
    clip.duration = static_cast<float>(maxTime - minTime);
    const int numSamples = std::max(2, static_cast<int>(std::ceil(clip.duration * clip.sampleRate)) + 1);

    const int objCount = scene->getAllObjectCount();
    const ofbx::Object* const* allObjects = scene->getAllObjects();

    struct AnimBoneEntry {
        int skeletonIndex = -1;
        const ofbx::Object* fbxNode = nullptr;
        const ofbx::AnimationCurveNode* transNode = nullptr;
        const ofbx::AnimationCurveNode* rotNode = nullptr;
    };
    std::vector<AnimBoneEntry> entries;
    entries.reserve(skeleton.bones.size());

    std::unordered_map<std::string, const ofbx::Object*> fbxBonesByName;
    for (int i = 0; i < objCount; ++i) {
        const ofbx::Object* obj = allObjects[i];
        if (!obj || !obj->isNode()) continue;
        fbxBonesByName.try_emplace(normalizeBoneName(obj->name), obj);
    }

    for (std::size_t b = 0; b < skeleton.bones.size(); ++b) {
        auto it = fbxBonesByName.find(normalizeBoneName(skeleton.bones[b].name));
        if (it == fbxBonesByName.end()) continue;
        const ofbx::Object* node = it->second;
        const ofbx::AnimationCurveNode* tNode = layer->getCurveNode(*node, "Lcl Translation");
        const ofbx::AnimationCurveNode* rNode = layer->getCurveNode(*node, "Lcl Rotation");
        if (!tNode && !rNode && b > 1) continue;
        entries.push_back({static_cast<int>(b), node, tNode, rNode});
    }

    std::vector<ofbx::DMatrix> animParentGlobals(skeleton.bones.size());
    clip.tracks.resize(entries.size());
    for (std::size_t e = 0; e < entries.size(); ++e) {
        clip.tracks[e].boneIndex = entries[e].skeletonIndex;
        clip.tracks[e].samples.resize(static_cast<std::size_t>(numSamples));
    }

    std::unordered_map<int, std::size_t> boneToEntry;
    for (std::size_t e = 0; e < entries.size(); ++e) {
        boneToEntry.emplace(entries[e].skeletonIndex, e);
    }

    std::vector<glm::mat4> frameGlobal(skeleton.bones.size(), glm::mat4(1.0f));
    for (int s = 0; s < numSamples; ++s) {
        const double t = minTime + (static_cast<double>(s) / static_cast<double>(numSamples - 1)) * clip.duration;
        for (std::size_t b = 0; b < skeleton.bones.size(); ++b) {
            auto it = fbxBonesByName.find(normalizeBoneName(skeleton.bones[b].name));
            if (it == fbxBonesByName.end()) {
                const int parent = skeleton.bones[b].parent;
                frameGlobal[b] = (parent >= 0) ? (frameGlobal[parent] * skeleton.bones[b].bindLocal.toMatrix()) : skeleton.bones[b].bindGlobal;
                continue;
            }
            const ofbx::Object* node = it->second;
            ofbx::DVec3 lclT = node->getLocalTranslation();
            ofbx::DVec3 lclR = node->getLocalRotation();
            if (const auto* tCurve = layer->getCurveNode(*node, "Lcl Translation")) {
                lclT = tCurve->getNodeLocalTransform(t);
            }
            if (const auto* rCurve = layer->getCurveNode(*node, "Lcl Rotation")) {
                lclR = rCurve->getNodeLocalTransform(t);
            }
            const glm::mat4 localFbx = toGlmMat4(node->evalLocal(lclT, lclR));
            const int parent = skeleton.bones[b].parent;
            if (parent >= 0) {
                frameGlobal[b] = frameGlobal[parent] * (basis * localFbx * invBasis);
            } else {
                frameGlobal[b] = basis * localFbx * invBasis;
            }
        }

        for (std::size_t e = 0; e < entries.size(); ++e) {
            const int b = entries[e].skeletonIndex;
            const int parent = skeleton.bones[b].parent;
            const glm::mat4 localMat = (parent >= 0) ? (glm::inverse(frameGlobal[parent]) * frameGlobal[b]) : frameGlobal[b];
            clip.tracks[e].samples[s] = decomposeTransform(localMat);
            if (b == 0 || normalizeBoneName(skeleton.bones[b].name) == "root") {
                clip.tracks[e].samples[s].translation.x = skeleton.bones[b].bindLocal.translation.x;
                clip.tracks[e].samples[s].translation.z = skeleton.bones[b].bindLocal.translation.z;
            }
        }
    }

    return clip;
}

}
