#include "CrayonCharacterSystem.h"

#include "Animation/Facial/FacialChannel.h"
#include "Animation/Facial/FacialPose.h"
#include "Animation/HumanBone.h"
#include "Animation/Humanoid/CanonicalHumanoidPose.h"
#include "Animation/Humanoid/HumanoidImport.h"
#include "Animation/Humanoid/HumanoidNameMatcher.h"
#include "Animation/Humanoid/HumanoidRig.h"
#include "Animation/Skeleton/SkeletonData.h"
#include "Animation/Skeleton/SkeletonProfile.h"
#include "Components/Animation/SkeletonRef.h"
#include "Components/Rendering/MorphTargetWeights.h"
#include "Components/Transform.h"
#include "CrayonCharacterComponent.h"
#include "CrayonCharacterPreset.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "ECSModules/Rendering/SkeletonStore.h"
#include "Engine/Rendering/RenderServices.h"
#include "Mathematics/Angle.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <cmath>
#include <mutex>
#include <unordered_map>
#include <unordered_set>

namespace GameEngine::CrayonHumans
{
namespace
{

using Animation::HumanBone;
using Mathematics::Quaternion;
using Mathematics::Vector3;

constexpr float kMaxStepDt = 0.05f;
constexpr float kReferenceHeightMeters = 1.68f;

struct EntityKey
{
    std::uint64_t WorldId = 0u;
    std::uint64_t EntityBits = 0u;

    bool operator==(const EntityKey& other) const noexcept
    {
        return WorldId == other.WorldId && EntityBits == other.EntityBits;
    }
};

struct EntityKeyHash
{
    std::size_t operator()(const EntityKey& key) const noexcept
    {
        std::uint64_t h = Hashing::HashCombine(Hashing::kFnv1a64OffsetBasis, key.WorldId);
        h = Hashing::HashCombine(h, key.EntityBits);
        return static_cast<std::size_t>(h);
    }
};

struct CachedBinding
{
    std::uint64_t WriteStamp = 0u;
    Animation::HumanoidSkeletonBinding Binding;
};

struct RuntimeState
{
    float PreviewClockSeconds = 0.0f;
    std::uint8_t LastClipIndex = 0u;
    Animation::FacialPose LastFacialPose;
    bool SeenThisFrame = false;
};

std::mutex g_StateMutex;
std::unordered_map<EntityKey, RuntimeState, EntityKeyHash> g_States;
std::unordered_map<std::uint32_t, CachedBinding> g_BindingCache;

const Animation::SkeletonProfile& DefaultProfile()
{
    static Animation::SkeletonProfile profile(GUID::Null(), {});
    static const bool init = [&]() {
        const auto id = Quaternion::Identity();
        const Vector3 unit(1.0f, 1.0f, 1.0f);
        std::vector<Animation::ProfileBone> bones = {
            {HumanBone::Hips,          HumanBone::None,          {0.0f, 1.0f, 0.0f},   id, unit, {0.0f, 0.0f, 1.0f},  {0.0f, 1.0f, 0.0f}},
            {HumanBone::Spine,         HumanBone::Hips,          {0.0f, 0.10f, 0.0f},  id, unit, {0.0f, 1.0f, 0.0f},  {0.0f, 0.0f, 1.0f}},
            {HumanBone::Chest,         HumanBone::Spine,         {0.0f, 0.18f, 0.0f},  id, unit, {0.0f, 1.0f, 0.0f},  {0.0f, 0.0f, 1.0f}},
            {HumanBone::UpperChest,    HumanBone::Chest,         {0.0f, 0.12f, 0.0f},  id, unit, {0.0f, 1.0f, 0.0f},  {0.0f, 0.0f, 1.0f}},
            {HumanBone::Neck,          HumanBone::UpperChest,    {0.0f, 0.15f, 0.0f},  id, unit, {0.0f, 1.0f, 0.0f},  {0.0f, 0.0f, 1.0f}},
            {HumanBone::Head,          HumanBone::Neck,          {0.0f, 0.10f, 0.0f},  id, unit, {0.0f, 1.0f, 0.0f},  {0.0f, 0.0f, 1.0f}},
            {HumanBone::LeftShoulder,  HumanBone::UpperChest,    {0.05f, 0.10f, 0.0f}, id, unit, {1.0f, 0.0f, 0.0f},  {0.0f, 1.0f, 0.0f}},
            {HumanBone::LeftUpperArm,  HumanBone::LeftShoulder,  {0.13f, 0.0f, 0.0f},  id, unit, {1.0f, 0.0f, 0.0f},  {0.0f, 1.0f, 0.0f}},
            {HumanBone::LeftLowerArm,  HumanBone::LeftUpperArm,  {0.28f, 0.0f, 0.0f},  id, unit, {1.0f, 0.0f, 0.0f},  {0.0f, 1.0f, 0.0f}},
            {HumanBone::LeftHand,      HumanBone::LeftLowerArm,  {0.27f, 0.0f, 0.0f},  id, unit, {1.0f, 0.0f, 0.0f},  {0.0f, 1.0f, 0.0f}},
            {HumanBone::RightShoulder, HumanBone::UpperChest,    {-0.05f, 0.10f, 0.0f},id, unit, {-1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}},
            {HumanBone::RightUpperArm, HumanBone::RightShoulder, {-0.13f, 0.0f, 0.0f}, id, unit, {-1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}},
            {HumanBone::RightLowerArm, HumanBone::RightUpperArm, {-0.28f, 0.0f, 0.0f}, id, unit, {-1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}},
            {HumanBone::RightHand,     HumanBone::RightLowerArm, {-0.27f, 0.0f, 0.0f}, id, unit, {-1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}},
            {HumanBone::LeftUpperLeg,  HumanBone::Hips,          {0.10f, 0.0f, 0.0f},  id, unit, {0.0f, -1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}},
            {HumanBone::LeftLowerLeg,  HumanBone::LeftUpperLeg,  {0.0f, -0.45f, 0.0f}, id, unit, {0.0f, -1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}},
            {HumanBone::LeftFoot,      HumanBone::LeftLowerLeg,  {0.0f, -0.45f, 0.0f}, id, unit, {0.0f, 0.0f, 1.0f},  {0.0f, 1.0f, 0.0f}},
            {HumanBone::LeftToes,      HumanBone::LeftFoot,      {0.0f, -0.05f, 0.10f},id, unit, {0.0f, 0.0f, 1.0f},  {0.0f, 1.0f, 0.0f}},
            {HumanBone::RightUpperLeg, HumanBone::Hips,          {-0.10f, 0.0f, 0.0f}, id, unit, {0.0f, -1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}},
            {HumanBone::RightLowerLeg, HumanBone::RightUpperLeg, {0.0f, -0.45f, 0.0f}, id, unit, {0.0f, -1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}},
            {HumanBone::RightFoot,     HumanBone::RightLowerLeg, {0.0f, -0.45f, 0.0f}, id, unit, {0.0f, 0.0f, 1.0f},  {0.0f, 1.0f, 0.0f}},
            {HumanBone::RightToes,     HumanBone::RightFoot,     {0.0f, -0.05f, 0.10f},id, unit, {0.0f, 0.0f, 1.0f},  {0.0f, 1.0f, 0.0f}},
        };
        profile.SetNameForTest("CrayonHumanoidStandard");
        profile.SetBonesForTest(std::move(bones));
        return true;
    }();
    (void)init;
    return profile;
}

const Animation::HumanoidSkeletonBinding& ResolveCachedBinding(std::uint32_t skeletonId,
                                                               const Animation::SkeletonData& skel,
                                                               std::uint64_t writeStamp)
{
    auto it = g_BindingCache.find(skeletonId);
    if (it != g_BindingCache.end() && it->second.WriteStamp == writeStamp &&
        it->second.Binding.IsValidFor(skel.BoneCount))
    {
        return it->second.Binding;
    }

    Animation::HumanoidSkeletonBinding resolved;
    Animation::HumanoidRig rig(GUID::Null(), {});
    if (Animation::AutoImportHumanoidRig(skel, DefaultProfile(), rig))
    {
        resolved = Animation::HumanoidSkeletonBinding::Resolve(rig, skel);
    }
    else
    {
        resolved.SourceBoneCount = skel.BoneCount;
        resolved.BoneIndices.fill(Animation::kInvalidHumanBoneIndex);
        resolved.RetargetRotations.fill(Quaternion::Identity());
        Animation::HumanoidNameMatcher matcher;
        for (std::uint32_t i = 0; i < skel.BoneCount && i < skel.BoneNames.size(); ++i)
        {
            HumanBone bone = Animation::HumanBoneFromString(skel.BoneNames[i]);
            if (bone == HumanBone::None)
                bone = matcher.Match(skel.BoneNames[i]);
            if (bone == HumanBone::None)
                continue;
            const std::size_t slot = static_cast<std::size_t>(bone);
            if (resolved.BoneIndices[slot] == Animation::kInvalidHumanBoneIndex)
            {
                resolved.BoneIndices[slot] = i;
                ++resolved.MappedBoneCount;
            }
        }
    }
    return g_BindingCache.insert_or_assign(skeletonId, CachedBinding{writeStamp, resolved}).first->second.Binding;
}

void InitPoseFromRest(const Animation::SkeletonData& skel, Animation::AnimationPose& outPose)
{
    const std::uint32_t count = skel.BoneCount;
    outPose.Resize(count);
    for (std::uint32_t i = 0; i < count; ++i)
    {
        outPose.Positions[i] = (skel.RestTranslation.size() >= static_cast<std::size_t>(i + 1u) * 3u)
                                   ? Vector3(skel.RestTranslation[i * 3u + 0u],
                                             skel.RestTranslation[i * 3u + 1u],
                                             skel.RestTranslation[i * 3u + 2u])
                                   : Vector3(0.0f, 0.0f, 0.0f);
        outPose.Rotations[i] = (skel.RestRotation.size() >= static_cast<std::size_t>(i + 1u) * 4u)
                                   ? Quaternion(skel.RestRotation[i * 4u + 3u],
                                                skel.RestRotation[i * 4u + 0u],
                                                skel.RestRotation[i * 4u + 1u],
                                                skel.RestRotation[i * 4u + 2u]).Normalized()
                                   : Quaternion::Identity();
        outPose.Scales[i] = (skel.RestScale.size() >= static_cast<std::size_t>(i + 1u) * 3u)
                                ? Vector3(skel.RestScale[i * 3u + 0u],
                                          skel.RestScale[i * 3u + 1u],
                                          skel.RestScale[i * 3u + 2u])
                                : Vector3(1.0f, 1.0f, 1.0f);
    }
}

void WriteMorphTargetsValueGated(ECS::World& world,
                                 ECS::EntityHandle entity,
                                 const Animation::FacialPose& pose)
{
    const auto* existing = world.GetComponent<Components::MorphTargetWeights>(entity);
    if (!existing)
        return;

    bool changed = existing->weightCount < Animation::FacialPose::kChannelCount;
    if (!changed)
    {
        for (std::size_t i = 0u; i < Animation::FacialPose::kChannelCount; ++i)
        {
            if (std::fabs(existing->weights[i] - pose.Weights[i]) > 1.0e-4f)
            {
                changed = true;
                break;
            }
        }
    }
    if (!changed)
        return;

    auto* writable = world.GetComponentForWrite<Components::MorphTargetWeights>(entity);
    if (!writable)
        return;
    writable->weightCount =
        std::max(writable->weightCount, static_cast<uint32>(Animation::FacialPose::kChannelCount));
    for (std::size_t i = 0u; i < Animation::FacialPose::kChannelCount; ++i)
        writable->weights[i] = pose.Weights[i];
    ++writable->version;
}

void CollectSubtree(ECS::World& world,
                    ECS::EntityHandle root,
                    Components::ParentRelationIndex& parentIndex,
                    std::vector<ECS::EntityHandle>& outEntities)
{
    outEntities.clear();
    outEntities.push_back(root);
    std::vector<ECS::EntityHandle> children;
    for (std::size_t cursor = 0; cursor < outEntities.size(); ++cursor)
    {
        Components::ChildrenOf(world, outEntities[cursor], parentIndex, children);
        for (ECS::EntityHandle child : children)
            outEntities.push_back(child);
    }
}

} // namespace

CrayonCharacterSystem::CrayonCharacterSystem(Engine::Renderer::RenderServices* renderServices)
    : m_RenderServices(renderServices)
{
}

bool CrayonCharacterSystem::HasScheduledWork(ECS::World& world)
{
    {
        std::lock_guard<std::mutex> lock(g_StateMutex);
        if (!g_States.empty())
            return true;
    }
    return world.Query<ECS::Read<Components::CrayonCharacter>>().Count() != 0u;
}

void CrayonCharacterSystem::Update(ECS::World& world, float32 deltaTime)
{
    const std::uint64_t worldId = world.GetWorldId();
    const float dt = std::isfinite(deltaTime) ? std::clamp(deltaTime, 0.0f, kMaxStepDt) : 0.0f;
    auto& skStore = Engine::Renderer::SkeletonStore::Instance();
    const auto clips = GetBuiltInCrayonMotionClips();
    std::unordered_set<std::uint32_t> writtenRuntimes;
    bool anyPaletteUpdated = false;

    std::lock_guard<std::mutex> lock(g_StateMutex);
    for (auto& [key, state] : g_States)
    {
        if (key.WorldId == worldId)
            state.SeenThisFrame = false;
    }

    world.Query<ECS::Read<Components::CrayonCharacter>>().Each(
        [&](ECS::EntityHandle rootEntity, const Components::CrayonCharacter& comp)
        {
            if (!comp.Enabled || !ECS::Entity(&world, rootEntity).IsEnabled<Components::CrayonCharacter>())
                return;

            RuntimeState& state = g_States[EntityKey{worldId, rootEntity.Bits()}];
            state.SeenThisFrame = true;

            const std::uint8_t clipIndex =
                static_cast<std::uint8_t>(std::min<std::size_t>(comp.PreviewPose, clips.size() - 1u));
            const float clipDuration = std::max(0.25f, clips[clipIndex].DurationSeconds);

            if (state.LastClipIndex != clipIndex)
            {
                state.LastClipIndex = clipIndex;
                state.PreviewClockSeconds = 0.0f;
            }

            float evalTimeSeconds = 0.0f;
            if (comp.AnimatePreview)
            {
                if (dt > 0.0f)
                {
                    const float speed =
                        std::isfinite(comp.PreviewSpeed) ? std::clamp(comp.PreviewSpeed, 0.0f, 4.0f) : 1.0f;
                    state.PreviewClockSeconds += dt * speed;
                }
                if (comp.LoopAnimation)
                {
                    if (state.PreviewClockSeconds >= 10000.0f)
                        state.PreviewClockSeconds = std::fmod(state.PreviewClockSeconds, clipDuration);
                    evalTimeSeconds = state.PreviewClockSeconds;
                }
                else
                {
                    state.PreviewClockSeconds = std::min(state.PreviewClockSeconds, clipDuration);
                    evalTimeSeconds = state.PreviewClockSeconds;
                }
            }
            else
            {
                const float scrub =
                    std::isfinite(comp.ScrubTime) ? std::clamp(comp.ScrubTime, 0.0f, 1.0f) : 0.0f;
                evalTimeSeconds = scrub * clipDuration;
                state.PreviewClockSeconds = evalTimeSeconds;
            }

            const CrayonBodySculptParams sculpt = ExtractCrayonSculptParams(comp);
            const CrayonFaceParams face = ExtractCrayonFaceParams(comp);
            const auto srcRest = static_cast<CrayonRestPose>(std::clamp(static_cast<int>(comp.SourceRestPose), 0, 1));
            const auto dstRest = static_cast<CrayonRestPose>(std::clamp(static_cast<int>(comp.TargetRestPose), 0, 1));

            // Keep overall character height synced on root Transform without double-scaling bones.
            const float uniformScale = std::clamp(sculpt.HeightMeters / kReferenceHeightMeters, 0.35f, 2.5f);
            if (const auto* xf = world.GetComponent<Components::Transform>(rootEntity))
            {
                const Vector3 curScale = xf->GetScale();
                if (std::abs(curScale.x - uniformScale) > 1e-3f ||
                    std::abs(curScale.y - uniformScale) > 1e-3f ||
                    std::abs(curScale.z - uniformScale) > 1e-3f)
                {
                    const Components::Transform updated = Components::Transform::FromTRS(
                        xf->GetPosition(), xf->GetRotation(), Vector3(uniformScale, uniformScale, uniformScale));
                    world.AddComponentImmediate(rootEntity, updated);
                }
            }

            // Evaluate 52-channel facial blendshape weights from expression preset + face region sliders.
            EvaluateCrayonFacialPose(face, comp.AnimatePreview ? evalTimeSeconds : 0.0f, state.LastFacialPose);

            Animation::CanonicalHumanoidPose canonicalPose;
            BuildCrayonMotionPose(clipIndex, evalTimeSeconds, comp.MirrorPose, canonicalPose);

            // Apply A-pose / T-pose rest-pose normalizer delta on shoulder/upper-arm slots.
            for (HumanBone b : {HumanBone::LeftUpperArm, HumanBone::RightUpperArm})
            {
                const Quaternion delta = ComputeRestPoseDelta(srcRest, dstRest, b);
                canonicalPose.SetRotation(b, (canonicalPose.GetRotation(b) * delta).Normalized());
            }

            // Drive Jaw bone softly when an expression opens the mouth.
            const float jawOpen = state.LastFacialPose.GetWeight(Animation::FacialChannel::JawOpen);
            if (jawOpen > 1e-4f)
            {
                canonicalPose.SetRotation(
                    HumanBone::Jaw,
                    Quaternion::FromAxisAngle(Vector3(1.0f, 0.0f, 0.0f), Mathematics::ToRadians(22.0f * jawOpen)));
            }

            CollectSubtree(world, rootEntity, m_ParentIndex, m_Subtree);
            for (ECS::EntityHandle entity : m_Subtree)
            {
                WriteMorphTargetsValueGated(world, entity, state.LastFacialPose);

                const auto* sref = world.GetComponent<Components::SkeletonRef>(entity);
                if (!sref || sref->skeletonId == 0u || sref->runtimeId == 0u)
                    continue;
                if (!writtenRuntimes.insert(sref->runtimeId).second)
                    continue;

                const Animation::SkeletonData* skel = skStore.Get(sref->skeletonId);
                auto* runtime = skStore.GetRuntime(sref->runtimeId);
                if (!skel || !runtime || skel->BoneCount == 0u)
                    continue;

                const std::uint64_t stamp = skStore.GetSkeletonWriteStamp(sref->skeletonId);
                const Animation::HumanoidSkeletonBinding& binding =
                    ResolveCachedBinding(sref->skeletonId, *skel, stamp);

                InitPoseFromRest(*skel, m_Pose);
                Animation::CanonicalHumanoidPose::ApplyToAnimationPose(canonicalPose, binding, m_Pose);

                // Apply live body sculpt proportion scales directly per canonical HumanBone.
                for (std::size_t slot = 1u; slot < Animation::kCanonicalHumanBoneCount; ++slot)
                {
                    const auto bone = static_cast<HumanBone>(slot);
                    const std::uint32_t boneIdx = binding.GetBoneIndex(bone);
                    if (boneIdx == Animation::kInvalidHumanBoneIndex || boneIdx >= m_Pose.BoneCount)
                        continue;
                    const Vector3 boneScale = sculpt.ComputeBoneScale(bone);
                    m_Pose.Scales[boneIdx] = Vector3(
                        m_Pose.Scales[boneIdx].x * boneScale.x,
                        m_Pose.Scales[boneIdx].y * boneScale.y,
                        m_Pose.Scales[boneIdx].z * boneScale.z);
                }

                Animation::EmitSkinMatricesFromAnimationPose(*skel, m_Pose, runtime->CompactSkinMatrices, m_Workspace);
                runtime->ExternalPoseActive = true;
                anyPaletteUpdated = true;
            }
        });

    for (auto it = g_States.begin(); it != g_States.end();)
    {
        if (it->first.WorldId == worldId && !it->second.SeenThisFrame)
            it = g_States.erase(it);
        else
            ++it;
    }

    if (anyPaletteUpdated && m_RenderServices)
        m_RenderServices->NotifySkinPaletteContentChanged(worldId);
}

void CrayonCharacterSystem::ReleaseEntity(std::uint64_t worldId, ECS::EntityHandle entity)
{
    std::lock_guard<std::mutex> lock(g_StateMutex);
    g_States.erase(EntityKey{worldId, entity.Bits()});
}

void CrayonCharacterSystem::ClearWorld(std::uint64_t worldId)
{
    std::lock_guard<std::mutex> lock(g_StateMutex);
    for (auto it = g_States.begin(); it != g_States.end();)
    {
        if (it->first.WorldId == worldId)
            it = g_States.erase(it);
        else
            ++it;
    }
}

void CrayonCharacterSystem::ClearAll()
{
    std::lock_guard<std::mutex> lock(g_StateMutex);
    g_States.clear();
    g_BindingCache.clear();
}

} // namespace GameEngine::CrayonHumans
