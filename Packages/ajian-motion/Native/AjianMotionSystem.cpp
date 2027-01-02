#include "AjianMotionSystem.h"

#include "AjianExport.h"
#include "AjianMotionComponent.h"
#include "AjianPoseReconstructor.h"
#include "Animation/HumanBone.h"
#include "Animation/Humanoid/CanonicalHumanoidPose.h"
#include "Animation/Humanoid/HumanoidImport.h"
#include "Animation/Humanoid/HumanoidNameMatcher.h"
#include "Animation/Humanoid/HumanoidRig.h"
#include "Animation/Skeleton/SkeletonData.h"
#include "Animation/Skeleton/SkeletonProfile.h"
#include "Assets/AssetManager.h"
#include "Components/Animation/SkeletonRef.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "ECSModules/Rendering/SkeletonStore.h"
#include "Engine/Rendering/RenderServices.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <memory>
#include <mutex>
#include <numbers>
#include <unordered_map>
#include <unordered_set>

namespace GameEngine::AjianMotion
{
namespace
{

constexpr float kMaxStepDt = 0.05f;
constexpr float kTwoPi = 2.0f * std::numbers::pi_v<float>;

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
    AjianGaitController Gait;
    std::shared_ptr<AjianClipMotionSource> ClipSource;
    float ElapsedSeconds = 0.0f;
    std::uint32_t LastSeekNonce = 0u;
    std::uint32_t LastClipPathRevision = 0u;
    std::uint32_t LastMappedBones = 0u;
    bool SeenThisFrame = false;
};

std::mutex g_StateMutex;
std::unordered_map<EntityKey, RuntimeState, EntityKeyHash> g_States;
std::unordered_map<std::uint32_t, CachedBinding> g_BindingCache;

const Animation::SkeletonProfile& DefaultProfile()
{
    static Animation::SkeletonProfile profile(GUID::Null(), {});
    static const bool initialized = [&]() {
        using Animation::HumanBone;
        const auto id = Mathematics::Quaternion::Identity();
        const Mathematics::Vector3 unit(1.0f, 1.0f, 1.0f);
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
        profile.SetNameForTest("AjianHumanoidStandard");
        profile.SetBonesForTest(std::move(bones));
        return true;
    }();
    (void)initialized;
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
        resolved.RetargetRotations.fill(Mathematics::Quaternion::Identity());
        Animation::HumanoidNameMatcher matcher;
        for (std::uint32_t i = 0; i < skel.BoneCount && i < skel.BoneNames.size(); ++i)
        {
            Animation::HumanBone bone = Animation::HumanBoneFromString(skel.BoneNames[i]);
            if (bone == Animation::HumanBone::None)
                bone = matcher.Match(skel.BoneNames[i]);
            if (bone == Animation::HumanBone::None)
                continue;
            const std::size_t slot = static_cast<std::size_t>(bone);
            if (resolved.BoneIndices[slot] == Animation::kInvalidHumanBoneIndex)
            {
                resolved.BoneIndices[slot] = i;
                ++resolved.MappedBoneCount;
            }
        }
    }

    CachedBinding entry{writeStamp, resolved};
    return g_BindingCache.insert_or_assign(skeletonId, std::move(entry)).first->second.Binding;
}

void InitPoseFromSkeletonRest(const Animation::SkeletonData& skel, Animation::AnimationPose& outPose)
{
    const std::uint32_t count = skel.BoneCount;
    outPose.Resize(count);
    for (std::uint32_t i = 0; i < count; ++i)
    {
        if (skel.RestTranslation.size() >= static_cast<std::size_t>(i + 1u) * 3u)
        {
            outPose.Positions[i] = Mathematics::Vector3(
                skel.RestTranslation[i * 3u + 0u],
                skel.RestTranslation[i * 3u + 1u],
                skel.RestTranslation[i * 3u + 2u]);
        }
        else
        {
            outPose.Positions[i] = Mathematics::Vector3(0.0f, 0.0f, 0.0f);
        }

        if (skel.RestRotation.size() >= static_cast<std::size_t>(i + 1u) * 4u)
        {
            outPose.Rotations[i] = Mathematics::Quaternion(
                skel.RestRotation[i * 4u + 3u],
                skel.RestRotation[i * 4u + 0u],
                skel.RestRotation[i * 4u + 1u],
                skel.RestRotation[i * 4u + 2u]).Normalized();
        }
        else
        {
            outPose.Rotations[i] = Mathematics::Quaternion::Identity();
        }

        if (skel.RestScale.size() >= static_cast<std::size_t>(i + 1u) * 3u)
        {
            outPose.Scales[i] = Mathematics::Vector3(
                skel.RestScale[i * 3u + 0u],
                skel.RestScale[i * 3u + 1u],
                skel.RestScale[i * 3u + 2u]);
        }
        else
        {
            outPose.Scales[i] = Mathematics::Vector3(1.0f, 1.0f, 1.0f);
        }
    }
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

std::filesystem::path ResolveClipFilePath(std::string_view rawPath)
{
    const std::filesystem::path p(rawPath);
    std::error_code ec;
    if (std::filesystem::exists(p, ec))
        return p;
    if (AssetManager* assets = EngineCore::GetInstance().TryGetAssetManager())
    {
        const std::filesystem::path root = assets->GetAssetRoot();
        const std::filesystem::path underRoot = root / p;
        if (std::filesystem::exists(underRoot, ec))
            return underRoot;
        if (root.has_parent_path())
        {
            const std::filesystem::path underProject = root.parent_path() / p;
            if (std::filesystem::exists(underProject, ec))
                return underProject;
        }
    }
    const std::filesystem::path underAssets = std::filesystem::path("Assets") / p;
    if (std::filesystem::exists(underAssets, ec))
        return underAssets;
    return p;
}

float WrapOrClampTime(float seconds, float duration, bool looping)
{
    if (!std::isfinite(seconds) || duration <= 0.0f)
        return 0.0f;
    if (!looping)
        return std::clamp(seconds, 0.0f, duration);
    float wrapped = std::fmod(seconds, duration);
    if (wrapped < 0.0f)
        wrapped += duration;
    return wrapped;
}

} // namespace

AjianMotionSystem::AjianMotionSystem(Engine::Renderer::RenderServices* renderServices)
    : m_RenderServices(renderServices)
{
}

bool AjianMotionSystem::HasScheduledWork(ECS::World& world)
{
    {
        std::lock_guard<std::mutex> lock(g_StateMutex);
        if (!g_States.empty())
            return true;
    }
    return world.Query<ECS::Read<Components::AjianMotion>>().Count() != 0u;
}

void AjianMotionSystem::Update(ECS::World& world, float32 deltaTime)
{
    const std::uint64_t worldId = world.GetWorldId();
    const float dt = std::isfinite(deltaTime) ? std::clamp(deltaTime, 0.0f, kMaxStepDt) : 0.0f;
    auto& skStore = Engine::Renderer::SkeletonStore::Instance();
    std::unordered_set<std::uint32_t> writtenRuntimes;
    bool anyPaletteUpdated = false;

    std::lock_guard<std::mutex> lock(g_StateMutex);
    for (auto& [key, state] : g_States)
    {
        if (key.WorldId == worldId)
            state.SeenThisFrame = false;
    }

    world.Query<ECS::Write<Components::AjianMotion>>().Each(
        [&](ECS::EntityHandle rootEntity, Components::AjianMotion& comp)
        {
            if (!comp.Enabled || !ECS::Entity(&world, rootEntity).IsEnabled<Components::AjianMotion>())
                return;

            RuntimeState& state = g_States[EntityKey{worldId, rootEntity.Bits()}];
            state.SeenThisFrame = true;

            // Load imported .json or .bvh clip if path revision changed.
            if (comp.ClipPathRevision != state.LastClipPathRevision)
            {
                state.LastClipPathRevision = comp.ClipPathRevision;
                const std::string_view clipPath = comp.GetClipPathView();
                if (!clipPath.empty())
                {
                    AjianMotionClip loaded;
                    if (LoadAjianClipFromFile(ResolveClipFilePath(clipPath), loaded))
                    {
                        loaded.Looping = comp.Looping;
                        state.ClipSource = std::make_shared<AjianClipMotionSource>(std::move(loaded));
                        state.ElapsedSeconds = 0.0f;
                    }
                }
                else
                {
                    state.ClipSource.reset();
                }
            }

            const AjianGaitParams params = ExtractGaitParamsFromComponent(comp);
            const AjianSkillPreset* activeSkill =
                comp.UseSkillPreset ? FindAjianSkillByIndex(comp.SkillPresetIndex) : nullptr;
            const auto mode = static_cast<AjianGaitMode>(
                std::clamp(static_cast<int>(comp.Mode), 0, static_cast<int>(AjianGaitMode::Turn)));

            float activeDuration = std::isfinite(comp.DurationSeconds) && comp.DurationSeconds >= 0.25f
                                       ? comp.DurationSeconds
                                       : 4.0f;
            if (comp.UseClipPlayback && state.ClipSource && state.ClipSource->GetDurationSeconds() > 0.0f)
                activeDuration = state.ClipSource->GetDurationSeconds();
            else if (activeSkill)
                activeDuration = activeSkill->DurationSeconds;

            if (comp.SeekRequestNonce != state.LastSeekNonce)
            {
                state.LastSeekNonce = comp.SeekRequestNonce;
                const float req = std::isfinite(comp.RequestedSeekSeconds) ? comp.RequestedSeekSeconds : 0.0f;
                state.ElapsedSeconds = std::clamp(req, 0.0f, activeDuration);
                state.Gait.SetGestureTimeSeconds(state.ElapsedSeconds);
                state.Gait.SetPhaseRadians(state.ElapsedSeconds * kTwoPi * params.CadenceHz);
            }

            const float speed = std::isfinite(comp.PlaybackSpeed) ? std::clamp(comp.PlaybackSpeed, 0.0f, 5.0f) : 1.0f;
            if (comp.Playing && dt > 0.0f)
            {
                const float scaledDt = dt * speed;
                const float prevElapsed = state.ElapsedSeconds;
                state.ElapsedSeconds = WrapOrClampTime(prevElapsed + scaledDt, activeDuration, comp.Looping);
                if (comp.Looping || state.ElapsedSeconds > prevElapsed)
                    state.Gait.Advance(scaledDt, mode, params);
            }
            else
            {
                state.ElapsedSeconds = WrapOrClampTime(state.ElapsedSeconds, activeDuration, comp.Looping);
            }

            Animation::CanonicalHumanoidPose canonicalPose;
            if (comp.SparseReconstructionMode)
            {
                EvaluateComponentPose(comp, state.ElapsedSeconds, canonicalPose);
            }
            else if (comp.UseClipPlayback && state.ClipSource)
            {
                state.ClipSource->Sample(state.ElapsedSeconds, canonicalPose);
                if (params.Gesture != AjianGestureKind::None && params.GestureWeight > 1e-4f)
                {
                    ApplyEditableGestureOverlay(canonicalPose, params.Gesture, state.ElapsedSeconds,
                                                params.GestureWeight, params.GestureSpeed);
                    canonicalPose.Sanitize();
                }
            }
            else if (activeSkill)
            {
                EvaluateSkillPreset(*activeSkill, params, state.ElapsedSeconds, canonicalPose);
            }
            else
            {
                state.Gait.EvaluateCurrent(mode, params, canonicalPose);
            }

            comp.ElapsedSeconds = state.ElapsedSeconds;
            comp.DurationSeconds = activeDuration;
            comp.ActivePhaseRadians = state.Gait.GetPhaseRadians();

            CollectSubtree(world, rootEntity, m_ParentIndex, m_Subtree);
            for (ECS::EntityHandle entity : m_Subtree)
            {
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
                state.LastMappedBones = binding.MappedBoneCount;
                comp.MappedBoneCount = state.LastMappedBones;

                InitPoseFromSkeletonRest(*skel, m_Pose);
                // Keep Hips local rest X/Z and apply procedural bounce offset cleanly relative to rest height.
                Animation::CanonicalHumanoidPose poseForSkel = canonicalPose;
                if (const std::uint32_t hipsIdx = binding.GetBoneIndex(Animation::HumanBone::Hips);
                    hipsIdx != Animation::kInvalidHumanBoneIndex && hipsIdx < m_Pose.BoneCount &&
                    poseForSkel.HasRootTranslation)
                {
                    const Mathematics::Vector3 deltaFromNom =
                        poseForSkel.RootTranslation - Mathematics::Vector3(0.0f, 0.96f, 0.0f);
                    const std::size_t hipsSlot = static_cast<std::size_t>(Animation::HumanBone::Hips);
                    poseForSkel.LocalPositions[hipsSlot] = m_Pose.Positions[hipsIdx] + deltaFromNom;
                    poseForSkel.HasPosition[hipsSlot] = 1u;
                    poseForSkel.SetRootTranslation(m_Pose.Positions[hipsIdx] + deltaFromNom);
                }

                Animation::CanonicalHumanoidPose::ApplyToAnimationPose(poseForSkel, binding, m_Pose);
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

void AjianMotionSystem::SetEntityClip(std::uint64_t worldId, ECS::EntityHandle entity, AjianMotionClip clip)
{
    std::lock_guard<std::mutex> lock(g_StateMutex);
    RuntimeState& state = g_States[EntityKey{worldId, entity.Bits()}];
    state.ClipSource = std::make_shared<AjianClipMotionSource>(std::move(clip));
    state.ElapsedSeconds = 0.0f;
}

void AjianMotionSystem::ClearEntityClip(std::uint64_t worldId, ECS::EntityHandle entity)
{
    std::lock_guard<std::mutex> lock(g_StateMutex);
    const auto it = g_States.find(EntityKey{worldId, entity.Bits()});
    if (it != g_States.end())
    {
        it->second.ClipSource.reset();
        it->second.ElapsedSeconds = 0.0f;
    }
}

bool AjianMotionSystem::GetRuntimeReadout(std::uint64_t worldId,
                                          ECS::EntityHandle entity,
                                          float& outPhaseRadians,
                                          float& outGestureTimeSeconds,
                                          std::uint32_t& outMappedBones)
{
    std::lock_guard<std::mutex> lock(g_StateMutex);
    const auto it = g_States.find(EntityKey{worldId, entity.Bits()});
    if (it == g_States.end())
        return false;
    outPhaseRadians = it->second.Gait.GetPhaseRadians();
    outGestureTimeSeconds = it->second.ElapsedSeconds;
    outMappedBones = it->second.LastMappedBones;
    return true;
}

void AjianMotionSystem::ReleaseEntity(std::uint64_t worldId, ECS::EntityHandle entity)
{
    std::lock_guard<std::mutex> lock(g_StateMutex);
    g_States.erase(EntityKey{worldId, entity.Bits()});
}

void AjianMotionSystem::ClearWorld(std::uint64_t worldId)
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

void AjianMotionSystem::ClearAll()
{
    std::lock_guard<std::mutex> lock(g_StateMutex);
    g_States.clear();
    g_BindingCache.clear();
}

} // namespace GameEngine::AjianMotion
