#pragma once

#include "Animation/HumanBone.h"
#include "Animation/PoseToSkinMatrices.h"
#include "Components/HierarchyQueries.h"
#include "ECS/ECS.h"
#include "ECS/Systems.h"
#include "Mathematics/Vector3.h"
#include "NekoAnimator.h"
#include "NekoAnimatorComponent.h"
#include "NekoAnimatorRuntimeBridge.h"
#include "NekoLimbIK.h"
#include "NekoTimeline.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::Engine::Renderer
{
class RenderServices;
}

namespace GameEngine::NekoAnimator
{

struct NekoEntityReadout
{
    float CurrentTime = 0.0f;
    float Duration = 0.0f;
    int CurrentFrame = 0;
    int TotalFrames = 72;
    float FrameRate = 30.0f;
    std::size_t KeyframeCount = 0u;
    std::vector<int> KeyframeFrames;
    float MaxPinErrorMeters = 0.0f;
    std::uint32_t MappedBones = 0u;
    std::string ActiveState;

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
    std::string ReferencePicturePath;
};

/// Evaluates NekoTimeline + NekoAnimatorEvaluator + joint limits + hand shapes + helper bones +
/// secondary-motion springs + analytical 2-bone limb IK & spatial pinning, writing CompactSkinMatrices.
class NekoAnimatorSystem : public ECS::ISystem
{
  public:
    explicit NekoAnimatorSystem(Engine::Renderer::RenderServices* renderServices = nullptr);
    ~NekoAnimatorSystem() override = default;

    const char* GetName() const override { return "NekoAnimatorSystem"; }
    bool RequiresExclusiveUpdate() const override { return true; }
    bool HasScheduledWork(ECS::World& world) override;
    void Update(ECS::World& world, float32 deltaTime) override;

    static const NekoAnimatorRuntimeVTable* GetRuntimeVTable();

    static bool GetEntityReadout(std::uint64_t worldId, ECS::EntityHandle entity, NekoEntityReadout& outReadout);
    static bool GetEntityGizmoSnapshot(std::uint64_t worldId, ECS::EntityHandle entity, NekoGizmoSnapshot& outSnapshot);

    // Transport, keyframes, easing, and pose clipboard.
    static void AddKeyframeAtCurrent(std::uint64_t worldId, ECS::EntityHandle entity);
    static void DeleteKeyframeNearest(std::uint64_t worldId, ECS::EntityHandle entity);
    static void StepEntityFrames(std::uint64_t worldId, ECS::EntityHandle entity, int deltaFrames);
    static void SetEntityScrubTime(std::uint64_t worldId, ECS::EntityHandle entity, float timeSeconds);
    static void SetEntityCurrentFrame(std::uint64_t worldId, ECS::EntityHandle entity, int frame);
    static void JumpEntityFirstFrame(std::uint64_t worldId, ECS::EntityHandle entity);
    static void JumpEntityLastFrame(std::uint64_t worldId, ECS::EntityHandle entity);
    static void JumpEntityPrevKey(std::uint64_t worldId, ECS::EntityHandle entity);
    static void JumpEntityNextKey(std::uint64_t worldId, ECS::EntityHandle entity);
    static void ResetEntityTimeline(std::uint64_t worldId, ECS::EntityHandle entity);
    static void SetEntityClipLengthFrames(std::uint64_t worldId, ECS::EntityHandle entity, int totalFrames);
    static void SetEntityEasingMode(std::uint64_t worldId, ECS::EntityHandle entity, Components::NekoEasingMode mode);
    static bool CopyEntityPose(std::uint64_t worldId, ECS::EntityHandle entity);
    static bool PasteEntityPose(std::uint64_t worldId, ECS::EntityHandle entity, bool autoKey = true);

    // Limb pins and custom IK chains.
    static void RemoveLimbPin(std::uint64_t worldId, ECS::EntityHandle entity, NekoLimbId limb);
    static bool ToggleCustomIkChain(std::uint64_t worldId, ECS::EntityHandle entity, Animation::HumanBone bone);

    // Per-bone joint editing, limits, and pose mirroring.
    static void SetBoneLocalEulerDegrees(std::uint64_t worldId, ECS::EntityHandle entity,
                                         Animation::HumanBone bone, const Mathematics::Vector3& eulerDeg,
                                         bool autoKey = true);
    static bool GetBoneLocalEulerDegrees(std::uint64_t worldId, ECS::EntityHandle entity,
                                         Animation::HumanBone bone, Mathematics::Vector3& outEulerDeg);
    static void SetHipsOffset(std::uint64_t worldId, ECS::EntityHandle entity,
                              const Mathematics::Vector3& offsetMeters, bool autoKey = true);
    static void ResetBone(std::uint64_t worldId, ECS::EntityHandle entity, Animation::HumanBone bone);
    static void ResetPose(std::uint64_t worldId, ECS::EntityHandle entity);
    static void MirrorPose(std::uint64_t worldId, ECS::EntityHandle entity, NekoMirrorMode mode);
    static void SetJointLimit(std::uint64_t worldId, ECS::EntityHandle entity,
                              Animation::HumanBone bone, const NekoJointLimit& limit);
    static bool GetJointLimit(std::uint64_t worldId, ECS::EntityHandle entity,
                              Animation::HumanBone bone, NekoJointLimit& outLimit);

    // Secondary motion: springs and helper/twist bones.
    static void SetBoneSpring(std::uint64_t worldId, ECS::EntityHandle entity,
                              Animation::HumanBone bone, const NekoSpringConfig& config);
    static bool GetBoneSpring(std::uint64_t worldId, ECS::EntityHandle entity,
                              Animation::HumanBone bone, NekoSpringConfig& outConfig);
    static void ResetBoneSprings(std::uint64_t worldId, ECS::EntityHandle entity);
    static void SetBoneHelper(std::uint64_t worldId, ECS::EntityHandle entity,
                              Animation::HumanBone bone, const NekoHelperBoneConfig& config);
    static bool GetBoneHelper(std::uint64_t worldId, ECS::EntityHandle entity,
                              Animation::HumanBone bone, NekoHelperBoneConfig& outConfig);
    static void ApplyDefaultHelperBones(std::uint64_t worldId, ECS::EntityHandle entity, bool enable);

    // Clip range action tools and BVH/JSON serialization.
    static NekoActionResult ApplyEntityActionTool(std::uint64_t worldId, ECS::EntityHandle entity,
                                                  const NekoActionParams& params);
    static bool ExportEntityClipBvh(std::uint64_t worldId, ECS::EntityHandle entity, std::string& outBvh);
    static bool ExportEntityClipJson(std::uint64_t worldId, ECS::EntityHandle entity, std::string& outJson);
    static bool ImportEntityClipJson(std::uint64_t worldId, ECS::EntityHandle entity,
                                     std::string_view jsonText, std::string* outError = nullptr);
    static bool ImportEntityClipBvh(std::uint64_t worldId, ECS::EntityHandle entity,
                                    std::string_view bvhText, std::string* outError = nullptr);

    // Reference picture metadata.
    static void SetReferencePicturePath(std::uint64_t worldId, ECS::EntityHandle entity, std::string_view path);
    static std::string GetReferencePicturePath(std::uint64_t worldId, ECS::EntityHandle entity);

    static void ReleaseEntity(std::uint64_t worldId, ECS::EntityHandle entity);
    static void ClearWorld(std::uint64_t worldId);
    static void ClearAll();

  private:
    Engine::Renderer::RenderServices* m_RenderServices = nullptr;
    Components::ParentRelationIndex m_ParentIndex;
    std::vector<ECS::EntityHandle> m_Subtree;
    Animation::AnimationPose m_Pose;
    Animation::PoseSampleWorkspace m_Workspace;
};

} // namespace GameEngine::NekoAnimator
