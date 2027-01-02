#pragma once

#include "Animation/HumanBone.h"
#include "ECS/ECS.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "NekoAnimator.h"
#include "NekoAnimatorComponent.h"
#include "NekoLimbIK.h"
#include "PluginAPI/EnginePlugin.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace GameEngine::NekoAnimator
{

/// Fixed-capacity POD snapshot of world-space bones, pins, IK effectors, and springs for Scene View gizmos.
struct NekoGizmoSnapshot
{
    static constexpr std::uint32_t kMaxBones = 64u;

    std::uint32_t BoneCount = 0u;
    std::array<Mathematics::Vector3, kMaxBones> BoneWorldPos{};
    std::array<std::int32_t, kMaxBones> BoneParent{};
    std::array<std::int16_t, kMaxBones> BoneCanonicalIndex{};

    std::uint32_t SpringCanonicalMask = 0u;
    std::uint32_t HelperCanonicalMask = 0u;

    std::array<Mathematics::Vector3, 4> LimbEndWorldPos{};
    std::array<Mathematics::Vector3, 4> LimbPinWorldAnchor{};
    std::array<Mathematics::Vector3, 4> LimbTargetWorldPos{};
    std::array<bool, 4> LimbIkEnabled{true, true, true, true};
    std::array<bool, 4> LimbPinned{false, false, false, false};
    std::array<bool, 4> LimbPinLockRot{false, false, false, false};
    std::array<bool, 4> LimbMissed{false, false, false, false};
    std::array<float, 4> LimbReachErrorMeters{0.0f, 0.0f, 0.0f, 0.0f};

    int SelectedCanonicalBone = 0;
    bool HasSelectedWorldPos = false;
    Mathematics::Vector3 SelectedBoneWorldPos{};
    Mathematics::Quaternion SelectedBoneWorldRot{};

    bool CustomIkEnabled = false;
    int CustomIkCanonicalBone = -1;
    Mathematics::Vector3 CustomIkEndWorldPos{};
    Mathematics::Vector3 CustomIkTargetWorldPos{};
};

/// Cross-module ABI-safe POD readout for editor UI without allocating across DLL heaps.
struct NekoEntityReadoutPod
{
    float CurrentTime = 0.0f;
    float Duration = 0.0f;
    int CurrentFrame = 0;
    int TotalFrames = 72;
    float FrameRate = 30.0f;
    std::uint32_t KeyframeCount = 0u;
    std::uint32_t MappedBones = 0u;
    float MaxPinErrorMeters = 0.0f;

    std::array<bool, 4> LimbIkEnabled{true, true, true, true};
    std::array<bool, 4> LimbPinned{false, false, true, true};
    std::array<bool, 4> LimbPinLockRot{false, false, true, true};
    std::array<int, 4> LimbPinEaseFrames{6, 6, 6, 6};
    std::array<bool, 4> LimbMissed{false, false, false, false};
    std::array<float, 4> LimbReachErrorMeters{0.0f, 0.0f, 0.0f, 0.0f};

    std::uint32_t SpringCanonicalMask = 0u;
    std::uint32_t HelperCanonicalMask = 0u;

    int SelectedBoneIndex = 0;
    Mathematics::Vector3 SelectedBoneEulerDeg{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 HipsOffsetMeters{0.0f, 0.0f, 0.0f};
    bool HasCopiedPose = false;
    bool CustomIkEnabled = false;
    int CustomIkCanonicalBone = -1;

    static constexpr std::size_t kMaxKeyframeSlots = 64u;
    std::array<int, kMaxKeyframeSlots> KeyframeFrames{};
    std::uint32_t KeyframeFrameCount = 0u;
    char ActiveState[32]{};
    char ReferencePicturePath[260]{};
};

/// Cross-module ABI-safe action tool descriptor.
struct NekoActionRequestPod
{
    Components::NekoActionTool Tool = Components::NekoActionTool::SpinOrFlip;
    Components::NekoBodyPart BodyPart = Components::NekoBodyPart::WholeBody;
    int RangeStartFrame = 0;
    int RangeEndFrame = 72;
    float Amount = 1.0f;
    int SpinAxis = 1;
    Animation::HumanBone TrackBone = Animation::HumanBone::RightHand;
};

/// Function-pointer dispatch table owned by the runtime module and read by the editor module.
struct NekoAnimatorRuntimeVTable
{
    std::uint32_t Version = 1u;

    bool (*GetReadoutPod)(std::uint64_t worldId, ECS::EntityHandle entity, NekoEntityReadoutPod* outPod) = nullptr;
    bool (*GetGizmoSnapshot)(std::uint64_t worldId, ECS::EntityHandle entity, NekoGizmoSnapshot* outSnap) = nullptr;

    void (*AddKeyframeAtCurrent)(std::uint64_t worldId, ECS::EntityHandle entity) = nullptr;
    void (*DeleteKeyframeNearest)(std::uint64_t worldId, ECS::EntityHandle entity) = nullptr;
    void (*StepFrames)(std::uint64_t worldId, ECS::EntityHandle entity, int deltaFrames) = nullptr;
    void (*SetScrubTime)(std::uint64_t worldId, ECS::EntityHandle entity, float timeSeconds) = nullptr;
    void (*SetCurrentFrame)(std::uint64_t worldId, ECS::EntityHandle entity, int frame) = nullptr;
    void (*JumpFirstFrame)(std::uint64_t worldId, ECS::EntityHandle entity) = nullptr;
    void (*JumpLastFrame)(std::uint64_t worldId, ECS::EntityHandle entity) = nullptr;
    void (*JumpPrevKey)(std::uint64_t worldId, ECS::EntityHandle entity) = nullptr;
    void (*JumpNextKey)(std::uint64_t worldId, ECS::EntityHandle entity) = nullptr;
    void (*ResetTimeline)(std::uint64_t worldId, ECS::EntityHandle entity) = nullptr;
    void (*SetClipLengthFrames)(std::uint64_t worldId, ECS::EntityHandle entity, int totalFrames) = nullptr;
    void (*SetEasingMode)(std::uint64_t worldId, ECS::EntityHandle entity, Components::NekoEasingMode mode) = nullptr;

    bool (*CopyCurrentPose)(std::uint64_t worldId, ECS::EntityHandle entity) = nullptr;
    bool (*PasteCopiedPose)(std::uint64_t worldId, ECS::EntityHandle entity, bool autoKey) = nullptr;

    void (*RemoveLimbPin)(std::uint64_t worldId, ECS::EntityHandle entity, NekoLimbId limb) = nullptr;
    bool (*ToggleCustomIkChain)(std::uint64_t worldId, ECS::EntityHandle entity, Animation::HumanBone bone) = nullptr;

    void (*SetBoneLocalEulerDegrees)(std::uint64_t worldId, ECS::EntityHandle entity,
                                     Animation::HumanBone bone, Mathematics::Vector3 eulerDeg, bool autoKey) = nullptr;
    bool (*GetBoneLocalEulerDegrees)(std::uint64_t worldId, ECS::EntityHandle entity,
                                     Animation::HumanBone bone, Mathematics::Vector3* outEulerDeg) = nullptr;
    void (*SetHipsOffset)(std::uint64_t worldId, ECS::EntityHandle entity,
                          Mathematics::Vector3 offsetMeters, bool autoKey) = nullptr;
    void (*ResetBone)(std::uint64_t worldId, ECS::EntityHandle entity, Animation::HumanBone bone) = nullptr;
    void (*ResetPose)(std::uint64_t worldId, ECS::EntityHandle entity) = nullptr;
    void (*MirrorPose)(std::uint64_t worldId, ECS::EntityHandle entity, NekoMirrorMode mode) = nullptr;

    void (*SetJointLimit)(std::uint64_t worldId, ECS::EntityHandle entity,
                          Animation::HumanBone bone, NekoJointLimit limit) = nullptr;
    bool (*GetJointLimit)(std::uint64_t worldId, ECS::EntityHandle entity,
                          Animation::HumanBone bone, NekoJointLimit* outLimit) = nullptr;

    void (*SetBoneSpring)(std::uint64_t worldId, ECS::EntityHandle entity,
                          Animation::HumanBone bone, NekoSpringConfig config) = nullptr;
    bool (*GetBoneSpring)(std::uint64_t worldId, ECS::EntityHandle entity,
                          Animation::HumanBone bone, NekoSpringConfig* outConfig) = nullptr;
    void (*ResetBoneSprings)(std::uint64_t worldId, ECS::EntityHandle entity) = nullptr;

    void (*SetBoneHelper)(std::uint64_t worldId, ECS::EntityHandle entity,
                          Animation::HumanBone bone, NekoHelperBoneConfig config) = nullptr;
    bool (*GetBoneHelper)(std::uint64_t worldId, ECS::EntityHandle entity,
                          Animation::HumanBone bone, NekoHelperBoneConfig* outConfig) = nullptr;
    void (*ApplyDefaultHelperBones)(std::uint64_t worldId, ECS::EntityHandle entity, bool enable) = nullptr;

    bool (*ApplyActionTool)(std::uint64_t worldId, ECS::EntityHandle entity,
                            const NekoActionRequestPod* req,
                            int* outResultFrame, float* outPeakSpeed,
                            char* outMessage, std::size_t messageCap) = nullptr;

    bool (*ExportClipBvhToPath)(std::uint64_t worldId, ECS::EntityHandle entity,
                                const char* filePath, char* outMessage, std::size_t messageCap) = nullptr;
    bool (*ExportClipJsonToPath)(std::uint64_t worldId, ECS::EntityHandle entity,
                                 const char* filePath, char* outMessage, std::size_t messageCap) = nullptr;
    bool (*ImportClipJsonFromPath)(std::uint64_t worldId, ECS::EntityHandle entity,
                                   const char* filePath, char* outMessage, std::size_t messageCap) = nullptr;
    bool (*ImportClipBvhFromPath)(std::uint64_t worldId, ECS::EntityHandle entity,
                                  const char* filePath, char* outMessage, std::size_t messageCap) = nullptr;

    void (*SetReferencePicturePath)(std::uint64_t worldId, ECS::EntityHandle entity, const char* path) = nullptr;
};

/// Resolves the live runtime VTable stamped on `entity` (or any NekoAnimator entity in `world`).
inline const NekoAnimatorRuntimeVTable* ResolveNekoRuntimeApi(const ECS::World* world, ECS::EntityHandle entity)
{
    if (!world || !Plugins::EnginePluginRegistry::Get().IsEnabled("neko-animator"))
        return nullptr;

    if (entity.IsValid() && world->IsValid(entity))
    {
        if (const auto* bridge = world->GetComponent<Components::NekoAnimatorRuntimeBridge>(entity))
        {
            if (bridge->Magic == Components::NekoAnimatorRuntimeBridge::kMagic && bridge->ApiVTable != nullptr)
                return static_cast<const NekoAnimatorRuntimeVTable*>(bridge->ApiVTable);
        }
    }
    return nullptr;
}

} // namespace GameEngine::NekoAnimator
