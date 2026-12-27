#include "Sprite2D/IK2D.h"
#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace GameEngine::Sprite2D
{

namespace
{

constexpr float32 kPi = 3.14159265358979323846f;
constexpr float32 kMinLength = 1e-5f;

float32 WrapAngle(float32 angle)
{
    while (angle > kPi)
        angle -= 2.0f * kPi;
    while (angle < -kPi)
        angle += 2.0f * kPi;
    return angle;
}

float32 LerpAngle(float32 a, float32 b, float32 t)
{
    return WrapAngle(a + WrapAngle(b - a) * t);
}

float32 Distance(const Mathematics::Vector2& a, const Mathematics::Vector2& b)
{
    const float32 dx = b.x - a.x;
    const float32 dy = b.y - a.y;
    return std::sqrt(dx * dx + dy * dy);
}

} // namespace

TwoBoneIK2DResult SolveTwoBoneIK2D(Skeleton2D& skeleton,
                                   int32 rootBone,
                                   int32 midBone,
                                   int32 tipBone,
                                   const Mathematics::Vector2& targetWorld,
                                   float32 bendSign,
                                   float32 weight)
{
    TwoBoneIK2DResult result{};
    const int32 count = static_cast<int32>(skeleton.Bones.size());
    if (rootBone < 0 || rootBone >= count || midBone < 0 || midBone >= count || tipBone < 0 || tipBone >= count)
        return result;
    if (skeleton.Bones[midBone].ParentIndex != rootBone || skeleton.Bones[tipBone].ParentIndex != midBone)
        return result;

    std::vector<BoneWorldPose2D> poses;
    if (!skeleton.EvaluateWorldPoses(poses))
        return result;

    const float32 len1 = Distance(poses[rootBone].Position, poses[midBone].Position);
    const float32 len2 = Distance(poses[midBone].Position, poses[tipBone].Position);
    if (len1 < kMinLength || len2 < kMinLength)
        return result;

    const float32 toTargetX = targetWorld.x - poses[rootBone].Position.x;
    const float32 toTargetY = targetWorld.y - poses[rootBone].Position.y;
    const float32 rawDist = std::sqrt(toTargetX * toTargetX + toTargetY * toTargetY);
    const float32 minReach = std::abs(len1 - len2) + kMinLength;
    const float32 maxReach = (len1 + len2) - kMinLength;
    const float32 clampedDist = std::clamp(rawDist, minReach, maxReach);
    const float32 baseAngle = (rawDist > kMinLength) ? std::atan2(toTargetY, toTargetX) : poses[rootBone].Rotation;

    const float32 cosRoot = std::clamp((len1 * len1 + clampedDist * clampedDist - len2 * len2) / (2.0f * len1 * clampedDist),
                                       -1.0f, 1.0f);
    const float32 cosMid = std::clamp((len1 * len1 + len2 * len2 - clampedDist * clampedDist) / (2.0f * len1 * len2),
                                      -1.0f, 1.0f);

    const float32 sign = (bendSign >= 0.0f) ? 1.0f : -1.0f;
    const float32 desiredRootWorld = baseAngle + sign * std::acos(cosRoot);
    const float32 interiorMid = std::acos(cosMid);
    const float32 desiredMidLocal = WrapAngle(sign * (interiorMid - kPi));

    const int32 rootParent = skeleton.Bones[rootBone].ParentIndex;
    const float32 rootParentRot = (rootParent >= 0) ? poses[rootParent].Rotation : 0.0f;
    const float32 desiredRootLocal = WrapAngle(desiredRootWorld - rootParentRot);

    const float32 w = Math::Clamp01(weight);
    const float32 finalRoot = LerpAngle(skeleton.Bones[rootBone].LocalRotation, desiredRootLocal, w);
    const float32 finalMid = LerpAngle(skeleton.Bones[midBone].LocalRotation, desiredMidLocal, w);
    skeleton.Bones[rootBone].LocalRotation = finalRoot;
    skeleton.Bones[midBone].LocalRotation = finalMid;

    skeleton.EvaluateWorldPoses(poses);
    result.Solved = true;
    result.RootLocalRotation = finalRoot;
    result.MidLocalRotation = finalMid;
    result.ResidualDistance = Distance(poses[tipBone].Position, targetWorld);
    result.ReachedTarget = (rawDist >= minReach - 1e-3f && rawDist <= maxReach + 1e-3f && result.ResidualDistance <= 1e-2f);
    return result;
}

Fabrik2DResult SolveFabrik2D(Skeleton2D& skeleton,
                             std::span<const int32> chainBones,
                             const Mathematics::Vector2& targetWorld,
                             std::span<const Fabrik2DConstraint> constraints,
                             uint32 maxIterations,
                             float32 tolerance)
{
    Fabrik2DResult result{};
    if (chainBones.size() < 2)
        return result;
    const int32 boneCount = static_cast<int32>(skeleton.Bones.size());
    for (int32 idx : chainBones)
    {
        if (idx < 0 || idx >= boneCount)
            return result;
    }

    std::vector<BoneWorldPose2D> poses;
    if (!skeleton.EvaluateWorldPoses(poses))
        return result;

    const size_t n = chainBones.size();
    std::vector<Mathematics::Vector2> joints(n);
    std::vector<float32> lengths(n - 1);
    float32 totalLength = 0.0f;
    for (size_t i = 0; i < n; ++i)
        joints[i] = poses[chainBones[i]].Position;
    for (size_t i = 0; i + 1 < n; ++i)
    {
        lengths[i] = std::max(kMinLength, Distance(joints[i], joints[i + 1]));
        totalLength += lengths[i];
    }

    const Mathematics::Vector2 rootPos = joints[0];
    const float32 distToTarget = Distance(rootPos, targetWorld);
    if (distToTarget >= totalLength)
    {
        const float32 dx = (targetWorld.x - rootPos.x) / std::max(distToTarget, kMinLength);
        const float32 dy = (targetWorld.y - rootPos.y) / std::max(distToTarget, kMinLength);
        for (size_t i = 0; i + 1 < n; ++i)
            joints[i + 1] = {joints[i].x + dx * lengths[i], joints[i].y + dy * lengths[i]};
        result.Iterations = 1;
    }
    else
    {
        const uint32 cap = std::max(1u, maxIterations);
        for (uint32 iter = 0; iter < cap; ++iter)
        {
            result.Iterations = iter + 1;
            // Backward pass: pull tip to target.
            joints[n - 1] = targetWorld;
            for (size_t i = n - 1; i > 0; --i)
            {
                const float32 d = std::max(kMinLength, Distance(joints[i - 1], joints[i]));
                const float32 lambda = lengths[i - 1] / d;
                joints[i - 1] = {
                    (1.0f - lambda) * joints[i].x + lambda * joints[i - 1].x,
                    (1.0f - lambda) * joints[i].y + lambda * joints[i - 1].y,
                };
            }
            // Forward pass: pin root back to origin.
            joints[0] = rootPos;
            for (size_t i = 0; i + 1 < n; ++i)
            {
                const float32 d = std::max(kMinLength, Distance(joints[i], joints[i + 1]));
                const float32 lambda = lengths[i] / d;
                joints[i + 1] = {
                    (1.0f - lambda) * joints[i].x + lambda * joints[i + 1].x,
                    (1.0f - lambda) * joints[i].y + lambda * joints[i + 1].y,
                };
            }
            if (Distance(joints[n - 1], targetWorld) <= tolerance)
                break;
        }
    }

    // Write solved directions back into skeleton local rotations (with optional limits).
    for (size_t i = 0; i + 1 < n; ++i)
    {
        const int32 boneIdx = chainBones[i];
        const int32 parentIdx = skeleton.Bones[boneIdx].ParentIndex;
        skeleton.EvaluateWorldPoses(poses);
        const float32 parentRot = (parentIdx >= 0) ? poses[parentIdx].Rotation : 0.0f;
        const float32 worldAngle = std::atan2(joints[i + 1].y - joints[i].y, joints[i + 1].x - joints[i].x);
        float32 localRot = WrapAngle(worldAngle - parentRot);
        if (i < constraints.size() && constraints[i].Enabled)
            localRot = std::clamp(localRot, constraints[i].MinLocalRotation, constraints[i].MaxLocalRotation);
        skeleton.Bones[boneIdx].LocalRotation = localRot;
    }

    skeleton.EvaluateWorldPoses(poses);
    result.Solved = true;
    result.ResidualDistance = Distance(poses[chainBones[n - 1]].Position, targetWorld);
    result.ReachedTarget = (result.ResidualDistance <= tolerance * 2.0f);
    return result;
}

} // namespace GameEngine::Sprite2D
