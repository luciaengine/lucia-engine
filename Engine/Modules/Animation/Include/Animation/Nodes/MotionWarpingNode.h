#pragma once

#include "Animation/AnimGraphNode.h"
#include "Animation/PoseUtilities.h"
#include "Animation/RootMotion.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace GameEngine::Animation
{

/// Time window during which root motion is warped to reach TargetPosition/TargetRotation.
struct MotionWarpWindow
{
    std::string Name;
    float StartTime = 0.0f;
    float EndTime = 1.0f;
    Mathematics::Vector3 TargetPosition{0.0f, 0.0f, 0.0f};
    Mathematics::Quaternion TargetRotation = Mathematics::Quaternion::Identity();
    bool WarpTranslation = true;
    bool WarpRotation = true;
};

/// Two-leg IK configuration for procedural stride length warping.
struct StrideWarpSettings
{
    bool Enabled = false;
    uint32_t PelvisBoneIndex = 0u;
    uint32_t LeftHipBoneIndex = 0u;
    uint32_t LeftKneeBoneIndex = 0u;
    uint32_t LeftFootBoneIndex = 0u;
    uint32_t RightHipBoneIndex = 0u;
    uint32_t RightKneeBoneIndex = 0u;
    uint32_t RightFootBoneIndex = 0u;
    float MinStrideScale = 0.5f;
    float MaxStrideScale = 1.5f;
    float Weight = 1.0f;
};

/// Procedural locomotion warping node implementing:
///   1. Orientation warping (lower-body yaw toward movement direction + spine counter-rotation)
///   2. Stride scale warping (foot-target scaling solved through TwoBoneIKNode)
///   3. Target-sync root-motion window warping
class MotionWarpingNode : public AnimGraphNode
{
public:
    void SetSource(std::unique_ptr<AnimGraphNode> node);
    void SetParentIndices(const std::vector<int32_t>& parentIndices);

    // Orientation warping
    void SetOrientationWarpAngle(float yawRadians);
    void SetDesiredMovementDirection(const Mathematics::Vector3& localDirection,
                                     const Mathematics::Vector3& authoredForward = {0.0f, 0.0f, 1.0f});
    void SetOrientationWarpBones(uint32_t lowerBodyRootBone, std::span<const uint32_t> spineCounterBones);
    void SetOrientationWarpWeight(float weight);
    float GetOrientationWarpAngle() const { return m_OrientationWarpAngle; }

    // Stride warping
    void SetStrideWarpSettings(const StrideWarpSettings& settings);
    void SetStrideWarpScale(float scale);
    float GetStrideWarpScale() const { return m_StrideScale; }

    // Target-sync root motion warping
    void SetWarpWindows(std::span<const MotionWarpWindow> windows);
    void AddWarpWindow(const MotionWarpWindow& window);
    void ClearWarpWindows();
    void SetCurrentRootTransform(const Mathematics::Vector3& worldPosition,
                                 const Mathematics::Quaternion& worldRotation);
    void SetClipTime(float clipTime);
    void SetAuthoredRootMotion(const RootMotionDelta& delta);
    const RootMotionDelta& GetLastWarpedRootMotion() const { return m_LastWarpedRootMotion; }

    /// Rotate a root-motion translation delta by a yaw offset around Y+.
    static RootMotionDelta WarpRootOrientation(const RootMotionDelta& delta, float yawOffsetRadians);

    /// Compute the warped root-motion delta for the given time within configured warp windows.
    RootMotionDelta WarpRootMotion(const RootMotionDelta& authoredDelta,
                                   const Mathematics::Vector3& currentWorldPos,
                                   const Mathematics::Quaternion& currentWorldRot,
                                   float currentTime,
                                   float deltaTime) const;

    void Evaluate(EvaluationContext& ctx, AnimationPose& outPose) override;

private:
    void ApplyOrientationWarp(AnimationPose& pose);
    void ApplyStrideWarp(AnimationPose& pose);

    std::unique_ptr<AnimGraphNode> m_Source;
    std::vector<int32_t> m_ParentIndices;

    uint32_t m_LowerBodyRootBone = 0u;
    std::vector<uint32_t> m_SpineCounterBones;
    float m_OrientationWarpAngle = 0.0f;
    float m_OrientationWarpWeight = 1.0f;

    StrideWarpSettings m_StrideSettings{};
    float m_StrideScale = 1.0f;

    std::vector<MotionWarpWindow> m_WarpWindows;
    Mathematics::Vector3 m_CurrentRootPos{0.0f, 0.0f, 0.0f};
    Mathematics::Quaternion m_CurrentRootRot = Mathematics::Quaternion::Identity();
    float m_ClipTime = 0.0f;
    RootMotionDelta m_AuthoredRootMotion{};
    RootMotionDelta m_LastWarpedRootMotion{};

    WorldSpacePose m_ScratchWorld;
};

} // namespace GameEngine::Animation
