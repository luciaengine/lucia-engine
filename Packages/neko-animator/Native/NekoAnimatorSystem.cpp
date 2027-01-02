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
#include "Mathematics/Interpolation.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <unordered_map>
#include <unordered_set>

namespace GameEngine::NekoAnimator
{
namespace
{

using Animation::CanonicalHumanoidPose;
using Animation::HumanBone;
using Mathematics::Quaternion;
using Mathematics::Vector3;

constexpr float kMaxStepDt = 0.05f;
constexpr float kMissErrorThresholdMeters = 0.02f;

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
    Components::NekoEasingMode LastEasing = Components::NekoEasingMode::EaseInOut;
    int LastClipLengthFrames = 72;
    int SelectedBoneIndex = 0;
    bool JointLimitsEnabled = true;

    CanonicalHumanoidPose LastEvaluatedPose;
    CanonicalHumanoidPose ManualOffsetsPose;
    bool HasManualOffsets = false;
    Vector3 HipsOffsetMeters{0.0f, 0.0f, 0.0f};

    CanonicalHumanoidPose CopiedPose;
    bool HasCopiedPose = false;

    std::array<NekoJointLimit, kNekoCanonicalBoneCount> JointLimits{};
    std::array<NekoSpringConfig, kNekoCanonicalBoneCount> SpringConfigs{};
    std::array<NekoSpringRuntime, kNekoCanonicalBoneCount> SpringRuntimes{};
    std::array<NekoHelperBoneConfig, kNekoCanonicalBoneCount> HelperConfigs{};

    bool CustomIkEnabled = false;
    HumanBone CustomIkEndBone = HumanBone::None;
    Vector3 CustomIkTargetOffset{0.0f, 0.0f, 0.0f};

    std::string ReferencePicturePath;
    NekoGizmoSnapshot LastGizmoSnapshot{};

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

void CopyCString(char* dst, std::size_t cap, std::string_view src)
{
    if (!dst || cap == 0u)
        return;
    const std::size_t n = std::min(src.size(), cap - 1u);
    if (n > 0u)
        std::memcpy(dst, src.data(), n);
    dst[n] = '\0';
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

void InitRuntimeDefaults(RuntimeState& state)
{
    const auto& table = GetNekoBoneTable();
    for (std::size_t i = 0; i < table.size(); ++i)
    {
        state.JointLimits[i] = GetDefaultJointLimit(table[i].Bone);
        state.SpringConfigs[i] = NekoSpringConfig{};
        state.SpringRuntimes[i].Reset();
    }
    state.HelperConfigs = BuildDefaultHelperConfigs(false);
    state.ManualOffsetsPose.Reset();
    state.HasManualOffsets = false;
    state.HipsOffsetMeters = {0.0f, 0.0f, 0.0f};
    state.CopiedPose.Reset();
    state.HasCopiedPose = false;
    state.CustomIkEnabled = false;
    state.CustomIkEndBone = HumanBone::None;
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

// Preserves the upright humanoid profile and coordinate conventions verified by unit tests.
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

std::uint32_t ComputeSpringMask(const RuntimeState& state)
{
    std::uint32_t mask = 0u;
    for (std::size_t i = 0; i < kNekoCanonicalBoneCount; ++i)
    {
        if (state.SpringConfigs[i].Enabled)
            mask |= (1u << static_cast<std::uint32_t>(i));
    }
    return mask;
}

std::uint32_t ComputeHelperMask(const RuntimeState& state)
{
    std::uint32_t mask = 0u;
    for (std::size_t i = 0; i < kNekoCanonicalBoneCount; ++i)
    {
        if (state.HelperConfigs[i].Enabled)
            mask |= (1u << static_cast<std::uint32_t>(i));
    }
    return mask;
}

std::uint8_t CountBits(std::uint32_t mask)
{
    std::uint8_t count = 0u;
    while (mask != 0u)
    {
        count = static_cast<std::uint8_t>(count + (mask & 1u));
        mask >>= 1u;
    }
    return count;
}

RuntimeState* FindInitializedState(std::uint64_t worldId, ECS::EntityHandle entity)
{
    const auto it = g_States.find(EntityKey{worldId, entity.Bits()});
    if (it == g_States.end() || !it->second.Initialized)
        return nullptr;
    return &it->second;
}

RuntimeState& EnsureState(std::uint64_t worldId, ECS::EntityHandle entity)
{
    RuntimeState& state = g_States[EntityKey{worldId, entity.Bits()}];
    if (!state.Initialized)
    {
        InitRuntimeDefaults(state);
        state.Timeline.SeedDefaultLoopKeyframes();
        InitEvaluatorStates(state, Mathematics::ToRadians(2.4f), 0.30f);
        state.Evaluator.TransitionTo("Idle", 0.0f);
        state.PinController.Reset();
        state.Initialized = true;
    }
    return state;
}

void FillReadoutLocked(const RuntimeState& s, NekoEntityReadout& out)
{
    out.CurrentTime = s.Timeline.GetCurrentTime();
    out.Duration = s.Timeline.GetDurationSeconds();
    out.CurrentFrame = s.Timeline.GetCurrentFrame();
    out.TotalFrames = s.Timeline.GetClipLengthFrames();
    out.FrameRate = s.Timeline.GetFrameRate();
    out.KeyframeCount = s.Timeline.GetKeyframeCount();
    out.KeyframeFrames = s.Timeline.GetKeyframeFrames();
    out.MaxPinErrorMeters = s.MaxPinErrorMeters;
    out.MappedBones = s.LastMappedBones;
    out.ActiveState = std::string(s.Evaluator.GetCurrentStateName());

    for (std::size_t i = 0; i < 4u; ++i)
    {
        const NekoLimbPinState& ps = s.PinController.GetState(static_cast<NekoLimbId>(i));
        out.LimbIkEnabled[i] = ps.IkEnabled;
        out.LimbPinned[i] = ps.Pinned;
        out.LimbPinLockRot[i] = ps.LockRotation;
        out.LimbPinEaseFrames[i] = ps.EaseFrames;
        out.LimbMissed[i] = ps.Missed;
        out.LimbReachErrorMeters[i] = ps.LastReachErrorMeters;
    }

    out.SpringCanonicalMask = ComputeSpringMask(s);
    out.HelperCanonicalMask = ComputeHelperMask(s);
    out.SelectedBoneIndex = std::clamp(s.SelectedBoneIndex, 0, static_cast<int>(kNekoCanonicalBoneCount) - 1);
    const HumanBone selBone = NekoHumanBoneFromIndex(out.SelectedBoneIndex);
    out.SelectedBoneEulerDeg = (selBone != HumanBone::None)
                                   ? NekoQuatToEulerDegrees(s.LastEvaluatedPose.GetRotation(selBone))
                                   : Vector3(0.0f, 0.0f, 0.0f);
    out.HipsOffsetMeters = s.HipsOffsetMeters;
    out.HasCopiedPose = s.HasCopiedPose;
    out.CustomIkEnabled = s.CustomIkEnabled;
    out.CustomIkCanonicalBone = NekoBoneIndexFromHumanBone(s.CustomIkEndBone);
    out.ReferencePicturePath = s.ReferencePicturePath;
}

// Cross-module VTable trampolines.
bool VTableGetReadoutPod(std::uint64_t worldId, ECS::EntityHandle entity, NekoEntityReadoutPod* outPod)
{
    if (!outPod)
        return false;
    NekoEntityReadout r;
    if (!NekoAnimatorSystem::GetEntityReadout(worldId, entity, r))
        return false;

    *outPod = NekoEntityReadoutPod{};
    outPod->CurrentTime = r.CurrentTime;
    outPod->Duration = r.Duration;
    outPod->CurrentFrame = r.CurrentFrame;
    outPod->TotalFrames = r.TotalFrames;
    outPod->FrameRate = r.FrameRate;
    outPod->KeyframeCount = static_cast<std::uint32_t>(r.KeyframeCount);
    outPod->MappedBones = r.MappedBones;
    outPod->MaxPinErrorMeters = r.MaxPinErrorMeters;
    outPod->LimbIkEnabled = r.LimbIkEnabled;
    outPod->LimbPinned = r.LimbPinned;
    outPod->LimbPinLockRot = r.LimbPinLockRot;
    outPod->LimbPinEaseFrames = r.LimbPinEaseFrames;
    outPod->LimbMissed = r.LimbMissed;
    outPod->LimbReachErrorMeters = r.LimbReachErrorMeters;
    outPod->SpringCanonicalMask = r.SpringCanonicalMask;
    outPod->HelperCanonicalMask = r.HelperCanonicalMask;
    outPod->SelectedBoneIndex = r.SelectedBoneIndex;
    outPod->SelectedBoneEulerDeg = r.SelectedBoneEulerDeg;
    outPod->HipsOffsetMeters = r.HipsOffsetMeters;
    outPod->HasCopiedPose = r.HasCopiedPose;
    outPod->CustomIkEnabled = r.CustomIkEnabled;
    outPod->CustomIkCanonicalBone = r.CustomIkCanonicalBone;
    const std::size_t kCount = std::min(r.KeyframeFrames.size(), NekoEntityReadoutPod::kMaxKeyframeSlots);
    outPod->KeyframeFrameCount = static_cast<std::uint32_t>(kCount);
    for (std::size_t i = 0; i < kCount; ++i)
        outPod->KeyframeFrames[i] = r.KeyframeFrames[i];
    CopyCString(outPod->ActiveState, sizeof(outPod->ActiveState), r.ActiveState);
    CopyCString(outPod->ReferencePicturePath, sizeof(outPod->ReferencePicturePath), r.ReferencePicturePath);
    return true;
}

bool VTableGetGizmoSnapshot(std::uint64_t worldId, ECS::EntityHandle entity, NekoGizmoSnapshot* outSnap)
{
    if (!outSnap)
        return false;
    return NekoAnimatorSystem::GetEntityGizmoSnapshot(worldId, entity, *outSnap);
}

void VTableSetBoneEuler(std::uint64_t worldId, ECS::EntityHandle entity, HumanBone bone, Vector3 eulerDeg, bool autoKey)
{
    NekoAnimatorSystem::SetBoneLocalEulerDegrees(worldId, entity, bone, eulerDeg, autoKey);
}

bool VTableGetBoneEuler(std::uint64_t worldId, ECS::EntityHandle entity, HumanBone bone, Vector3* outEulerDeg)
{
    if (!outEulerDeg)
        return false;
    return NekoAnimatorSystem::GetBoneLocalEulerDegrees(worldId, entity, bone, *outEulerDeg);
}

void VTableSetHipsOffset(std::uint64_t worldId, ECS::EntityHandle entity, Vector3 offsetMeters, bool autoKey)
{
    NekoAnimatorSystem::SetHipsOffset(worldId, entity, offsetMeters, autoKey);
}

void VTableSetJointLimit(std::uint64_t worldId, ECS::EntityHandle entity, HumanBone bone, NekoJointLimit limit)
{
    NekoAnimatorSystem::SetJointLimit(worldId, entity, bone, limit);
}

bool VTableGetJointLimit(std::uint64_t worldId, ECS::EntityHandle entity, HumanBone bone, NekoJointLimit* outLimit)
{
    if (!outLimit)
        return false;
    return NekoAnimatorSystem::GetJointLimit(worldId, entity, bone, *outLimit);
}

void VTableSetBoneSpring(std::uint64_t worldId, ECS::EntityHandle entity, HumanBone bone, NekoSpringConfig cfg)
{
    NekoAnimatorSystem::SetBoneSpring(worldId, entity, bone, cfg);
}

bool VTableGetBoneSpring(std::uint64_t worldId, ECS::EntityHandle entity, HumanBone bone, NekoSpringConfig* outCfg)
{
    if (!outCfg)
        return false;
    return NekoAnimatorSystem::GetBoneSpring(worldId, entity, bone, *outCfg);
}

void VTableSetBoneHelper(std::uint64_t worldId, ECS::EntityHandle entity, HumanBone bone, NekoHelperBoneConfig cfg)
{
    NekoAnimatorSystem::SetBoneHelper(worldId, entity, bone, cfg);
}

bool VTableGetBoneHelper(std::uint64_t worldId, ECS::EntityHandle entity, HumanBone bone, NekoHelperBoneConfig* outCfg)
{
    if (!outCfg)
        return false;
    return NekoAnimatorSystem::GetBoneHelper(worldId, entity, bone, *outCfg);
}

bool VTableApplyActionTool(std::uint64_t worldId, ECS::EntityHandle entity,
                           const NekoActionRequestPod* req,
                           int* outResultFrame, float* outPeakSpeed,
                           char* outMessage, std::size_t messageCap)
{
    if (!req)
        return false;
    NekoActionParams params;
    params.Tool = req->Tool;
    params.BodyPart = req->BodyPart;
    params.RangeStartFrame = req->RangeStartFrame;
    params.RangeEndFrame = req->RangeEndFrame;
    params.Amount = req->Amount;
    params.SpinAxis = req->SpinAxis;
    params.TrackBone = req->TrackBone;

    const NekoActionResult res = NekoAnimatorSystem::ApplyEntityActionTool(worldId, entity, params);
    if (outResultFrame)
        *outResultFrame = res.ResultFrame;
    if (outPeakSpeed)
        *outPeakSpeed = res.PeakSpeedMetersPerSec;
    CopyCString(outMessage, messageCap, res.Message);
    return res.Success;
}

bool VTableExportBvhToPath(std::uint64_t worldId, ECS::EntityHandle entity,
                           const char* filePath, char* outMessage, std::size_t messageCap)
{
    if (!filePath || filePath[0] == '\0')
        return false;
    std::string bvh;
    if (!NekoAnimatorSystem::ExportEntityClipBvh(worldId, entity, bvh))
    {
        CopyCString(outMessage, messageCap, "No active clip keyframes to export.");
        return false;
    }
    const std::filesystem::path p(filePath);
    std::error_code ec;
    std::filesystem::create_directories(p.parent_path(), ec);
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    if (!out.is_open())
    {
        CopyCString(outMessage, messageCap, "Could not open BVH export path for writing.");
        return false;
    }
    out.write(bvh.data(), static_cast<std::streamsize>(bvh.size()));
    CopyCString(outMessage, messageCap, "Exported BVH to " + p.string());
    return true;
}

bool VTableExportJsonToPath(std::uint64_t worldId, ECS::EntityHandle entity,
                            const char* filePath, char* outMessage, std::size_t messageCap)
{
    if (!filePath || filePath[0] == '\0')
        return false;
    std::string json;
    if (!NekoAnimatorSystem::ExportEntityClipJson(worldId, entity, json))
    {
        CopyCString(outMessage, messageCap, "No active clip keyframes to export.");
        return false;
    }
    const std::filesystem::path p(filePath);
    std::error_code ec;
    std::filesystem::create_directories(p.parent_path(), ec);
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    if (!out.is_open())
    {
        CopyCString(outMessage, messageCap, "Could not open JSON export path for writing.");
        return false;
    }
    out.write(json.data(), static_cast<std::streamsize>(json.size()));
    CopyCString(outMessage, messageCap, "Exported JSON clip to " + p.string());
    return true;
}

bool VTableImportJsonFromPath(std::uint64_t worldId, ECS::EntityHandle entity,
                              const char* filePath, char* outMessage, std::size_t messageCap)
{
    if (!filePath || filePath[0] == '\0')
        return false;
    std::ifstream in(filePath, std::ios::binary);
    if (!in.is_open())
    {
        CopyCString(outMessage, messageCap, "Could not open JSON clip file.");
        return false;
    }
    std::ostringstream oss;
    oss << in.rdbuf();
    std::string err;
    if (!NekoAnimatorSystem::ImportEntityClipJson(worldId, entity, oss.str(), &err))
    {
        CopyCString(outMessage, messageCap, err.empty() ? "JSON import failed." : err);
        return false;
    }
    CopyCString(outMessage, messageCap, std::string("Imported JSON clip from ") + filePath);
    return true;
}

bool VTableImportBvhFromPath(std::uint64_t worldId, ECS::EntityHandle entity,
                             const char* filePath, char* outMessage, std::size_t messageCap)
{
    if (!filePath || filePath[0] == '\0')
        return false;
    std::ifstream in(filePath, std::ios::binary);
    if (!in.is_open())
    {
        CopyCString(outMessage, messageCap, "Could not open BVH file.");
        return false;
    }
    std::ostringstream oss;
    oss << in.rdbuf();
    std::string err;
    if (!NekoAnimatorSystem::ImportEntityClipBvh(worldId, entity, oss.str(), &err))
    {
        CopyCString(outMessage, messageCap, err.empty() ? "BVH import failed." : err);
        return false;
    }
    CopyCString(outMessage, messageCap, std::string("Imported BVH clip from ") + filePath);
    return true;
}

void VTableSetRefPath(std::uint64_t worldId, ECS::EntityHandle entity, const char* path)
{
    NekoAnimatorSystem::SetReferencePicturePath(worldId, entity, path ? std::string_view(path) : std::string_view{});
}

} // namespace

const NekoAnimatorRuntimeVTable* NekoAnimatorSystem::GetRuntimeVTable()
{
    static const NekoAnimatorRuntimeVTable kVTable = []() {
        NekoAnimatorRuntimeVTable t;
        t.Version = 1u;
        t.GetReadoutPod = &VTableGetReadoutPod;
        t.GetGizmoSnapshot = &VTableGetGizmoSnapshot;
        t.AddKeyframeAtCurrent = &NekoAnimatorSystem::AddKeyframeAtCurrent;
        t.DeleteKeyframeNearest = &NekoAnimatorSystem::DeleteKeyframeNearest;
        t.StepFrames = &NekoAnimatorSystem::StepEntityFrames;
        t.SetScrubTime = &NekoAnimatorSystem::SetEntityScrubTime;
        t.SetCurrentFrame = &NekoAnimatorSystem::SetEntityCurrentFrame;
        t.JumpFirstFrame = &NekoAnimatorSystem::JumpEntityFirstFrame;
        t.JumpLastFrame = &NekoAnimatorSystem::JumpEntityLastFrame;
        t.JumpPrevKey = &NekoAnimatorSystem::JumpEntityPrevKey;
        t.JumpNextKey = &NekoAnimatorSystem::JumpEntityNextKey;
        t.ResetTimeline = &NekoAnimatorSystem::ResetEntityTimeline;
        t.SetClipLengthFrames = &NekoAnimatorSystem::SetEntityClipLengthFrames;
        t.SetEasingMode = &NekoAnimatorSystem::SetEntityEasingMode;
        t.CopyCurrentPose = &NekoAnimatorSystem::CopyEntityPose;
        t.PasteCopiedPose = &NekoAnimatorSystem::PasteEntityPose;
        t.RemoveLimbPin = &NekoAnimatorSystem::RemoveLimbPin;
        t.ToggleCustomIkChain = &NekoAnimatorSystem::ToggleCustomIkChain;
        t.SetBoneLocalEulerDegrees = &VTableSetBoneEuler;
        t.GetBoneLocalEulerDegrees = &VTableGetBoneEuler;
        t.SetHipsOffset = &VTableSetHipsOffset;
        t.ResetBone = &NekoAnimatorSystem::ResetBone;
        t.ResetPose = &NekoAnimatorSystem::ResetPose;
        t.MirrorPose = &NekoAnimatorSystem::MirrorPose;
        t.SetJointLimit = &VTableSetJointLimit;
        t.GetJointLimit = &VTableGetJointLimit;
        t.SetBoneSpring = &VTableSetBoneSpring;
        t.GetBoneSpring = &VTableGetBoneSpring;
        t.ResetBoneSprings = &NekoAnimatorSystem::ResetBoneSprings;
        t.SetBoneHelper = &VTableSetBoneHelper;
        t.GetBoneHelper = &VTableGetBoneHelper;
        t.ApplyDefaultHelperBones = &NekoAnimatorSystem::ApplyDefaultHelperBones;
        t.ApplyActionTool = &VTableApplyActionTool;
        t.ExportClipBvhToPath = &VTableExportBvhToPath;
        t.ExportClipJsonToPath = &VTableExportJsonToPath;
        t.ImportClipJsonFromPath = &VTableImportJsonFromPath;
        t.ImportClipBvhFromPath = &VTableImportBvhFromPath;
        t.SetReferencePicturePath = &VTableSetRefPath;
        return t;
    }();
    return &kVTable;
}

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

    struct PendingBridge
    {
        ECS::EntityHandle Entity{};
        Components::NekoAnimatorRuntimeBridge Bridge{};
    };
    std::vector<PendingBridge> pendingBridges;

    {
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
                    InitRuntimeDefaults(state);
                    state.Timeline.SeedDefaultLoopKeyframes();
                    InitEvaluatorStates(state, breathAmpRad, breathFreqHz);
                    state.LastPreset = comp.StatePreset;
                    state.LastEasing = comp.EasingMode;
                    state.LastClipLengthFrames = comp.ClipLengthFrames;
                    state.Evaluator.TransitionTo(NekoStatePresetName(comp.StatePreset), 0.0f);
                    state.PinController.Reset();
                    state.Initialized = true;
                }
                else
                {
                    InitEvaluatorStates(state, breathAmpRad, breathFreqHz);
                }

                state.SelectedBoneIndex = std::clamp(
                    static_cast<int>(comp.SelectedBoneIndex), 0, static_cast<int>(kNekoCanonicalBoneCount) - 1);
                state.JointLimitsEnabled = comp.JointLimitsEnabled;

                if (comp.StatePreset != state.LastPreset)
                {
                    state.Evaluator.TransitionTo(NekoStatePresetName(comp.StatePreset),
                                                 std::clamp(comp.CrossFadeDuration, 0.0f, 3.0f));
                    state.LastPreset = comp.StatePreset;
                }

                state.Timeline.SetLooping(comp.Looping);
                state.Timeline.SetPlaying(comp.Playing);
                state.Timeline.SetFrameRate(comp.FrameRate);
                if (comp.ClipLengthFrames != state.LastClipLengthFrames && comp.ClipLengthFrames > 0)
                {
                    state.LastClipLengthFrames = comp.ClipLengthFrames;
                    state.Timeline.SetClipLengthFrames(comp.ClipLengthFrames);
                }
                if (comp.EasingMode != state.LastEasing)
                {
                    state.LastEasing = comp.EasingMode;
                    state.Timeline.SetAllKeyframesEasing(comp.EasingMode);
                }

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
                    state.Timeline.AddKeyframe(state.Timeline.GetCurrentTime(), state.LastEvaluatedPose, comp.EasingMode);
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

                CanonicalHumanoidPose timelinePose;
                const bool hasTimeline = state.Timeline.EvaluateCurrent(timelinePose);
                CanonicalHumanoidPose statePose;
                state.Evaluator.Evaluate(statePose);

                CanonicalHumanoidPose blended;
                if (hasTimeline)
                    CanonicalHumanoidPose::Blend(timelinePose, statePose, 0.35f, blended);
                else
                    blended = statePose;

                // Apply per-bone manual joint edits and hips offset.
                const auto& boneTable = GetNekoBoneTable();
                if (state.HasManualOffsets)
                {
                    for (const auto& meta : boneTable)
                    {
                        const std::size_t slot = static_cast<std::size_t>(meta.Bone);
                        if (state.ManualOffsetsPose.HasRotation[slot] != 0u)
                            blended.SetRotation(meta.Bone, state.ManualOffsetsPose.GetRotation(meta.Bone));
                    }
                }
                if (state.HipsOffsetMeters.LengthSquared() > 1e-8f)
                {
                    const Vector3 baseRoot = blended.HasRootTranslation
                                                 ? blended.RootTranslation
                                                 : Vector3(0.0f, 0.96f, 0.0f);
                    blended.SetRootTranslation(baseRoot + state.HipsOffsetMeters);
                }

                // Apply Left and Right hand shapes onto canonical finger slots.
                ApplyHandShapeToPose(blended, true, comp.LeftHandShape, comp.LeftHandCurl, comp.LeftHandSpread);
                ApplyHandShapeToPose(blended, false, comp.RightHandShape, comp.RightHandCurl, comp.RightHandSpread);

                // Clamp rotations to per-bone joint limits when enabled.
                if (comp.JointLimitsEnabled)
                {
                    for (std::size_t i = 0; i < boneTable.size(); ++i)
                    {
                        const HumanBone bone = boneTable[i].Bone;
                        const std::size_t slot = static_cast<std::size_t>(bone);
                        if (blended.HasRotation[slot] != 0u && state.JointLimits[i].Enabled)
                        {
                            blended.SetRotation(
                                bone, ClampRotationToJointLimit(blended.GetRotation(bone), state.JointLimits[i]));
                        }
                    }
                }

                // Apply helper / twist bone drive.
                for (std::size_t i = 0; i < boneTable.size(); ++i)
                {
                    const NekoHelperBoneConfig& hcfg = state.HelperConfigs[i];
                    if (!hcfg.Enabled || hcfg.DriverBone == HumanBone::None)
                        continue;
                    const HumanBone bone = boneTable[i].Bone;
                    blended.SetRotation(
                        bone, ComputeHelperBoneDrive(hcfg, blended.GetRotation(bone), blended.GetRotation(hcfg.DriverBone)));
                }

                // Apply secondary-motion springs deterministically.
                for (std::size_t i = 0; i < boneTable.size(); ++i)
                {
                    const NekoSpringConfig& scfg = state.SpringConfigs[i];
                    if (!scfg.Enabled)
                        continue;
                    const HumanBone bone = boneTable[i].Bone;
                    const Quaternion driven = StepNekoSpring(scfg, state.SpringRuntimes[i], blended.GetRotation(bone), dt);
                    blended.SetRotation(bone, driven);
                }

                blended.Sanitize();
                state.LastEvaluatedPose = blended;

                // Sync per-limb IK, Pin, LockRotation, and EaseFrames from component.
                state.PinController.SetIkEnabled(NekoLimbId::LeftArm, comp.IkLeftHand);
                state.PinController.SetIkEnabled(NekoLimbId::RightArm, comp.IkRightHand);
                state.PinController.SetIkEnabled(NekoLimbId::LeftLeg, comp.IkLeftFoot);
                state.PinController.SetIkEnabled(NekoLimbId::RightLeg, comp.IkRightFoot);

                state.PinController.SetPinRequested(NekoLimbId::LeftArm, comp.PinLeftHand);
                state.PinController.SetPinRequested(NekoLimbId::RightArm, comp.PinRightHand);
                state.PinController.SetPinRequested(NekoLimbId::LeftLeg, comp.PinLeftFoot);
                state.PinController.SetPinRequested(NekoLimbId::RightLeg, comp.PinRightFoot);

                state.PinController.SetLockRotation(NekoLimbId::LeftArm, comp.PinLockRotLeftHand);
                state.PinController.SetLockRotation(NekoLimbId::RightArm, comp.PinLockRotRightHand);
                state.PinController.SetLockRotation(NekoLimbId::LeftLeg, comp.PinLockRotLeftFoot);
                state.PinController.SetLockRotation(NekoLimbId::RightLeg, comp.PinLockRotRightFoot);

                state.PinController.SetEaseFrames(NekoLimbId::LeftArm, static_cast<int>(comp.PinEaseFramesLeftHand));
                state.PinController.SetEaseFrames(NekoLimbId::RightArm, static_cast<int>(comp.PinEaseFramesRightHand));
                state.PinController.SetEaseFrames(NekoLimbId::LeftLeg, static_cast<int>(comp.PinEaseFramesLeftFoot));
                state.PinController.SetEaseFrames(NekoLimbId::RightLeg, static_cast<int>(comp.PinEaseFramesRightFoot));

                const auto* rootXf = world.GetComponent<Components::Transform>(rootEntity);
                const Vector3 entityPos = rootXf ? Vector3(static_cast<float>(rootXf->Position.X),
                                                           static_cast<float>(rootXf->Position.Y),
                                                           static_cast<float>(rootXf->Position.Z))
                                                 : Vector3(0.0f, 0.0f, 0.0f);
                const Quaternion entityRot = rootXf ? rootXf->GetRotation().Normalized() : Quaternion::Identity();
                const Quaternion invEntityRot = entityRot.Conjugated();

                const std::array<Vector3, 4> offsets = {{
                    comp.LeftHandOffset,
                    comp.RightHandOffset,
                    comp.LeftFootOffset,
                    comp.RightFootOffset,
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
                    CanonicalHumanoidPose poseForSkel = blended;
                    // Preserve 0.96m rest hip delta mapping so auto-imported humanoids stay grounded.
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

                    CanonicalHumanoidPose::ApplyToAnimationPose(poseForSkel, binding, m_Pose);
                    ComputeModelSpaceFK(*skel, m_Pose, fkPos, fkRot);

                    std::array<Vector3, 4> worldEnds{};
                    std::array<Quaternion, 4> worldEndRots{};
                    for (std::size_t li = 0; li < kLimbChains.size(); ++li)
                    {
                        const std::uint32_t endIdx = binding.GetBoneIndex(kLimbChains[li].End);
                        if (endIdx != Animation::kInvalidHumanBoneIndex && endIdx < fkPos.size())
                        {
                            worldEnds[li] = entityPos + entityRot.Rotate(fkPos[endIdx]);
                            worldEndRots[li] = (entityRot * fkRot[endIdx]).Normalized();
                        }
                    }

                    state.PinController.UpdateWithRotations(
                        dt, comp.FrameRate, comp.PinBlendRate, worldEnds, worldEndRots);

                    float maxErr = 0.0f;
                    std::array<Vector3, 4> solvedTargetsWorld = worldEnds;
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
                            state.PinController.SetLimbMissed(chain.Id, false, 0.0f);
                            continue;
                        }

                        Vector3 targetWorld{};
                        float weight = 0.0f;
                        if (!state.PinController.ResolveTarget(chain.Id, worldEnds[li], offsets[li], targetWorld, weight))
                        {
                            state.PinController.SetLimbMissed(chain.Id, false, 0.0f);
                            continue;
                        }
                        solvedTargetsWorld[li] = targetWorld;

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
                        const bool missed = ikRes.ClampedToMaxReach || (ikRes.ReachErrorMeters > kMissErrorThresholdMeters);
                        state.PinController.SetLimbMissed(chain.Id, missed, ikRes.ReachErrorMeters);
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

                        // Hold end-effector world orientation when LockRotation or KeepAngleWhileDragging applies.
                        Quaternion desiredEndWorldRot = worldEndRots[li];
                        float rotWeight = 0.0f;
                        const bool hasPinRot = state.PinController.ResolveRotationTarget(chain.Id, desiredEndWorldRot, rotWeight);
                        if (!hasPinRot && comp.KeepAngleWhileDragging && offsets[li].LengthSquared() > 1e-6f)
                        {
                            desiredEndWorldRot = worldEndRots[li];
                            rotWeight = weight;
                        }
                        if (rotWeight > 1e-4f)
                        {
                            const Quaternion desiredModelEndRot = (invEntityRot * desiredEndWorldRot).Normalized();
                            const Quaternion targetLocalEnd = (newLowerWorldRot.Conjugated() * desiredModelEndRot).Normalized();
                            m_Pose.Rotations[endIdx] = Quaternion::Slerp(m_Pose.Rotations[endIdx], targetLocalEnd, rotWeight);
                        }
                    }

                    // Solve optional custom bone 2-bone IK chain if toggled on a bone with 2 ancestors.
                    Vector3 customEndWorld{};
                    Vector3 customTargetWorld{};
                    if (state.CustomIkEnabled && state.CustomIkEndBone != HumanBone::None)
                    {
                        const std::uint32_t endIdx = binding.GetBoneIndex(state.CustomIkEndBone);
                        if (endIdx != Animation::kInvalidHumanBoneIndex && endIdx < skel->Parent.size())
                        {
                            const std::int32_t lowerSigned = skel->Parent[endIdx];
                            const std::int32_t upperSigned =
                                (lowerSigned >= 0 && static_cast<std::size_t>(lowerSigned) < skel->Parent.size())
                                    ? skel->Parent[static_cast<std::size_t>(lowerSigned)]
                                    : -1;
                            if (lowerSigned >= 0 && upperSigned >= 0)
                            {
                                const auto lowerIdx = static_cast<std::uint32_t>(lowerSigned);
                                const auto upperIdx = static_cast<std::uint32_t>(upperSigned);
                                customEndWorld = entityPos + entityRot.Rotate(fkPos[endIdx]);
                                customTargetWorld = customEndWorld + state.CustomIkTargetOffset;
                                if (state.CustomIkTargetOffset.LengthSquared() > 1e-6f)
                                {
                                    NekoTwoBoneIKInput customIn;
                                    customIn.RootPos = fkPos[upperIdx];
                                    customIn.MidPos = fkPos[lowerIdx];
                                    customIn.EndPos = fkPos[endIdx];
                                    customIn.TargetPos = invEntityRot.Rotate(customTargetWorld - entityPos);
                                    customIn.PoleWorldPos = fkPos[lowerIdx] + Vector3(0.0f, 0.25f, 0.25f);
                                    customIn.UpperLength = (fkPos[lowerIdx] - fkPos[upperIdx]).Length();
                                    customIn.LowerLength = (fkPos[endIdx] - fkPos[lowerIdx]).Length();
                                    customIn.BlendWeight = 1.0f;
                                    const NekoTwoBoneIKResult cRes = SolveTwoBoneIK(customIn);
                                    const std::int32_t pIdx = (upperIdx < skel->Parent.size()) ? skel->Parent[upperIdx] : -1;
                                    const Quaternion pRot =
                                        (pIdx >= 0 && static_cast<std::uint32_t>(pIdx) < fkRot.size())
                                            ? fkRot[static_cast<std::uint32_t>(pIdx)]
                                            : Quaternion::Identity();
                                    const Quaternion newUpper = (cRes.UpperDeltaWorld * fkRot[upperIdx]).Normalized();
                                    m_Pose.Rotations[upperIdx] = (pRot.Conjugated() * newUpper).Normalized();
                                    const Quaternion newLower =
                                        (cRes.LowerDeltaWorld * cRes.UpperDeltaWorld * fkRot[lowerIdx]).Normalized();
                                    m_Pose.Rotations[lowerIdx] = (newUpper.Conjugated() * newLower).Normalized();
                                }
                            }
                        }
                    }

                    state.MaxPinErrorMeters = maxErr;

                    // Recompute post-IK FK for live 3D Scene View gizmo snapshot.
                    ComputeModelSpaceFK(*skel, m_Pose, fkPos, fkRot);
                    NekoGizmoSnapshot& snap = state.LastGizmoSnapshot;
                    snap = NekoGizmoSnapshot{};
                    snap.BoneCount = std::min(skel->BoneCount, NekoGizmoSnapshot::kMaxBones);
                    snap.BoneCanonicalIndex.fill(-1);
                    for (std::uint32_t bi = 0; bi < snap.BoneCount; ++bi)
                    {
                        snap.BoneWorldPos[bi] = entityPos + entityRot.Rotate(fkPos[bi]);
                        snap.BoneParent[bi] = (bi < skel->Parent.size()) ? skel->Parent[bi] : -1;
                    }
                    for (std::size_t ci = 0; ci < boneTable.size(); ++ci)
                    {
                        const std::uint32_t bi = binding.GetBoneIndex(boneTable[ci].Bone);
                        if (bi != Animation::kInvalidHumanBoneIndex && bi < snap.BoneCount)
                            snap.BoneCanonicalIndex[bi] = static_cast<std::int16_t>(ci);
                    }
                    snap.SpringCanonicalMask = ComputeSpringMask(state);
                    snap.HelperCanonicalMask = ComputeHelperMask(state);
                    for (std::size_t li = 0; li < kLimbChains.size(); ++li)
                    {
                        const NekoLimbPinState& ps = state.PinController.GetState(kLimbChains[li].Id);
                        const std::uint32_t endIdx = binding.GetBoneIndex(kLimbChains[li].End);
                        snap.LimbEndWorldPos[li] =
                            (endIdx != Animation::kInvalidHumanBoneIndex && endIdx < fkPos.size())
                                ? (entityPos + entityRot.Rotate(fkPos[endIdx]))
                                : worldEnds[li];
                        snap.LimbPinWorldAnchor[li] = ps.AnchorInitialized ? ps.WorldAnchor : snap.LimbEndWorldPos[li];
                        snap.LimbTargetWorldPos[li] = solvedTargetsWorld[li];
                        snap.LimbIkEnabled[li] = ps.IkEnabled;
                        snap.LimbPinned[li] = ps.Pinned;
                        snap.LimbPinLockRot[li] = ps.LockRotation;
                        snap.LimbMissed[li] = ps.Missed;
                        snap.LimbReachErrorMeters[li] = ps.LastReachErrorMeters;
                    }
                    snap.SelectedCanonicalBone = state.SelectedBoneIndex;
                    const HumanBone selBone = NekoHumanBoneFromIndex(state.SelectedBoneIndex);
                    const std::uint32_t selSkelIdx =
                        (selBone != HumanBone::None) ? binding.GetBoneIndex(selBone) : Animation::kInvalidHumanBoneIndex;
                    if (selSkelIdx != Animation::kInvalidHumanBoneIndex && selSkelIdx < fkPos.size())
                    {
                        snap.HasSelectedWorldPos = true;
                        snap.SelectedBoneWorldPos = entityPos + entityRot.Rotate(fkPos[selSkelIdx]);
                        snap.SelectedBoneWorldRot = (entityRot * fkRot[selSkelIdx]).Normalized();
                    }
                    snap.CustomIkEnabled = state.CustomIkEnabled;
                    snap.CustomIkCanonicalBone = NekoBoneIndexFromHumanBone(state.CustomIkEndBone);
                    snap.CustomIkEndWorldPos = customEndWorld;
                    snap.CustomIkTargetWorldPos = customTargetWorld;

                    Animation::EmitSkinMatricesFromAnimationPose(*skel, m_Pose, runtime->CompactSkinMatrices, m_Workspace);
                    runtime->ExternalPoseActive = true;
                    anyPaletteUpdated = true;
                }

                // Populate lightweight telemetry + cross-module VTable bridge for Editor/Gizmo.
                Components::NekoAnimatorRuntimeBridge bridge{};
                bridge.Magic = Components::NekoAnimatorRuntimeBridge::kMagic;
                bridge.ApiVTable = GetRuntimeVTable();
                bridge.CurrentTime = state.Timeline.GetCurrentTime();
                bridge.Duration = state.Timeline.GetDurationSeconds();
                bridge.CurrentFrame = state.Timeline.GetCurrentFrame();
                bridge.TotalFrames = state.Timeline.GetClipLengthFrames();
                bridge.KeyframeCount = static_cast<std::uint32_t>(state.Timeline.GetKeyframeCount());
                bridge.MappedBones = state.LastMappedBones;
                bridge.MaxPinErrorMeters = state.MaxPinErrorMeters;
                for (std::size_t li = 0; li < 4u; ++li)
                {
                    const NekoLimbPinState& ps = state.PinController.GetState(static_cast<NekoLimbId>(li));
                    const auto bit = static_cast<std::uint8_t>(1u << li);
                    if (ps.Missed) bridge.LimbMissedMask |= bit;
                    if (ps.Pinned) bridge.LimbPinnedMask |= bit;
                    if (ps.IkEnabled) bridge.LimbIkMask |= bit;
                }
                bridge.ActiveSpringCount = CountBits(ComputeSpringMask(state));
                bridge.ActiveHelperCount = CountBits(ComputeHelperMask(state));
                bridge.ActiveStatePreset = static_cast<std::uint8_t>(comp.StatePreset);
                bridge.HasCopiedPose = state.HasCopiedPose ? 1u : 0u;
                const int customIdx = NekoBoneIndexFromHumanBone(state.CustomIkEndBone);
                bridge.CustomIkBoneIndex =
                    (state.CustomIkEnabled && customIdx >= 0) ? static_cast<std::uint8_t>(customIdx) : 0xFFu;

                if (const auto* existingBridge = world.GetComponent<Components::NekoAnimatorRuntimeBridge>(rootEntity);
                    !existingBridge || std::memcmp(existingBridge, &bridge, sizeof(bridge)) != 0)
                    pendingBridges.push_back(PendingBridge{rootEntity, bridge});
            });

        for (auto it = g_States.begin(); it != g_States.end();)
        {
            if (it->first.WorldId == worldId && !it->second.SeenThisFrame)
                it = g_States.erase(it);
            else
                ++it;
        }
    }

    for (const PendingBridge& pb : pendingBridges)
    {
        if (world.IsValid(pb.Entity))
            world.AddComponentImmediate(pb.Entity, pb.Bridge);
    }

    if (anyPaletteUpdated && m_RenderServices)
        m_RenderServices->NotifySkinPaletteContentChanged(worldId);
}

bool NekoAnimatorSystem::GetEntityReadout(std::uint64_t worldId, ECS::EntityHandle entity, NekoEntityReadout& outReadout)
{
    std::lock_guard<std::mutex> lock(g_StateMutex);
    const RuntimeState* s = FindInitializedState(worldId, entity);
    if (!s)
        return false;
    FillReadoutLocked(*s, outReadout);
    return true;
}

bool NekoAnimatorSystem::GetEntityGizmoSnapshot(std::uint64_t worldId, ECS::EntityHandle entity, NekoGizmoSnapshot& outSnapshot)
{
    std::lock_guard<std::mutex> lock(g_StateMutex);
    const RuntimeState* s = FindInitializedState(worldId, entity);
    if (!s)
        return false;
    outSnapshot = s->LastGizmoSnapshot;
    return true;
}

void NekoAnimatorSystem::AddKeyframeAtCurrent(std::uint64_t worldId, ECS::EntityHandle entity)
{
    std::lock_guard<std::mutex> lock(g_StateMutex);
    RuntimeState& s = EnsureState(worldId, entity);
    s.Timeline.AddKeyframe(s.Timeline.GetCurrentTime(), s.LastEvaluatedPose, s.LastEasing);
}

void NekoAnimatorSystem::DeleteKeyframeNearest(std::uint64_t worldId, ECS::EntityHandle entity)
{
    std::lock_guard<std::mutex> lock(g_StateMutex);
    if (RuntimeState* s = FindInitializedState(worldId, entity))
        s->Timeline.RemoveKeyframeNearest(s->Timeline.GetCurrentTime(), 0.5f);
}

void NekoAnimatorSystem::StepEntityFrames(std::uint64_t worldId, ECS::EntityHandle entity, int deltaFrames)
{
    std::lock_guard<std::mutex> lock(g_StateMutex);
    if (RuntimeState* s = FindInitializedState(worldId, entity))
        s->Timeline.StepFrames(deltaFrames);
}

void NekoAnimatorSystem::SetEntityScrubTime(std::uint64_t worldId, ECS::EntityHandle entity, float timeSeconds)
{
    std::lock_guard<std::mutex> lock(g_StateMutex);
    if (RuntimeState* s = FindInitializedState(worldId, entity))
        s->Timeline.SetCurrentTime(timeSeconds);
}

void NekoAnimatorSystem::SetEntityCurrentFrame(std::uint64_t worldId, ECS::EntityHandle entity, int frame)
{
    std::lock_guard<std::mutex> lock(g_StateMutex);
    if (RuntimeState* s = FindInitializedState(worldId, entity))
        s->Timeline.SetCurrentFrame(frame);
}

void NekoAnimatorSystem::JumpEntityFirstFrame(std::uint64_t worldId, ECS::EntityHandle entity)
{
    std::lock_guard<std::mutex> lock(g_StateMutex);
    if (RuntimeState* s = FindInitializedState(worldId, entity))
        s->Timeline.JumpFirstFrame();
}

void NekoAnimatorSystem::JumpEntityLastFrame(std::uint64_t worldId, ECS::EntityHandle entity)
{
    std::lock_guard<std::mutex> lock(g_StateMutex);
    if (RuntimeState* s = FindInitializedState(worldId, entity))
        s->Timeline.JumpLastFrame();
}

void NekoAnimatorSystem::JumpEntityPrevKey(std::uint64_t worldId, ECS::EntityHandle entity)
{
    std::lock_guard<std::mutex> lock(g_StateMutex);
    if (RuntimeState* s = FindInitializedState(worldId, entity))
        s->Timeline.JumpPrevKey();
}

void NekoAnimatorSystem::JumpEntityNextKey(std::uint64_t worldId, ECS::EntityHandle entity)
{
    std::lock_guard<std::mutex> lock(g_StateMutex);
    if (RuntimeState* s = FindInitializedState(worldId, entity))
        s->Timeline.JumpNextKey();
}

void NekoAnimatorSystem::ResetEntityTimeline(std::uint64_t worldId, ECS::EntityHandle entity)
{
    std::lock_guard<std::mutex> lock(g_StateMutex);
    RuntimeState& s = EnsureState(worldId, entity);
    s.Timeline.SeedDefaultLoopKeyframes();
    s.ManualOffsetsPose.Reset();
    s.HasManualOffsets = false;
    s.HipsOffsetMeters = {0.0f, 0.0f, 0.0f};
}

void NekoAnimatorSystem::SetEntityClipLengthFrames(std::uint64_t worldId, ECS::EntityHandle entity, int totalFrames)
{
    std::lock_guard<std::mutex> lock(g_StateMutex);
    RuntimeState& s = EnsureState(worldId, entity);
    s.LastClipLengthFrames = std::clamp(totalFrames, 1, 3600);
    s.Timeline.SetClipLengthFrames(s.LastClipLengthFrames);
}

void NekoAnimatorSystem::SetEntityEasingMode(std::uint64_t worldId, ECS::EntityHandle entity, Components::NekoEasingMode mode)
{
    std::lock_guard<std::mutex> lock(g_StateMutex);
    RuntimeState& s = EnsureState(worldId, entity);
    s.LastEasing = mode;
    s.Timeline.SetAllKeyframesEasing(mode);
}

bool NekoAnimatorSystem::CopyEntityPose(std::uint64_t worldId, ECS::EntityHandle entity)
{
    std::lock_guard<std::mutex> lock(g_StateMutex);
    RuntimeState* s = FindInitializedState(worldId, entity);
    if (!s)
        return false;
    s->CopiedPose = s->LastEvaluatedPose;
    s->HasCopiedPose = true;
    return true;
}

bool NekoAnimatorSystem::PasteEntityPose(std::uint64_t worldId, ECS::EntityHandle entity, bool autoKey)
{
    std::lock_guard<std::mutex> lock(g_StateMutex);
    RuntimeState* s = FindInitializedState(worldId, entity);
    if (!s || !s->HasCopiedPose)
        return false;
    s->ManualOffsetsPose = s->CopiedPose;
    s->HasManualOffsets = true;
    s->LastEvaluatedPose = s->CopiedPose;
    if (autoKey)
        s->Timeline.AddKeyframe(s->Timeline.GetCurrentTime(), s->CopiedPose, s->LastEasing);
    return true;
}

void NekoAnimatorSystem::RemoveLimbPin(std::uint64_t worldId, ECS::EntityHandle entity, NekoLimbId limb)
{
    std::lock_guard<std::mutex> lock(g_StateMutex);
    if (RuntimeState* s = FindInitializedState(worldId, entity))
        s->PinController.RemovePin(limb);
}

bool NekoAnimatorSystem::ToggleCustomIkChain(std::uint64_t worldId, ECS::EntityHandle entity, HumanBone bone)
{
    std::lock_guard<std::mutex> lock(g_StateMutex);
    RuntimeState& s = EnsureState(worldId, entity);
    const int idx = NekoBoneIndexFromHumanBone(bone);
    if (idx < 0)
        return false;
    const auto& table = GetNekoBoneTable();
    const int p = table[static_cast<std::size_t>(idx)].ParentIndex;
    const int gp = (p >= 0) ? table[static_cast<std::size_t>(p)].ParentIndex : -1;
    if (p < 0 || gp < 0)
        return false;

    if (s.CustomIkEnabled && s.CustomIkEndBone == bone)
    {
        s.CustomIkEnabled = false;
        s.CustomIkEndBone = HumanBone::None;
        s.CustomIkTargetOffset = {0.0f, 0.0f, 0.0f};
        return false;
    }
    s.CustomIkEnabled = true;
    s.CustomIkEndBone = bone;
    return true;
}

void NekoAnimatorSystem::SetBoneLocalEulerDegrees(std::uint64_t worldId, ECS::EntityHandle entity,
                                                  HumanBone bone, const Vector3& eulerDeg, bool autoKey)
{
    std::lock_guard<std::mutex> lock(g_StateMutex);
    RuntimeState& s = EnsureState(worldId, entity);
    const int idx = NekoBoneIndexFromHumanBone(bone);
    if (idx < 0)
        return;
    Quaternion q = NekoEulerDegreesToQuat(eulerDeg);
    if (s.JointLimitsEnabled && s.JointLimits[static_cast<std::size_t>(idx)].Enabled)
        q = ClampRotationToJointLimit(q, s.JointLimits[static_cast<std::size_t>(idx)]);
    s.ManualOffsetsPose.SetRotation(bone, q);
    s.HasManualOffsets = true;
    s.LastEvaluatedPose.SetRotation(bone, q);
    if (autoKey)
        s.Timeline.AddKeyframe(s.Timeline.GetCurrentTime(), s.LastEvaluatedPose, s.LastEasing);
}

bool NekoAnimatorSystem::GetBoneLocalEulerDegrees(std::uint64_t worldId, ECS::EntityHandle entity,
                                                  HumanBone bone, Vector3& outEulerDeg)
{
    std::lock_guard<std::mutex> lock(g_StateMutex);
    const RuntimeState* s = FindInitializedState(worldId, entity);
    if (!s || bone == HumanBone::None)
        return false;
    outEulerDeg = NekoQuatToEulerDegrees(s->LastEvaluatedPose.GetRotation(bone));
    return true;
}

void NekoAnimatorSystem::SetHipsOffset(std::uint64_t worldId, ECS::EntityHandle entity,
                                       const Vector3& offsetMeters, bool autoKey)
{
    std::lock_guard<std::mutex> lock(g_StateMutex);
    RuntimeState& s = EnsureState(worldId, entity);
    s.HipsOffsetMeters = Vector3(
        std::clamp(offsetMeters.x, -4.0f, 4.0f),
        std::clamp(offsetMeters.y, -2.0f, 4.0f),
        std::clamp(offsetMeters.z, -4.0f, 4.0f));
    s.LastEvaluatedPose.SetRootTranslation(Vector3(0.0f, 0.96f, 0.0f) + s.HipsOffsetMeters);
    if (autoKey)
        s.Timeline.AddKeyframe(s.Timeline.GetCurrentTime(), s.LastEvaluatedPose, s.LastEasing);
}

void NekoAnimatorSystem::ResetBone(std::uint64_t worldId, ECS::EntityHandle entity, HumanBone bone)
{
    std::lock_guard<std::mutex> lock(g_StateMutex);
    RuntimeState* s = FindInitializedState(worldId, entity);
    if (!s || bone == HumanBone::None)
        return;
    const auto slot = static_cast<std::size_t>(bone);
    s->ManualOffsetsPose.HasRotation[slot] = 0u;
    s->ManualOffsetsPose.LocalRotations[slot] = Quaternion::Identity();
    s->LastEvaluatedPose.SetRotation(bone, Quaternion::Identity());
    if (bone == HumanBone::Hips)
        s->HipsOffsetMeters = {0.0f, 0.0f, 0.0f};
}

void NekoAnimatorSystem::ResetPose(std::uint64_t worldId, ECS::EntityHandle entity)
{
    std::lock_guard<std::mutex> lock(g_StateMutex);
    RuntimeState* s = FindInitializedState(worldId, entity);
    if (!s)
        return;
    s->ManualOffsetsPose.Reset();
    s->HasManualOffsets = false;
    s->HipsOffsetMeters = {0.0f, 0.0f, 0.0f};
    s->LastEvaluatedPose.Reset();
    s->LastEvaluatedPose.SetRootTranslation(Vector3(0.0f, 0.96f, 0.0f));
}

void NekoAnimatorSystem::MirrorPose(std::uint64_t worldId, ECS::EntityHandle entity, NekoMirrorMode mode)
{
    std::lock_guard<std::mutex> lock(g_StateMutex);
    RuntimeState& s = EnsureState(worldId, entity);
    CanonicalHumanoidPose pose = s.LastEvaluatedPose;
    MirrorHumanoidPose(pose, mode);
    s.ManualOffsetsPose = pose;
    s.HasManualOffsets = true;
    s.LastEvaluatedPose = pose;
    s.Timeline.AddKeyframe(s.Timeline.GetCurrentTime(), pose, s.LastEasing);
}

void NekoAnimatorSystem::SetJointLimit(std::uint64_t worldId, ECS::EntityHandle entity,
                                       HumanBone bone, const NekoJointLimit& limit)
{
    std::lock_guard<std::mutex> lock(g_StateMutex);
    RuntimeState& s = EnsureState(worldId, entity);
    const int idx = NekoBoneIndexFromHumanBone(bone);
    if (idx < 0)
        return;
    s.JointLimits[static_cast<std::size_t>(idx)] = limit;
}

bool NekoAnimatorSystem::GetJointLimit(std::uint64_t worldId, ECS::EntityHandle entity,
                                       HumanBone bone, NekoJointLimit& outLimit)
{
    std::lock_guard<std::mutex> lock(g_StateMutex);
    const int idx = NekoBoneIndexFromHumanBone(bone);
    if (idx < 0)
        return false;
    if (const RuntimeState* s = FindInitializedState(worldId, entity))
    {
        outLimit = s->JointLimits[static_cast<std::size_t>(idx)];
        return true;
    }
    outLimit = GetDefaultJointLimit(bone);
    return true;
}

void NekoAnimatorSystem::SetBoneSpring(std::uint64_t worldId, ECS::EntityHandle entity,
                                       HumanBone bone, const NekoSpringConfig& config)
{
    std::lock_guard<std::mutex> lock(g_StateMutex);
    RuntimeState& s = EnsureState(worldId, entity);
    const int idx = NekoBoneIndexFromHumanBone(bone);
    if (idx < 0)
        return;
    s.SpringConfigs[static_cast<std::size_t>(idx)] = config;
    if (!config.Enabled)
        s.SpringRuntimes[static_cast<std::size_t>(idx)].Reset();
}

bool NekoAnimatorSystem::GetBoneSpring(std::uint64_t worldId, ECS::EntityHandle entity,
                                       HumanBone bone, NekoSpringConfig& outConfig)
{
    std::lock_guard<std::mutex> lock(g_StateMutex);
    const int idx = NekoBoneIndexFromHumanBone(bone);
    if (idx < 0)
        return false;
    if (const RuntimeState* s = FindInitializedState(worldId, entity))
    {
        outConfig = s->SpringConfigs[static_cast<std::size_t>(idx)];
        return true;
    }
    outConfig = NekoSpringConfig{};
    return true;
}

void NekoAnimatorSystem::ResetBoneSprings(std::uint64_t worldId, ECS::EntityHandle entity)
{
    std::lock_guard<std::mutex> lock(g_StateMutex);
    if (RuntimeState* s = FindInitializedState(worldId, entity))
    {
        for (auto& rt : s->SpringRuntimes)
            rt.Reset();
    }
}

void NekoAnimatorSystem::SetBoneHelper(std::uint64_t worldId, ECS::EntityHandle entity,
                                       HumanBone bone, const NekoHelperBoneConfig& config)
{
    std::lock_guard<std::mutex> lock(g_StateMutex);
    RuntimeState& s = EnsureState(worldId, entity);
    const int idx = NekoBoneIndexFromHumanBone(bone);
    if (idx < 0)
        return;
    s.HelperConfigs[static_cast<std::size_t>(idx)] = config;
}

bool NekoAnimatorSystem::GetBoneHelper(std::uint64_t worldId, ECS::EntityHandle entity,
                                       HumanBone bone, NekoHelperBoneConfig& outConfig)
{
    std::lock_guard<std::mutex> lock(g_StateMutex);
    const int idx = NekoBoneIndexFromHumanBone(bone);
    if (idx < 0)
        return false;
    if (const RuntimeState* s = FindInitializedState(worldId, entity))
    {
        outConfig = s->HelperConfigs[static_cast<std::size_t>(idx)];
        return true;
    }
    outConfig = BuildDefaultHelperConfigs(false)[static_cast<std::size_t>(idx)];
    return true;
}

void NekoAnimatorSystem::ApplyDefaultHelperBones(std::uint64_t worldId, ECS::EntityHandle entity, bool enable)
{
    std::lock_guard<std::mutex> lock(g_StateMutex);
    RuntimeState& s = EnsureState(worldId, entity);
    s.HelperConfigs = BuildDefaultHelperConfigs(enable);
}

NekoActionResult NekoAnimatorSystem::ApplyEntityActionTool(std::uint64_t worldId, ECS::EntityHandle entity,
                                                           const NekoActionParams& params)
{
    std::lock_guard<std::mutex> lock(g_StateMutex);
    RuntimeState& s = EnsureState(worldId, entity);
    const NekoActionResult res = s.Timeline.ApplyActionTool(params);
    if (res.Success)
        s.LastClipLengthFrames = s.Timeline.GetClipLengthFrames();
    return res;
}

bool NekoAnimatorSystem::ExportEntityClipBvh(std::uint64_t worldId, ECS::EntityHandle entity, std::string& outBvh)
{
    std::lock_guard<std::mutex> lock(g_StateMutex);
    const RuntimeState* s = FindInitializedState(worldId, entity);
    if (!s)
        return false;
    return s->Timeline.ExportToBvh(outBvh);
}

bool NekoAnimatorSystem::ExportEntityClipJson(std::uint64_t worldId, ECS::EntityHandle entity, std::string& outJson)
{
    std::lock_guard<std::mutex> lock(g_StateMutex);
    const RuntimeState* s = FindInitializedState(worldId, entity);
    if (!s)
        return false;
    return s->Timeline.ExportToJson(outJson);
}

bool NekoAnimatorSystem::ImportEntityClipJson(std::uint64_t worldId, ECS::EntityHandle entity,
                                              std::string_view jsonText, std::string* outError)
{
    std::lock_guard<std::mutex> lock(g_StateMutex);
    RuntimeState& s = EnsureState(worldId, entity);
    if (!s.Timeline.ImportFromJson(jsonText, outError))
        return false;
    s.LastClipLengthFrames = s.Timeline.GetClipLengthFrames();
    return true;
}

bool NekoAnimatorSystem::ImportEntityClipBvh(std::uint64_t worldId, ECS::EntityHandle entity,
                                             std::string_view bvhText, std::string* outError)
{
    std::lock_guard<std::mutex> lock(g_StateMutex);
    RuntimeState& s = EnsureState(worldId, entity);
    if (!s.Timeline.ImportFromBvh(bvhText, outError))
        return false;
    s.LastClipLengthFrames = s.Timeline.GetClipLengthFrames();
    return true;
}

void NekoAnimatorSystem::SetReferencePicturePath(std::uint64_t worldId, ECS::EntityHandle entity, std::string_view path)
{
    std::lock_guard<std::mutex> lock(g_StateMutex);
    RuntimeState& s = EnsureState(worldId, entity);
    s.ReferencePicturePath = std::string(path);
}

std::string NekoAnimatorSystem::GetReferencePicturePath(std::uint64_t worldId, ECS::EntityHandle entity)
{
    std::lock_guard<std::mutex> lock(g_StateMutex);
    if (const RuntimeState* s = FindInitializedState(worldId, entity))
        return s->ReferencePicturePath;
    return {};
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
