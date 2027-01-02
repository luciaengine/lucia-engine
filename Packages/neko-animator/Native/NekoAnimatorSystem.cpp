#include "NekoAnimatorSystem.h"
#include "NekoAnimatorComponent.h"

#include "Animation/HumanBone.h"
#include "Animation/Humanoid/CanonicalHumanoidPose.h"
#include "Animation/Humanoid/HumanoidImport.h"
#include "Animation/Humanoid/HumanoidNameMatcher.h"
#include "Animation/Humanoid/HumanoidRig.h"
#include "Animation/Skeleton/SkeletonData.h"
#include "Animation/Skeleton/SkeletonProfile.h"
#include "Components/Animation/SkeletonRef.h"
#include "Components/Transform.h"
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
#include <array>
#include <cmath>
#include <mutex>
#include <unordered_map>
#include <unordered_set>

namespace GameEngine::NekoAnimator
{
namespace
{

using Animation::HumanBone;
using Mathematics::Quaternion;
using Mathematics::Vector3;

constexpr float kMaxStepDt = 0.05f;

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
    bool Initialized = false;
    bool SeenThisFrame = false;
    NekoTimeline Timeline;
    NekoAnimatorEvaluator Evaluator;
    NekoLimbPinController PinController;
    Components::NekoAnimatorStatePreset LastPreset = Components::NekoAnimatorStatePreset::Idle;
    Animation::CanonicalHumanoidPose LastEvaluatedPose;
    float MaxPinErrorMeters = 0.0f;
    std::uint32_t LastMappedBones = 0u;
    std::uint32_t LastScrubSerial = 0u;
    std::uint32_t LastStepSerial = 0u;
    std::uint32_t LastAddKeySerial = 0u;
    std::uint32_t LastDeleteKeySerial = 0u;
};

std::mutex g_StateMutex;
std::unordered_map<EntityKey, RuntimeState, EntityKeyHash> g_States;
std::unordered_map<std::uint32_t, CachedBinding> g_BindingCache;

const char* PresetName(Components::NekoAnimatorStatePreset preset)
{
    switch (preset)
    {
    case Components::NekoAnimatorStatePreset::Idle: return "Idle";
    case Components::NekoAnimatorStatePreset::Alert: return "Alert";
    case Components::NekoAnimatorStatePreset::Wave: return "Wave";
    case Components::NekoAnimatorStatePreset::Crouch: return "Crouch";
    }
    return "Idle";
}

Quaternion EulerX(float deg)
{
    return Quaternion::FromAxisAngle(Vector3(1.0f, 0.0f, 0.0f), Mathematics::ToRadians(deg));
}

Quaternion EulerY(float deg)
{
    return Quaternion::FromAxisAngle(Vector3(0.0f, 1.0f, 0.0f), Mathematics::ToRadians(deg));
}

Quaternion EulerZ(float deg)
{
    return Quaternion::FromAxisAngle(Vector3(0.0f, 0.0f, 1.0f), Mathematics::ToRadians(deg));
}

void InitEvaluatorStates(RuntimeState& state, float breathAmpRad, float breathFreqHz)
{
    NekoAnimatorState idle;
    idle.Name = "Idle";
    idle.BasePose.Reset();
    idle.BasePose.SetRootTranslation(Vector3(0.0f, 0.96f, 0.0f));
    idle.BasePose.SetRotation(HumanBone::LeftUpperArm, EulerZ(72.0f));
    idle.BasePose.SetRotation(HumanBone::RightUpperArm, EulerZ(-72.0f));
    idle.BreathingAmplitudeRadians = breathAmpRad;
    idle.BreathingFrequencyHz = breathFreqHz;
    state.Evaluator.RegisterState(idle);

    NekoAnimatorState alert;
    alert.Name = "Alert";
    alert.BasePose.Reset();
    alert.BasePose.SetRootTranslation(Vector3(0.0f, 0.96f, 0.0f));
    alert.BasePose.SetRotation(HumanBone::Spine, EulerX(8.0f));
    alert.BasePose.SetRotation(HumanBone::Chest, EulerX(6.0f));
    alert.BasePose.SetRotation(HumanBone::LeftUpperArm, EulerZ(48.0f) * EulerX(-18.0f));
    alert.BasePose.SetRotation(HumanBone::RightUpperArm, EulerZ(-48.0f) * EulerX(-18.0f));
    alert.BasePose.SetRotation(HumanBone::LeftLowerArm, EulerX(-38.0f));
    alert.BasePose.SetRotation(HumanBone::RightLowerArm, EulerX(-38.0f));
    alert.BreathingAmplitudeRadians = breathAmpRad * 1.3f;
    alert.BreathingFrequencyHz = breathFreqHz * 1.35f;
    state.Evaluator.RegisterState(alert);

    NekoAnimatorState wave;
    wave.Name = "Wave";
    wave.BasePose.Reset();
    wave.BasePose.SetRootTranslation(Vector3(0.0f, 0.96f, 0.0f));
    wave.BasePose.SetRotation(HumanBone::LeftUpperArm, EulerZ(70.0f));
    wave.BasePose.SetRotation(HumanBone::RightUpperArm, EulerZ(-126.0f));
    wave.BasePose.SetRotation(HumanBone::RightLowerArm, EulerZ(-35.0f));
    wave.BasePose.SetRotation(HumanBone::Head, EulerY(10.0f));
    wave.BreathingAmplitudeRadians = breathAmpRad;
    wave.BreathingFrequencyHz = breathFreqHz;
    state.Evaluator.RegisterState(wave);

    NekoAnimatorState crouch;
    crouch.Name = "Crouch";
    crouch.BasePose.Reset();
    crouch.BasePose.SetRootTranslation(Vector3(0.0f, 0.72f, 0.0f));
    crouch.BasePose.SetRotation(HumanBone::Spine, EulerX(22.0f));
    crouch.BasePose.SetRotation(HumanBone::Chest, EulerX(14.0f));
    crouch.BasePose.SetRotation(HumanBone::Head, EulerX(-24.0f));
    crouch.BasePose.SetRotation(HumanBone::LeftUpperLeg, EulerX(-48.0f));
    crouch.BasePose.SetRotation(HumanBone::RightUpperLeg, EulerX(-48.0f));
    crouch.BasePose.SetRotation(HumanBone::LeftLowerLeg, EulerX(82.0f));
    crouch.BasePose.SetRotation(HumanBone::RightLowerLeg, EulerX(82.0f));
    crouch.BasePose.SetRotation(HumanBone::LeftFoot, EulerX(-32.0f));
    crouch.BasePose.SetRotation(HumanBone::RightFoot, EulerX(-32.0f));
    crouch.BasePose.SetRotation(HumanBone::LeftUpperArm, EulerZ(62.0f));
    crouch.BasePose.SetRotation(HumanBone::RightUpperArm, EulerZ(-62.0f));
    crouch.BreathingAmplitudeRadians = breathAmpRad * 1.15f;
    crouch.BreathingFrequencyHz = breathFreqHz;
    state.Evaluator.RegisterState(crouch);
}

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
            {HumanBone::LeftShoulder,  HumanBone::UpperChest,    {-0.05f, 0.10f, 0.0f},id, unit, {-1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}},
            {HumanBone::LeftUpperArm,  HumanBone::LeftShoulder,  {-0.13f, 0.0f, 0.0f}, id, unit, {-1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}},
            {HumanBone::LeftLowerArm,  HumanBone::LeftUpperArm,  {-0.28f, 0.0f, 0.0f}, id, unit, {-1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}},
            {HumanBone::LeftHand,      HumanBone::LeftLowerArm,  {-0.27f, 0.0f, 0.0f}, id, unit, {-1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}},
            {HumanBone::RightShoulder, HumanBone::UpperChest,    {0.05f, 0.10f, 0.0f}, id, unit, {1.0f, 0.0f, 0.0f},  {0.0f, 1.0f, 0.0f}},
            {HumanBone::RightUpperArm, HumanBone::RightShoulder, {0.13f, 0.0f, 0.0f},  id, unit, {1.0f, 0.0f, 0.0f},  {0.0f, 1.0f, 0.0f}},
            {HumanBone::RightLowerArm, HumanBone::RightUpperArm, {0.28f, 0.0f, 0.0f},  id, unit, {1.0f, 0.0f, 0.0f},  {0.0f, 1.0f, 0.0f}},
            {HumanBone::RightHand,     HumanBone::RightLowerArm, {0.27f, 0.0f, 0.0f},  id, unit, {1.0f, 0.0f, 0.0f},  {0.0f, 1.0f, 0.0f}},
            {HumanBone::LeftUpperLeg,  HumanBone::Hips,          {-0.10f, 0.0f, 0.0f}, id, unit, {0.0f, -1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}},
            {HumanBone::LeftLowerLeg,  HumanBone::LeftUpperLeg,  {0.0f, -0.45f, 0.0f}, id, unit, {0.0f, -1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}},
            {HumanBone::LeftFoot,      HumanBone::LeftLowerLeg,  {0.0f, -0.45f, 0.0f}, id, unit, {0.0f, 0.0f, 1.0f},  {0.0f, 1.0f, 0.0f}},
            {HumanBone::LeftToes,      HumanBone::LeftFoot,      {0.0f, -0.05f, 0.10f},id, unit, {0.0f, 0.0f, 1.0f},  {0.0f, 1.0f, 0.0f}},
            {HumanBone::RightUpperLeg, HumanBone::Hips,          {0.10f, 0.0f, 0.0f},  id, unit, {0.0f, -1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}},
            {HumanBone::RightLowerLeg, HumanBone::RightUpperLeg, {0.0f, -0.45f, 0.0f}, id, unit, {0.0f, -1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}},
            {HumanBone::RightFoot,     HumanBone::RightLowerLeg, {0.0f, -0.45f, 0.0f}, id, unit, {0.0f, 0.0f, 1.0f},  {0.0f, 1.0f, 0.0f}},
            {HumanBone::RightToes,     HumanBone::RightFoot,     {0.0f, -0.05f, 0.10f},id, unit, {0.0f, 0.0f, 1.0f},  {0.0f, 1.0f, 0.0f}},
        };
        profile.SetNameForTest("NekoHumanoidStandard");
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

void ComputeModelSpaceFK(const Animation::SkeletonData& skel,
                         const Animation::AnimationPose& pose,
                         std::vector<Vector3>& outPos,
                         std::vector<Quaternion>& outRot)
{
    const std::uint32_t n = skel.BoneCount;
    outPos.assign(n, Vector3(0.0f, 0.0f, 0.0f));
    outRot.assign(n, Quaternion::Identity());
    std::vector<std::uint8_t> done(n, 0u);

    auto solve = [&](auto&& self, std::uint32_t idx) -> void {
        if (idx >= n || done[idx])
            return;
        const std::int32_t p = idx < skel.Parent.size() ? skel.Parent[idx] : -1;
        if (p >= 0 && static_cast<std::uint32_t>(p) < n)
        {
            const auto pu = static_cast<std::uint32_t>(p);
            self(self, pu);
            outPos[idx] = outPos[pu] + outRot[pu].Rotate(pose.Positions[idx]);
            outRot[idx] = (outRot[pu] * pose.Rotations[idx]).Normalized();
        }
        else
        {
            outPos[idx] = pose.Positions[idx];
            outRot[idx] = pose.Rotations[idx].Normalized();
        }
        done[idx] = 1u;
    };

    for (std::uint32_t i = 0; i < n; ++i)
        solve(solve, i);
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

struct LimbChainBones
{
    NekoLimbId Id;
    HumanBone Upper;
    HumanBone Lower;
    HumanBone End;
    Vector3 LocalPoleHint;
};

constexpr std::array<LimbChainBones, 4> kLimbChains = {{
    {NekoLimbId::LeftArm, HumanBone::LeftUpperArm, HumanBone::LeftLowerArm, HumanBone::LeftHand, {-0.4f, -0.3f, -0.7f}},
    {NekoLimbId::RightArm, HumanBone::RightUpperArm, HumanBone::RightLowerArm, HumanBone::RightHand, {0.4f, -0.3f, -0.7f}},
    {NekoLimbId::LeftLeg, HumanBone::LeftUpperLeg, HumanBone::LeftLowerLeg, HumanBone::LeftFoot, {0.0f, 0.0f, 1.0f}},
    {NekoLimbId::RightLeg, HumanBone::RightUpperLeg, HumanBone::RightLowerLeg, HumanBone::RightFoot, {0.0f, 0.0f, 1.0f}},
}};

} // namespace

NekoAnimatorSystem::NekoAnimatorSystem(Engine::Renderer::RenderServices* renderServices)
    : m_RenderServices(renderServices)
{
}

bool NekoAnimatorSystem::HasScheduledWork(ECS::World& world)
{
    {
        std::lock_guard<std::mutex> lock(g_StateMutex);
        if (!g_States.empty())
            return true;
    }
    return world.Query<ECS::Read<Components::NekoAnimator>>().Count() != 0u;
}

void NekoAnimatorSystem::Update(ECS::World& world, float32 deltaTime)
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

    std::vector<Vector3> fkPos;
    std::vector<Quaternion> fkRot;

    world.Query<ECS::Read<Components::NekoAnimator>>().Each(
        [&](ECS::EntityHandle rootEntity, const Components::NekoAnimator& comp)
        {
            if (!comp.Enabled || !ECS::Entity(&world, rootEntity).IsEnabled<Components::NekoAnimator>())
                return;

            RuntimeState& state = g_States[EntityKey{worldId, rootEntity.Bits()}];
            state.SeenThisFrame = true;

            const float breathAmpRad = Mathematics::ToRadians(std::clamp(comp.BreathingAmplitudeDegrees, 0.0f, 20.0f));
            const float breathFreqHz = std::clamp(comp.BreathingFrequencyHz, 0.0f, 2.0f);
            if (!state.Initialized)
            {
                state.Timeline.SeedDefaultLoopKeyframes();
                InitEvaluatorStates(state, breathAmpRad, breathFreqHz);
                state.LastPreset = comp.StatePreset;
                state.Evaluator.TransitionTo(PresetName(comp.StatePreset), 0.0f);
                state.PinController.Reset();
                state.Initialized = true;
            }
            else
            {
                InitEvaluatorStates(state, breathAmpRad, breathFreqHz);
            }

            if (comp.StatePreset != state.LastPreset)
            {
                state.Evaluator.TransitionTo(PresetName(comp.StatePreset),
                                             std::clamp(comp.CrossFadeDuration, 0.0f, 3.0f));
                state.LastPreset = comp.StatePreset;
            }

            state.Timeline.SetLooping(comp.Looping);
            state.Timeline.SetPlaying(comp.Playing);
            state.Timeline.SetFrameRate(comp.FrameRate);
            if (comp.ScrubSerial != state.LastScrubSerial)
            {
                state.LastScrubSerial = comp.ScrubSerial;
                state.Timeline.SetCurrentTime(comp.ScrubTimeSeconds);
            }
            if (comp.StepSerial != state.LastStepSerial)
            {
                state.LastStepSerial = comp.StepSerial;
                state.Timeline.StepFrames(comp.StepFramesDelta);
            }
            if (comp.AddKeyframeSerial != state.LastAddKeySerial)
            {
                state.LastAddKeySerial = comp.AddKeyframeSerial;
                state.Timeline.AddKeyframe(state.Timeline.GetCurrentTime(), state.LastEvaluatedPose);
            }
            if (comp.DeleteKeyframeSerial != state.LastDeleteKeySerial)
            {
                state.LastDeleteKeySerial = comp.DeleteKeyframeSerial;
                state.Timeline.RemoveKeyframeNearest(state.Timeline.GetCurrentTime(), 0.5f);
            }
            state.Timeline.Advance(dt, comp.TimelineSpeed);
            state.Evaluator.Advance(dt);

            NekoProceduralParameters proc;
            proc.HeadYawRadians = Mathematics::ToRadians(comp.HeadYawDegrees);
            proc.HeadPitchRadians = Mathematics::ToRadians(comp.HeadPitchDegrees);
            proc.SpineLeanRadians = Mathematics::ToRadians(comp.SpineLeanDegrees);
            state.Evaluator.SetProceduralParameters(proc);

            Animation::CanonicalHumanoidPose timelinePose;
            const bool hasTimeline = state.Timeline.EvaluateCurrent(timelinePose);
            Animation::CanonicalHumanoidPose statePose;
            state.Evaluator.Evaluate(statePose);

            Animation::CanonicalHumanoidPose blended;
            if (hasTimeline)
                Animation::CanonicalHumanoidPose::Blend(timelinePose, statePose, 0.35f, blended);
            else
                blended = statePose;

            state.LastEvaluatedPose = blended;

            state.PinController.SetPinRequested(NekoLimbId::LeftLeg, comp.PinLeftFoot);
            state.PinController.SetPinRequested(NekoLimbId::RightLeg, comp.PinRightFoot);
            state.PinController.SetPinRequested(NekoLimbId::LeftArm, comp.PinLeftHand);
            state.PinController.SetPinRequested(NekoLimbId::RightArm, comp.PinRightHand);

            const auto* rootXf = world.GetComponent<Components::Transform>(rootEntity);
            const Vector3 entityPos = rootXf ? Vector3(static_cast<float>(rootXf->Position.X),
                                                       static_cast<float>(rootXf->Position.Y),
                                                       static_cast<float>(rootXf->Position.Z))
                                             : Vector3(0.0f, 0.0f, 0.0f);
            const Quaternion entityRot = rootXf ? rootXf->GetRotation() : Quaternion::Identity();
            const Quaternion invEntityRot = entityRot.Conjugated();

            const std::array<Vector3, 4> offsets = {{
                {comp.LeftHandOffset[0], comp.LeftHandOffset[1], comp.LeftHandOffset[2]},
                {comp.RightHandOffset[0], comp.RightHandOffset[1], comp.RightHandOffset[2]},
                {comp.LeftFootOffset[0], comp.LeftFootOffset[1], comp.LeftFootOffset[2]},
                {comp.RightFootOffset[0], comp.RightFootOffset[1], comp.RightFootOffset[2]},
            }};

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

                InitPoseFromRest(*skel, m_Pose);
                Animation::CanonicalHumanoidPose poseForSkel = blended;
                if (const std::uint32_t hipsIdx = binding.GetBoneIndex(HumanBone::Hips);
                    hipsIdx != Animation::kInvalidHumanBoneIndex && hipsIdx < m_Pose.BoneCount &&
                    poseForSkel.HasRootTranslation)
                {
                    const Vector3 delta = poseForSkel.RootTranslation - Vector3(0.0f, 0.96f, 0.0f);
                    const std::size_t hipsSlot = static_cast<std::size_t>(HumanBone::Hips);
                    poseForSkel.LocalPositions[hipsSlot] = m_Pose.Positions[hipsIdx] + delta;
                    poseForSkel.HasPosition[hipsSlot] = 1u;
                    poseForSkel.SetRootTranslation(m_Pose.Positions[hipsIdx] + delta);
                }

                Animation::CanonicalHumanoidPose::ApplyToAnimationPose(poseForSkel, binding, m_Pose);
                ComputeModelSpaceFK(*skel, m_Pose, fkPos, fkRot);

                std::array<Vector3, 4> worldEnds{};
                for (std::size_t li = 0; li < kLimbChains.size(); ++li)
                {
                    const std::uint32_t endIdx = binding.GetBoneIndex(kLimbChains[li].End);
                    if (endIdx != Animation::kInvalidHumanBoneIndex && endIdx < fkPos.size())
                        worldEnds[li] = entityPos + entityRot.Rotate(fkPos[endIdx]);
                }

                state.PinController.Update(dt, comp.PinBlendRate, worldEnds);

                float maxErr = 0.0f;
                for (std::size_t li = 0; li < kLimbChains.size(); ++li)
                {
                    const LimbChainBones& chain = kLimbChains[li];
                    const std::uint32_t upperIdx = binding.GetBoneIndex(chain.Upper);
                    const std::uint32_t lowerIdx = binding.GetBoneIndex(chain.Lower);
                    const std::uint32_t endIdx = binding.GetBoneIndex(chain.End);
                    if (upperIdx == Animation::kInvalidHumanBoneIndex ||
                        lowerIdx == Animation::kInvalidHumanBoneIndex ||
                        endIdx == Animation::kInvalidHumanBoneIndex ||
                        upperIdx >= fkPos.size() || lowerIdx >= fkPos.size() || endIdx >= fkPos.size())
                    {
                        continue;
                    }

                    Vector3 targetWorld{};
                    float weight = 0.0f;
                    if (!state.PinController.ResolveTarget(chain.Id, worldEnds[li], offsets[li], targetWorld, weight))
                        continue;

                    const Vector3 targetModel = invEntityRot.Rotate(targetWorld - entityPos);
                    NekoTwoBoneIKInput ikIn;
                    ikIn.RootPos = fkPos[upperIdx];
                    ikIn.MidPos = fkPos[lowerIdx];
                    ikIn.EndPos = fkPos[endIdx];
                    ikIn.TargetPos = targetModel;
                    ikIn.PoleWorldPos = fkPos[lowerIdx] + chain.LocalPoleHint * 0.5f;
                    ikIn.UpperLength = (fkPos[lowerIdx] - fkPos[upperIdx]).Length();
                    ikIn.LowerLength = (fkPos[endIdx] - fkPos[lowerIdx]).Length();
                    ikIn.BlendWeight = weight;

                    const NekoTwoBoneIKResult ikRes = SolveTwoBoneIK(ikIn);
                    maxErr = std::max(maxErr, ikRes.ReachErrorMeters);

                    const std::int32_t parentIdx = (upperIdx < skel->Parent.size()) ? skel->Parent[upperIdx] : -1;
                    const Quaternion parentWorldRot =
                        (parentIdx >= 0 && static_cast<std::uint32_t>(parentIdx) < fkRot.size())
                            ? fkRot[static_cast<std::uint32_t>(parentIdx)]
                            : Quaternion::Identity();
                    const Quaternion newUpperWorldRot = (ikRes.UpperDeltaWorld * fkRot[upperIdx]).Normalized();
                    m_Pose.Rotations[upperIdx] = (parentWorldRot.Conjugated() * newUpperWorldRot).Normalized();

                    const Quaternion newLowerWorldRot =
                        (ikRes.LowerDeltaWorld * ikRes.UpperDeltaWorld * fkRot[lowerIdx]).Normalized();
                    m_Pose.Rotations[lowerIdx] = (newUpperWorldRot.Conjugated() * newLowerWorldRot).Normalized();
                }
                state.MaxPinErrorMeters = maxErr;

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

bool NekoAnimatorSystem::GetEntityReadout(std::uint64_t worldId, ECS::EntityHandle entity, NekoEntityReadout& outReadout)
{
    std::lock_guard<std::mutex> lock(g_StateMutex);
    const auto it = g_States.find(EntityKey{worldId, entity.Bits()});
    if (it == g_States.end() || !it->second.Initialized)
        return false;
    outReadout.CurrentTime = it->second.Timeline.GetCurrentTime();
    outReadout.Duration = it->second.Timeline.GetDurationSeconds();
    outReadout.KeyframeCount = it->second.Timeline.GetKeyframeCount();
    outReadout.MaxPinErrorMeters = it->second.MaxPinErrorMeters;
    outReadout.MappedBones = it->second.LastMappedBones;
    outReadout.ActiveState = std::string(it->second.Evaluator.GetCurrentStateName());
    return true;
}

void NekoAnimatorSystem::AddKeyframeAtCurrent(std::uint64_t worldId, ECS::EntityHandle entity)
{
    std::lock_guard<std::mutex> lock(g_StateMutex);
    const auto it = g_States.find(EntityKey{worldId, entity.Bits()});
    if (it == g_States.end() || !it->second.Initialized)
        return;
    it->second.Timeline.AddKeyframe(it->second.Timeline.GetCurrentTime(), it->second.LastEvaluatedPose);
}

void NekoAnimatorSystem::DeleteKeyframeNearest(std::uint64_t worldId, ECS::EntityHandle entity)
{
    std::lock_guard<std::mutex> lock(g_StateMutex);
    const auto it = g_States.find(EntityKey{worldId, entity.Bits()});
    if (it == g_States.end() || !it->second.Initialized)
        return;
    it->second.Timeline.RemoveKeyframeNearest(it->second.Timeline.GetCurrentTime(), 0.5f);
}

void NekoAnimatorSystem::StepEntityFrames(std::uint64_t worldId, ECS::EntityHandle entity, int deltaFrames)
{
    std::lock_guard<std::mutex> lock(g_StateMutex);
    const auto it = g_States.find(EntityKey{worldId, entity.Bits()});
    if (it == g_States.end() || !it->second.Initialized)
        return;
    it->second.Timeline.StepFrames(deltaFrames);
}

void NekoAnimatorSystem::SetEntityScrubTime(std::uint64_t worldId, ECS::EntityHandle entity, float timeSeconds)
{
    std::lock_guard<std::mutex> lock(g_StateMutex);
    const auto it = g_States.find(EntityKey{worldId, entity.Bits()});
    if (it == g_States.end() || !it->second.Initialized)
        return;
    it->second.Timeline.SetCurrentTime(timeSeconds);
}

void NekoAnimatorSystem::ResetEntityTimeline(std::uint64_t worldId, ECS::EntityHandle entity)
{
    std::lock_guard<std::mutex> lock(g_StateMutex);
    const auto it = g_States.find(EntityKey{worldId, entity.Bits()});
    if (it == g_States.end() || !it->second.Initialized)
        return;
    it->second.Timeline.SeedDefaultLoopKeyframes();
}

void NekoAnimatorSystem::ReleaseEntity(std::uint64_t worldId, ECS::EntityHandle entity)
{
    std::lock_guard<std::mutex> lock(g_StateMutex);
    g_States.erase(EntityKey{worldId, entity.Bits()});
}

void NekoAnimatorSystem::ClearWorld(std::uint64_t worldId)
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

void NekoAnimatorSystem::ClearAll()
{
    std::lock_guard<std::mutex> lock(g_StateMutex);
    g_States.clear();
    g_BindingCache.clear();
}

} // namespace GameEngine::NekoAnimator
