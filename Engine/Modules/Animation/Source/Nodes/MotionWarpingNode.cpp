#include "Animation/Nodes/MotionWarpingNode.h"

#include "Animation/AnimationPose.h"
#include "Animation/EvaluationContext.h"
#include "Animation/Nodes/TwoBoneIKNode.h"
#include "Animation/QuaternionMath.h"
#include "Mathematics/Angle.h"
#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Animation
{
namespace
{
constexpr float kMinDirectionSq = 1e-8f;
constexpr float kMinRemainingTime = 1e-5f;

float ComputeHorizontalYaw(const Mathematics::Vector3& dir)
{
    return std::atan2(dir.x, dir.z);
}
} // namespace

void MotionWarpingNode::SetSource(std::unique_ptr<AnimGraphNode> node) { m_Source = std::move(node); }
void MotionWarpingNode::SetParentIndices(const std::vector<int32_t>& parentIndices) { m_ParentIndices = parentIndices; }

void MotionWarpingNode::SetOrientationWarpAngle(float yawRadians)
{
    m_OrientationWarpAngle = std::isfinite(yawRadians) ? Mathematics::WrapAngle(yawRadians) : 0.0f;
}

void MotionWarpingNode::SetDesiredMovementDirection(const Mathematics::Vector3& localDirection,
                                                    const Mathematics::Vector3& authoredForward)
{
    const Mathematics::Vector3 desiredFlat(localDirection.x, 0.0f, localDirection.z);
    const Mathematics::Vector3 forwardFlat(authoredForward.x, 0.0f, authoredForward.z);
    if (desiredFlat.LengthSquared() <= kMinDirectionSq || forwardFlat.LengthSquared() <= kMinDirectionSq)
    {
        m_OrientationWarpAngle = 0.0f;
        return;
    }
    const float desiredYaw = ComputeHorizontalYaw(desiredFlat);
    const float authoredYaw = ComputeHorizontalYaw(forwardFlat);
    m_OrientationWarpAngle = Mathematics::SignedAngleDifference(authoredYaw, desiredYaw);
}

void MotionWarpingNode::SetOrientationWarpBones(uint32_t lowerBodyRootBone,
                                                std::span<const uint32_t> spineCounterBones)
{
    m_LowerBodyRootBone = lowerBodyRootBone;
    m_SpineCounterBones.assign(spineCounterBones.begin(), spineCounterBones.end());
}

void MotionWarpingNode::SetOrientationWarpWeight(float weight)
{
    m_OrientationWarpWeight = Math::Clamp01(weight);
}

void MotionWarpingNode::SetStrideWarpSettings(const StrideWarpSettings& settings)
{
    m_StrideSettings = settings;
    if (m_StrideSettings.MaxStrideScale < m_StrideSettings.MinStrideScale)
        std::swap(m_StrideSettings.MinStrideScale, m_StrideSettings.MaxStrideScale);
    m_StrideScale = std::clamp(m_StrideScale, m_StrideSettings.MinStrideScale, m_StrideSettings.MaxStrideScale);
}

void MotionWarpingNode::SetStrideWarpScale(float scale)
{
    if (!std::isfinite(scale))
        return;
    m_StrideScale = std::clamp(scale, m_StrideSettings.MinStrideScale, m_StrideSettings.MaxStrideScale);
}

void MotionWarpingNode::SetWarpWindows(std::span<const MotionWarpWindow> windows)
{
    m_WarpWindows.assign(windows.begin(), windows.end());
}

void MotionWarpingNode::AddWarpWindow(const MotionWarpWindow& window)
{
    m_WarpWindows.push_back(window);
}

void MotionWarpingNode::ClearWarpWindows()
{
    m_WarpWindows.clear();
}

void MotionWarpingNode::SetCurrentRootTransform(const Mathematics::Vector3& worldPosition,
                                                const Mathematics::Quaternion& worldRotation)
{
    m_CurrentRootPos = worldPosition;
    m_CurrentRootRot = worldRotation.Normalized();
}

void MotionWarpingNode::SetClipTime(float clipTime)
{
    m_ClipTime = clipTime;
}

void MotionWarpingNode::SetAuthoredRootMotion(const RootMotionDelta& delta)
{
    m_AuthoredRootMotion = delta;
}

RootMotionDelta MotionWarpingNode::WarpRootOrientation(const RootMotionDelta& delta, float yawOffsetRadians)
{
    const Mathematics::Quaternion yawRot =
        Mathematics::Quaternion::FromAxisAngle(Mathematics::Vector3(0.0f, 1.0f, 0.0f), yawOffsetRadians);
    RootMotionDelta out;
    out.Translation = yawRot.Rotate(delta.Translation);
    out.Rotation = (yawRot * delta.Rotation).Normalized();
    return out;
}

RootMotionDelta MotionWarpingNode::WarpRootMotion(const RootMotionDelta& authoredDelta,
                                                  const Mathematics::Vector3& currentWorldPos,
                                                  const Mathematics::Quaternion& currentWorldRot,
                                                  float currentTime,
                                                  float deltaTime) const
{
    RootMotionDelta warped = authoredDelta;
    if (m_OrientationWarpWeight > 0.0f && std::abs(m_OrientationWarpAngle) > 1e-5f)
        warped = WarpRootOrientation(warped, m_OrientationWarpAngle * m_OrientationWarpWeight);

    for (const MotionWarpWindow& window : m_WarpWindows)
    {
        if (window.EndTime <= window.StartTime)
            continue;
        if (currentTime < window.StartTime || currentTime > window.EndTime)
            continue;

        const float remainingTime = window.EndTime - currentTime;
        const float alpha = (remainingTime <= kMinRemainingTime || deltaTime >= remainingTime)
            ? 1.0f
            : Math::Clamp01(deltaTime / remainingTime);

        if (window.WarpTranslation)
            warped.Translation = (window.TargetPosition - currentWorldPos) * alpha;

        if (window.WarpRotation)
        {
            const Mathematics::Quaternion fullDelta =
                (window.TargetRotation.Normalized() * Inverse(currentWorldRot.Normalized())).Normalized();
            warped.Rotation = SlerpShort(Mathematics::Quaternion::Identity(), fullDelta, alpha);
        }
        break;
    }

    return warped;
}

void MotionWarpingNode::ApplyOrientationWarp(AnimationPose& pose)
{
    const float angle = m_OrientationWarpAngle * m_OrientationWarpWeight;
    if (std::abs(angle) <= 1e-5f || m_LowerBodyRootBone >= pose.BoneCount)
        return;

    const Mathematics::Vector3 upAxis(0.0f, 1.0f, 0.0f);
    const Mathematics::Quaternion yawDelta = Mathematics::Quaternion::FromAxisAngle(upAxis, angle);
    if (!m_ParentIndices.empty())
    {
        PoseUtilities::ComputeWorldSpace(pose, m_ParentIndices, m_ScratchWorld);
        const int32_t lowerParent = (m_LowerBodyRootBone < m_ParentIndices.size())
            ? m_ParentIndices[m_LowerBodyRootBone]
            : -1;
        const Mathematics::Quaternion lowerParentRot =
            (lowerParent >= 0 && static_cast<uint32_t>(lowerParent) < pose.BoneCount)
                ? m_ScratchWorld.Rotations[static_cast<uint32_t>(lowerParent)]
                : Mathematics::Quaternion::Identity();
        const Mathematics::Quaternion lowerWorldRot = (yawDelta * m_ScratchWorld.Rotations[m_LowerBodyRootBone]).Normalized();
        pose.Rotations[m_LowerBodyRootBone] = PoseUtilities::WorldToLocalRotation(lowerWorldRot, lowerParentRot);

        if (m_SpineCounterBones.empty())
            return;

        PoseUtilities::ComputeWorldSpace(pose, m_ParentIndices, m_ScratchWorld);
        const float perSpineCounter = -angle / static_cast<float>(m_SpineCounterBones.size());
        const Mathematics::Quaternion counterDelta = Mathematics::Quaternion::FromAxisAngle(upAxis, perSpineCounter);
        for (uint32_t spineBone : m_SpineCounterBones)
        {
            if (spineBone >= pose.BoneCount)
                continue;
            const int32_t parent = (spineBone < m_ParentIndices.size()) ? m_ParentIndices[spineBone] : -1;
            const Mathematics::Quaternion parentRot =
                (parent >= 0 && static_cast<uint32_t>(parent) < pose.BoneCount)
                    ? m_ScratchWorld.Rotations[static_cast<uint32_t>(parent)]
                    : Mathematics::Quaternion::Identity();
            const Mathematics::Quaternion targetWorldRot = (counterDelta * m_ScratchWorld.Rotations[spineBone]).Normalized();
            pose.Rotations[spineBone] = PoseUtilities::WorldToLocalRotation(targetWorldRot, parentRot);
            PoseUtilities::ComputeWorldSpace(pose, m_ParentIndices, m_ScratchWorld);
        }
        return;
    }

    pose.Rotations[m_LowerBodyRootBone] = (yawDelta * pose.Rotations[m_LowerBodyRootBone]).Normalized();
    if (m_SpineCounterBones.empty())
        return;

    const float perSpineCounter = -angle / static_cast<float>(m_SpineCounterBones.size());
    const Mathematics::Quaternion counterDelta = Mathematics::Quaternion::FromAxisAngle(upAxis, perSpineCounter);
    for (uint32_t spineBone : m_SpineCounterBones)
    {
        if (spineBone < pose.BoneCount)
            pose.Rotations[spineBone] = (counterDelta * pose.Rotations[spineBone]).Normalized();
    }
}

void MotionWarpingNode::ApplyStrideWarp(AnimationPose& pose)
{
    const float weight = Math::Clamp01(m_StrideSettings.Weight);
    if (!m_StrideSettings.Enabled || weight <= 0.0f || std::abs(m_StrideScale - 1.0f) <= 1e-4f)
        return;
    if (m_ParentIndices.empty() || m_StrideSettings.PelvisBoneIndex >= pose.BoneCount)
        return;

    const bool validLeft =
        m_StrideSettings.LeftHipBoneIndex < pose.BoneCount &&
        m_StrideSettings.LeftKneeBoneIndex < pose.BoneCount &&
        m_StrideSettings.LeftFootBoneIndex < pose.BoneCount;
    const bool validRight =
        m_StrideSettings.RightHipBoneIndex < pose.BoneCount &&
        m_StrideSettings.RightKneeBoneIndex < pose.BoneCount &&
        m_StrideSettings.RightFootBoneIndex < pose.BoneCount;
    if (!validLeft && !validRight)
        return;

    PoseUtilities::ComputeWorldSpace(pose, m_ParentIndices, m_ScratchWorld);
    const Mathematics::Vector3 pelvisWorld = m_ScratchWorld.Positions[m_StrideSettings.PelvisBoneIndex];

    const float clampedScale =
        std::clamp(m_StrideScale, m_StrideSettings.MinStrideScale, m_StrideSettings.MaxStrideScale);

    // Compute warped foot targets by scaling horizontal offset from the pelvis projection.
    Mathematics::Vector3 leftTarget{};
    Mathematics::Vector3 rightTarget{};
    float maxPelvisDrop = 0.0f;

    auto prepareLeg = [&](uint32_t hip, uint32_t knee, uint32_t foot, Mathematics::Vector3& outTarget)
    {
        const Mathematics::Vector3 footWorld = m_ScratchWorld.Positions[foot];
        const Mathematics::Vector3 offset(footWorld.x - pelvisWorld.x, 0.0f, footWorld.z - pelvisWorld.z);
        outTarget = Mathematics::Vector3(
            pelvisWorld.x + offset.x * clampedScale,
            footWorld.y,
            pelvisWorld.z + offset.z * clampedScale);

        const float upperLen = (m_ScratchWorld.Positions[knee] - m_ScratchWorld.Positions[hip]).Length();
        const float lowerLen = (footWorld - m_ScratchWorld.Positions[knee]).Length();
        const float legReach = std::max(0.0f, upperLen + lowerLen - 0.005f);
        const float hipToTarget = (outTarget - m_ScratchWorld.Positions[hip]).Length();
        if (hipToTarget > legReach)
        {
            const float horizSq =
                (outTarget.x - m_ScratchWorld.Positions[hip].x) * (outTarget.x - m_ScratchWorld.Positions[hip].x) +
                (outTarget.z - m_ScratchWorld.Positions[hip].z) * (outTarget.z - m_ScratchWorld.Positions[hip].z);
            const float targetVert = std::sqrt(std::max(0.0f, legReach * legReach - horizSq));
            const float currentVert = m_ScratchWorld.Positions[hip].y - outTarget.y;
            maxPelvisDrop = std::max(maxPelvisDrop, std::max(0.0f, currentVert - targetVert));
        }
    };

    if (validLeft)
        prepareLeg(m_StrideSettings.LeftHipBoneIndex, m_StrideSettings.LeftKneeBoneIndex,
                   m_StrideSettings.LeftFootBoneIndex, leftTarget);
    if (validRight)
        prepareLeg(m_StrideSettings.RightHipBoneIndex, m_StrideSettings.RightKneeBoneIndex,
                   m_StrideSettings.RightFootBoneIndex, rightTarget);

    if (maxPelvisDrop > 0.0f)
    {
        const int32_t parent = (m_StrideSettings.PelvisBoneIndex < m_ParentIndices.size())
            ? m_ParentIndices[m_StrideSettings.PelvisBoneIndex]
            : -1;
        const Mathematics::Quaternion parentWorldRot =
            (parent >= 0 && static_cast<uint32_t>(parent) < pose.BoneCount)
                ? m_ScratchWorld.Rotations[static_cast<uint32_t>(parent)]
                : Mathematics::Quaternion::Identity();
        const Mathematics::Vector3 worldDrop(0.0f, -maxPelvisDrop * weight, 0.0f);
        pose.Positions[m_StrideSettings.PelvisBoneIndex] =
            pose.Positions[m_StrideSettings.PelvisBoneIndex] + Inverse(parentWorldRot).Rotate(worldDrop);
    }

    if (validLeft)
    {
        TwoBoneIKNode::SolveTwoBoneIK(pose, m_ParentIndices,
                                      m_StrideSettings.LeftHipBoneIndex,
                                      m_StrideSettings.LeftKneeBoneIndex,
                                      m_StrideSettings.LeftFootBoneIndex,
                                      leftTarget, weight);
    }
    if (validRight)
    {
        TwoBoneIKNode::SolveTwoBoneIK(pose, m_ParentIndices,
                                      m_StrideSettings.RightHipBoneIndex,
                                      m_StrideSettings.RightKneeBoneIndex,
                                      m_StrideSettings.RightFootBoneIndex,
                                      rightTarget, weight);
    }
}

void MotionWarpingNode::Evaluate(EvaluationContext& ctx, AnimationPose& outPose)
{
    if (m_Source)
        m_Source->Evaluate(ctx, outPose);

    ApplyOrientationWarp(outPose);
    ApplyStrideWarp(outPose);

    m_LastWarpedRootMotion = WarpRootMotion(m_AuthoredRootMotion,
                                            m_CurrentRootPos,
                                            m_CurrentRootRot,
                                            m_ClipTime,
                                            ctx.DeltaTime);
}

} // namespace GameEngine::Animation
