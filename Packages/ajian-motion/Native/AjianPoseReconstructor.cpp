#include "AjianPoseReconstructor.h"

#include "Animation/HumanBone.h"
#include "Mathematics/Quaternion.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::AjianMotion
{
namespace
{

using Mathematics::Quaternion;
using Mathematics::Vector3;

constexpr float kSpineLen = 0.48f;
constexpr float kUpperArmLen = 0.28f;
constexpr float kLowerArmLen = 0.27f;
constexpr float kUpperLegLen = 0.45f;
constexpr float kLowerLegLen = 0.45f;

bool IsFiniteVec(const Vector3& v)
{
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

Quaternion FromToRotation(const Vector3& fromRaw, const Vector3& toRaw)
{
    const Vector3 from = fromRaw.NormalizeOrZero();
    const Vector3 to = toRaw.NormalizeOrZero();
    if (from.LengthSquared() < 1e-6f || to.LengthSquared() < 1e-6f)
        return Quaternion::Identity();

    const float dot = std::clamp(Vector3::Dot(from, to), -1.0f, 1.0f);
    if (dot > 0.9999f)
        return Quaternion::Identity();
    if (dot < -0.9999f)
    {
        Vector3 ortho = Vector3::Cross(Vector3(1.0f, 0.0f, 0.0f), from);
        if (ortho.LengthSquared() < 1e-5f)
            ortho = Vector3::Cross(Vector3(0.0f, 0.0f, 1.0f), from);
        return Quaternion::FromAxisAngle(ortho.NormalizeOrZero(), 3.14159265f);
    }

    const Vector3 axis = Vector3::Cross(from, to).NormalizeOrZero();
    return Quaternion::FromAxisAngle(axis, std::acos(dot)).Normalized();
}

void SolveTwoBoneCanonical(const Vector3& origin,
                           const Vector3& target,
                           const Vector3& restAxis,
                           const Vector3& poleDir,
                           float len1,
                           float len2,
                           Quaternion& outUpperWorld,
                           Quaternion& outLowerLocal)
{
    const Vector3 toTarget = target - origin;
    const float rawDist = toTarget.Length();
    const float minReach = std::abs(len1 - len2) + 1e-3f;
    const float maxReach = (len1 + len2) - 1e-3f;
    const float dist = std::clamp(rawDist, minReach, maxReach);
    const Vector3 dir = (rawDist > 1e-5f) ? (toTarget / rawDist) : restAxis;

    // Law of cosines for upper angle and elbow/knee bend.
    const float cosUpper = std::clamp((len1 * len1 + dist * dist - len2 * len2) / (2.0f * len1 * dist), -1.0f, 1.0f);
    const float cosKnee = std::clamp((len1 * len1 + len2 * len2 - dist * dist) / (2.0f * len1 * len2), -1.0f, 1.0f);
    const float upperAngle = std::acos(cosUpper);
    const float bendAngle = 3.14159265f - std::acos(cosKnee);

    Vector3 bendPlane = poleDir - dir * Vector3::Dot(poleDir, dir);
    if (bendPlane.LengthSquared() < 1e-6f)
        bendPlane = Vector3::Cross(dir, Vector3(1.0f, 0.0f, 0.0f));
    bendPlane = bendPlane.NormalizeOrZero();

    const Vector3 upperDir = (dir * std::cos(upperAngle) + bendPlane * std::sin(upperAngle)).NormalizeOrZero();
    const Vector3 kneeAxis = Vector3::Cross(dir, bendPlane).NormalizeOrZero();

    outUpperWorld = FromToRotation(restAxis, upperDir);
    if (kneeAxis.LengthSquared() > 1e-6f)
    {
        const Vector3 localAxis = outUpperWorld.Conjugated().Rotate(kneeAxis).NormalizeOrZero();
        outLowerLocal = Quaternion::FromAxisAngle(localAxis, -bendAngle).Normalized();
    }
    else
    {
        outLowerLocal = Quaternion::Identity();
    }
}

} // namespace

void ReconstructPoseFromSparseTargets(const AjianSparseTargets& targets,
                                      Animation::CanonicalHumanoidPose& outPose)
{
    outPose.Reset();

    const Vector3 rootPos = IsFiniteVec(targets.RootPosition) ? targets.RootPosition : Vector3(0.0f, 0.96f, 0.0f);
    const float yaw = std::isfinite(targets.RootYawRadians) ? targets.RootYawRadians : 0.0f;
    const Quaternion rootRot = Quaternion::FromAxisAngle(Vector3(0.0f, 1.0f, 0.0f), yaw);
    const Quaternion invRoot = rootRot.Conjugated();

    outPose.SetRootTranslation(rootPos);
    outPose.SetRotation(Animation::HumanBone::Hips, rootRot);

    // Upper body inclination from head target if provided.
    Quaternion torsoWorld = rootRot;
    if (targets.HasHeadTarget && IsFiniteVec(targets.HeadTarget))
    {
        const Vector3 headLocal = invRoot.Rotate(targets.HeadTarget - rootPos);
        const Vector3 desiredUp = headLocal.NormalizeOrZero();
        const Quaternion fullLean = FromToRotation(Vector3(0.0f, 1.0f, 0.0f), desiredUp);
        const Quaternion spineDelta = Quaternion::Slerp(Quaternion::Identity(), fullLean, 0.45f);
        const Quaternion chestDelta = Quaternion::Slerp(Quaternion::Identity(), fullLean, 0.35f);
        const Quaternion headDelta = Quaternion::Slerp(Quaternion::Identity(), fullLean, 0.20f);
        outPose.SetRotation(Animation::HumanBone::Spine, spineDelta);
        outPose.SetRotation(Animation::HumanBone::Chest, chestDelta);
        outPose.SetRotation(Animation::HumanBone::Head, headDelta);
        torsoWorld = (rootRot * spineDelta * chestDelta).Normalized();
    }
    else
    {
        outPose.SetRotation(Animation::HumanBone::Spine, Quaternion::Identity());
        outPose.SetRotation(Animation::HumanBone::Chest, Quaternion::Identity());
        outPose.SetRotation(Animation::HumanBone::Head, Quaternion::Identity());
    }

    const Quaternion invTorso = torsoWorld.Conjugated();
    const Vector3 leftShoulderWorld = rootPos + torsoWorld.Rotate(Vector3(-0.18f, kSpineLen, 0.0f));
    const Vector3 rightShoulderWorld = rootPos + torsoWorld.Rotate(Vector3(0.18f, kSpineLen, 0.0f));

    if (targets.HasLeftHandTarget && IsFiniteVec(targets.LeftHandTarget))
    {
        Quaternion upperWorld;
        Quaternion lowerLocal;
        SolveTwoBoneCanonical(leftShoulderWorld, targets.LeftHandTarget,
                              Vector3(-1.0f, 0.0f, 0.0f), torsoWorld.Rotate(Vector3(-0.4f, -0.5f, -0.7f)),
                              kUpperArmLen, kLowerArmLen, upperWorld, lowerLocal);
        outPose.SetRotation(Animation::HumanBone::LeftUpperArm, (invTorso * upperWorld).Normalized());
        outPose.SetRotation(Animation::HumanBone::LeftLowerArm, lowerLocal);
    }

    if (targets.HasRightHandTarget && IsFiniteVec(targets.RightHandTarget))
    {
        Quaternion upperWorld;
        Quaternion lowerLocal;
        SolveTwoBoneCanonical(rightShoulderWorld, targets.RightHandTarget,
                              Vector3(1.0f, 0.0f, 0.0f), torsoWorld.Rotate(Vector3(0.4f, -0.5f, -0.7f)),
                              kUpperArmLen, kLowerArmLen, upperWorld, lowerLocal);
        outPose.SetRotation(Animation::HumanBone::RightUpperArm, (invTorso * upperWorld).Normalized());
        outPose.SetRotation(Animation::HumanBone::RightLowerArm, lowerLocal);
    }

    const Vector3 leftHipWorld = rootPos + rootRot.Rotate(Vector3(-0.10f, 0.0f, 0.0f));
    const Vector3 rightHipWorld = rootPos + rootRot.Rotate(Vector3(0.10f, 0.0f, 0.0f));

    if (targets.HasLeftFootTarget && IsFiniteVec(targets.LeftFootTarget))
    {
        Quaternion upperWorld;
        Quaternion lowerLocal;
        SolveTwoBoneCanonical(leftHipWorld, targets.LeftFootTarget,
                              Vector3(0.0f, -1.0f, 0.0f), rootRot.Rotate(Vector3(0.0f, 0.0f, 1.0f)),
                              kUpperLegLen, kLowerLegLen, upperWorld, lowerLocal);
        outPose.SetRotation(Animation::HumanBone::LeftUpperLeg, (invRoot * upperWorld).Normalized());
        outPose.SetRotation(Animation::HumanBone::LeftLowerLeg, lowerLocal);
    }

    if (targets.HasRightFootTarget && IsFiniteVec(targets.RightFootTarget))
    {
        Quaternion upperWorld;
        Quaternion lowerLocal;
        SolveTwoBoneCanonical(rightHipWorld, targets.RightFootTarget,
                              Vector3(0.0f, -1.0f, 0.0f), rootRot.Rotate(Vector3(0.0f, 0.0f, 1.0f)),
                              kUpperLegLen, kLowerLegLen, upperWorld, lowerLocal);
        outPose.SetRotation(Animation::HumanBone::RightUpperLeg, (invRoot * upperWorld).Normalized());
        outPose.SetRotation(Animation::HumanBone::RightLowerLeg, lowerLocal);
    }

    outPose.Sanitize();
}

} // namespace GameEngine::AjianMotion
