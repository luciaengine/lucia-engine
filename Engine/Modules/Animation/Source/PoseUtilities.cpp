#include "Animation/PoseUtilities.h"
#include "Animation/AnimationPlayer.h"
#include "Animation/AnimationPose.h"

#include <cmath>

namespace GameEngine::Animation::PoseUtilities
{

void ComputeWorldSpace(
    const AnimationPose& localPose,
    const std::vector<int32_t>& parentIndices,
    WorldSpacePose& outWorld)
{
    const uint32_t boneCount = localPose.BoneCount;

    if (outWorld.Positions.size() < boneCount)
        outWorld.Positions.resize(boneCount);
    if (outWorld.Rotations.size() < boneCount)
        outWorld.Rotations.resize(boneCount);

    for (uint32_t i = 0; i < boneCount; ++i)
    {
        const int32_t parent = (i < parentIndices.size()) ? parentIndices[i] : -1;
        if (parent < 0 || static_cast<uint32_t>(parent) >= boneCount)
        {
            outWorld.Positions[i] = localPose.Positions[i];
            outWorld.Rotations[i] = localPose.Rotations[i];
        }
        else
        {
            outWorld.Rotations[i] = outWorld.Rotations[parent] * localPose.Rotations[i];
            outWorld.Positions[i] = outWorld.Positions[parent] +
                                    outWorld.Rotations[parent].Rotate(localPose.Positions[i]);
        }
    }
}

WorldSpacePose ComputeWorldSpace(
    const AnimationPose& localPose,
    const std::vector<int32_t>& parentIndices)
{
    WorldSpacePose world;
    ComputeWorldSpace(localPose, parentIndices, world);
    return world;
}

Mathematics::Quaternion WorldToLocalRotation(
    const Mathematics::Quaternion& worldRotation,
    const Mathematics::Quaternion& parentWorldRotation)
{
    // localRot = inverse(parentWorldRot) * worldRot
    return (parentWorldRotation.Conjugated() * worldRotation).Normalized();
}

Mathematics::Vector3 WorldToLocalPosition(
    const Mathematics::Vector3& worldPosition,
    const Mathematics::Vector3& parentWorldPosition,
    const Mathematics::Quaternion& parentWorldRotation)
{
    // localPos = inverse(parentWorldRot) * (worldPos - parentWorldPos)
    Mathematics::Vector3 offset = worldPosition - parentWorldPosition;
    return parentWorldRotation.Conjugated().Rotate(offset);
}

namespace
{
bool IsFiniteVec3(const Mathematics::Vector3& v)
{
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

bool IsValidQuaternion(const Mathematics::Quaternion& q)
{
    const glm::quat& g = q.GetGLM();
    if (!std::isfinite(g.x) || !std::isfinite(g.y) || !std::isfinite(g.z) || !std::isfinite(g.w))
        return false;
    const float lenSq = g.x * g.x + g.y * g.y + g.z * g.z + g.w * g.w;
    return std::isfinite(lenSq) && lenSq > 1e-8f;
}
} // namespace

bool ValidateAndRecoverPose(
    const AnimationPose& candidate,
    AnimationPose& lastValidPose,
    AnimationUpdateReport* outReport)
{
    AnimationUpdateReport report{};
    const uint32_t boneCount = candidate.BoneCount;
    const bool sizeMismatch =
        candidate.Positions.size() < boneCount ||
        candidate.Rotations.size() < boneCount ||
        candidate.Scales.size() < boneCount;

    if (sizeMismatch)
    {
        report.Status = AnimationUpdateStatus::InvalidPose;
        report.AffectedCount = boneCount > 0 ? boneCount : 1;
        report.FirstAffectedIndex = 0;
        report.MotionHistoryReset = true;
    }
    else
    {
        for (uint32_t i = 0; i < boneCount; ++i)
        {
            const bool valid =
                IsFiniteVec3(candidate.Positions[i]) &&
                IsValidQuaternion(candidate.Rotations[i]) &&
                IsFiniteVec3(candidate.Scales[i]);
            if (!valid)
            {
                if (report.AffectedCount == 0)
                {
                    report.Status = AnimationUpdateStatus::InvalidPose;
                    report.FirstAffectedIndex = i;
                    report.MotionHistoryReset = true;
                }
                ++report.AffectedCount;
            }
        }
    }

    if (report)
    {
        lastValidPose.CopyFrom(candidate);
        if (outReport)
            *outReport = report;
        return true;
    }

    if (lastValidPose.BoneCount != boneCount ||
        lastValidPose.Positions.size() < boneCount ||
        lastValidPose.Rotations.size() < boneCount ||
        lastValidPose.Scales.size() < boneCount)
    {
        lastValidPose.Positions.clear();
        lastValidPose.Rotations.clear();
        lastValidPose.Scales.clear();
        lastValidPose.Resize(boneCount);
    }

    if (outReport)
        *outReport = report;
    return false;
}

} // namespace GameEngine::Animation::PoseUtilities
