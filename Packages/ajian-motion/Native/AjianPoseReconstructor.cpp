#include "AjianPoseReconstructor.h"

#include "Animation/HumanBone.h"
#include "Mathematics/Angle.h"
#include "Mathematics/Interpolation.h"
#include "Mathematics/Quaternion.h"

#include <algorithm>
#include <cmath>
#include <numbers>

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
constexpr float kPi = std::numbers::pi_v<float>;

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
        return Quaternion::FromAxisAngle(ortho.NormalizeOrZero(), kPi);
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
                           Quaternion& outLowerLocal,
                           float& outExtensionRatio)
{
    const Vector3 toTarget = target - origin;
    const float rawDist = toTarget.Length();
    const float minReach = std::abs(len1 - len2) + 1e-3f;
    const float maxReach = (len1 + len2) - 1e-3f;
    const float dist = std::clamp(rawDist, minReach, maxReach);
    outExtensionRatio = Math::Clamp01(rawDist / (len1 + len2));
    const Vector3 dir = (rawDist > 1e-5f) ? (toTarget / rawDist) : restAxis;

    const float cosUpper = std::clamp((len1 * len1 + dist * dist - len2 * len2) / (2.0f * len1 * dist), -1.0f, 1.0f);
    const float cosKnee = std::clamp((len1 * len1 + len2 * len2 - dist * dist) / (2.0f * len1 * len2), -1.0f, 1.0f);
    const float upperAngle = std::acos(cosUpper);
    const float bendAngle = kPi - std::acos(cosKnee);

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

Quaternion ComputeClavicleFollowThrough(const Vector3& shoulderOrigin,
                                        const Vector3& handTarget,
                                        const Quaternion& invTorso,
                                        float sideSign,
                                        float strength)
{
    const Vector3 rel = invTorso.Rotate(handTarget - shoulderOrigin);
    const float elevDeg = std::clamp((rel.y - 0.05f) * 32.0f, -8.0f, 22.0f) * strength;
    const float protractDeg = std::clamp((rel.z - 0.15f) * 28.0f, -12.0f, 20.0f) * strength;
    const Quaternion elev = Quaternion::FromAxisAngle(Vector3(0.0f, 0.0f, 1.0f),
                                                      Mathematics::ToRadians(sideSign * elevDeg));
    const Quaternion protract = Quaternion::FromAxisAngle(Vector3(0.0f, 1.0f, 0.0f),
                                                          Mathematics::ToRadians(-sideSign * protractDeg));
    return (protract * elev).Normalized();
}

} // namespace

void ReconstructPoseFromSparseTargets(const AjianSparseTargets& targets,
                                      Animation::CanonicalHumanoidPose& outPose)
{
    outPose.Reset();

    const bool mediumDensity = (targets.InputPoseCount >= 13u);
    const bool fullDensity = (targets.InputPoseCount >= 21u);

    Vector3 rootPos = IsFiniteVec(targets.RootPosition) ? targets.RootPosition : Vector3(0.0f, 0.96f, 0.0f);
    const float yaw = std::isfinite(targets.RootYawRadians) ? targets.RootYawRadians : 0.0f;

    // For 13/21 input pose reconstruction, subtly settle pelvis height and roll toward the support feet.
    float pelvisRollRad = 0.0f;
    if (mediumDensity && targets.HasLeftFootTarget && targets.HasRightFootTarget &&
        IsFiniteVec(targets.LeftFootTarget) && IsFiniteVec(targets.RightFootTarget))
    {
        const float footLiftDiff = targets.LeftFootTarget.y - targets.RightFootTarget.y;
        const float rollGain = fullDensity ? 0.22f : 0.14f;
        pelvisRollRad = std::clamp(footLiftDiff * rollGain, -0.18f, 0.18f);
        const float minFootY = std::min(targets.LeftFootTarget.y, targets.RightFootTarget.y);
        const float drop = std::clamp((targets.LeftFootTarget.z - targets.RightFootTarget.z) * 0.04f, -0.05f, 0.05f);
        rootPos.y = std::max(0.55f, rootPos.y + std::clamp(minFootY - 0.06f, -0.15f, 0.20f) - std::abs(drop));
    }

    const Quaternion rootRot =
        (Quaternion::FromAxisAngle(Vector3(0.0f, 1.0f, 0.0f), yaw) *
         Quaternion::FromAxisAngle(Vector3(0.0f, 0.0f, 1.0f), pelvisRollRad)).Normalized();
    const Quaternion invRoot = rootRot.Conjugated();

    outPose.SetRootTranslation(rootPos);
    outPose.SetRotation(Animation::HumanBone::Hips, rootRot);

    // Upper body inclination and twist distribution from head + hand targets.
    Quaternion torsoWorld = rootRot;
    float upperTwistRad = 0.0f;
    if (mediumDensity && targets.HasLeftHandTarget && targets.HasRightHandTarget &&
        IsFiniteVec(targets.LeftHandTarget) && IsFiniteVec(targets.RightHandTarget))
    {
        const Vector3 leftLocal = invRoot.Rotate(targets.LeftHandTarget - rootPos);
        const Vector3 rightLocal = invRoot.Rotate(targets.RightHandTarget - rootPos);
        const float twistGain = fullDensity ? 0.35f : 0.20f;
        upperTwistRad = std::clamp((leftLocal.z - rightLocal.z) * twistGain, -0.40f, 0.40f);
    }

    if (targets.HasHeadTarget && IsFiniteVec(targets.HeadTarget))
    {
        const Vector3 headLocal = invRoot.Rotate(targets.HeadTarget - rootPos);
        const Vector3 desiredUp = headLocal.NormalizeOrZero();
        const Quaternion fullLean = FromToRotation(Vector3(0.0f, 1.0f, 0.0f), desiredUp);
        const Quaternion twistQ = Quaternion::FromAxisAngle(Vector3(0.0f, 1.0f, 0.0f), upperTwistRad);

        const Quaternion spineDelta =
            (Quaternion::Slerp(Quaternion::Identity(), fullLean, mediumDensity ? 0.35f : 0.45f) *
             Quaternion::Slerp(Quaternion::Identity(), twistQ, 0.35f)).Normalized();
        const Quaternion chestDelta =
            (Quaternion::Slerp(Quaternion::Identity(), fullLean, mediumDensity ? 0.30f : 0.35f) *
             Quaternion::Slerp(Quaternion::Identity(), twistQ, 0.45f)).Normalized();
        const Quaternion upperChestDelta =
            mediumDensity
                ? (Quaternion::Slerp(Quaternion::Identity(), fullLean, 0.15f) *
                   Quaternion::Slerp(Quaternion::Identity(), twistQ, 0.20f)).Normalized()
                : Quaternion::Identity();
        const Quaternion neckDelta =
            fullDensity ? Quaternion::Slerp(Quaternion::Identity(), fullLean, 0.10f) : Quaternion::Identity();
        const Quaternion headDelta =
            Quaternion::Slerp(Quaternion::Identity(), fullLean, fullDensity ? 0.10f : 0.20f);

        outPose.SetRotation(Animation::HumanBone::Spine, spineDelta);
        outPose.SetRotation(Animation::HumanBone::Chest, chestDelta);
        outPose.SetRotation(Animation::HumanBone::UpperChest, upperChestDelta);
        outPose.SetRotation(Animation::HumanBone::Neck, neckDelta);
        outPose.SetRotation(Animation::HumanBone::Head, headDelta);
        torsoWorld = (rootRot * spineDelta * chestDelta * upperChestDelta).Normalized();
    }
    else
    {
        outPose.SetRotation(Animation::HumanBone::Spine, Quaternion::Identity());
        outPose.SetRotation(Animation::HumanBone::Chest, Quaternion::Identity());
        outPose.SetRotation(Animation::HumanBone::UpperChest, Quaternion::Identity());
        outPose.SetRotation(Animation::HumanBone::Neck, Quaternion::Identity());
        outPose.SetRotation(Animation::HumanBone::Head, Quaternion::Identity());
    }

    const Quaternion invTorso = torsoWorld.Conjugated();
    const Vector3 leftShoulderWorld = rootPos + torsoWorld.Rotate(Vector3(-0.18f, kSpineLen, 0.0f));
    const Vector3 rightShoulderWorld = rootPos + torsoWorld.Rotate(Vector3(0.18f, kSpineLen, 0.0f));
    const float clavicleStrength = fullDensity ? 1.0f : (mediumDensity ? 0.6f : 0.0f);

    if (targets.HasLeftHandTarget && IsFiniteVec(targets.LeftHandTarget))
    {
        Quaternion clavLocal = Quaternion::Identity();
        if (clavicleStrength > 0.0f)
            clavLocal = ComputeClavicleFollowThrough(leftShoulderWorld, targets.LeftHandTarget, invTorso, -1.0f, clavicleStrength);
        outPose.SetRotation(Animation::HumanBone::LeftShoulder, clavLocal);

        const Quaternion shoulderWorld = (torsoWorld * clavLocal).Normalized();
        const Vector3 elbowPole = shoulderWorld.Rotate(fullDensity ? Vector3(-0.45f, -0.42f, -0.78f)
                                                                   : Vector3(-0.40f, -0.50f, -0.70f));
        Quaternion upperWorld;
        Quaternion lowerLocal;
        float ext = 0.0f;
        SolveTwoBoneCanonical(leftShoulderWorld, targets.LeftHandTarget,
                              Vector3(-1.0f, 0.0f, 0.0f), elbowPole,
                              kUpperArmLen, kLowerArmLen, upperWorld, lowerLocal, ext);
        outPose.SetRotation(Animation::HumanBone::LeftUpperArm, (shoulderWorld.Conjugated() * upperWorld).Normalized());
        outPose.SetRotation(Animation::HumanBone::LeftLowerArm, lowerLocal);

        if (fullDensity)
        {
            const float wristPitch = Mathematics::ToRadians(Math::Lerp(-10.0f, 12.0f, ext));
            outPose.SetRotation(Animation::HumanBone::LeftHand,
                                Quaternion::FromAxisAngle(Vector3(0.0f, 0.0f, 1.0f), wristPitch));
        }
    }

    if (targets.HasRightHandTarget && IsFiniteVec(targets.RightHandTarget))
    {
        Quaternion clavLocal = Quaternion::Identity();
        if (clavicleStrength > 0.0f)
            clavLocal = ComputeClavicleFollowThrough(rightShoulderWorld, targets.RightHandTarget, invTorso, 1.0f, clavicleStrength);
        outPose.SetRotation(Animation::HumanBone::RightShoulder, clavLocal);

        const Quaternion shoulderWorld = (torsoWorld * clavLocal).Normalized();
        const Vector3 elbowPole = shoulderWorld.Rotate(fullDensity ? Vector3(0.45f, -0.42f, -0.78f)
                                                                   : Vector3(0.40f, -0.50f, -0.70f));
        Quaternion upperWorld;
        Quaternion lowerLocal;
        float ext = 0.0f;
        SolveTwoBoneCanonical(rightShoulderWorld, targets.RightHandTarget,
                              Vector3(1.0f, 0.0f, 0.0f), elbowPole,
                              kUpperArmLen, kLowerArmLen, upperWorld, lowerLocal, ext);
        outPose.SetRotation(Animation::HumanBone::RightUpperArm, (shoulderWorld.Conjugated() * upperWorld).Normalized());
        outPose.SetRotation(Animation::HumanBone::RightLowerArm, lowerLocal);

        if (fullDensity)
        {
            const float wristPitch = Mathematics::ToRadians(Math::Lerp(10.0f, -12.0f, ext));
            outPose.SetRotation(Animation::HumanBone::RightHand,
                                Quaternion::FromAxisAngle(Vector3(0.0f, 0.0f, 1.0f), wristPitch));
        }
    }

    const Vector3 leftHipWorld = rootPos + rootRot.Rotate(Vector3(-0.10f, 0.0f, 0.0f));
    const Vector3 rightHipWorld = rootPos + rootRot.Rotate(Vector3(0.10f, 0.0f, 0.0f));

    if (targets.HasLeftFootTarget && IsFiniteVec(targets.LeftFootTarget))
    {
        Quaternion upperWorld;
        Quaternion lowerLocal;
        float ext = 0.0f;
        SolveTwoBoneCanonical(leftHipWorld, targets.LeftFootTarget,
                              Vector3(0.0f, -1.0f, 0.0f), rootRot.Rotate(Vector3(0.0f, 0.0f, 1.0f)),
                              kUpperLegLen, kLowerLegLen, upperWorld, lowerLocal, ext);
        outPose.SetRotation(Animation::HumanBone::LeftUpperLeg, (invRoot * upperWorld).Normalized());
        outPose.SetRotation(Animation::HumanBone::LeftLowerLeg, lowerLocal);
        if (mediumDensity)
        {
            const Quaternion lowerWorld = (upperWorld * lowerLocal).Normalized();
            const Quaternion levelFoot = (lowerWorld.Conjugated() * rootRot).Normalized();
            outPose.SetRotation(Animation::HumanBone::LeftFoot,
                                Quaternion::Slerp(Quaternion::Identity(), levelFoot, fullDensity ? 0.85f : 0.55f));
            if (fullDensity)
            {
                const float toeLift = Mathematics::ToRadians(std::clamp((targets.LeftFootTarget.y - 0.06f) * 45.0f, -8.0f, 20.0f));
                outPose.SetRotation(Animation::HumanBone::LeftToes, Quaternion::FromAxisAngle(Vector3(1.0f, 0.0f, 0.0f), toeLift));
            }
        }
    }

    if (targets.HasRightFootTarget && IsFiniteVec(targets.RightFootTarget))
    {
        Quaternion upperWorld;
        Quaternion lowerLocal;
        float ext = 0.0f;
        SolveTwoBoneCanonical(rightHipWorld, targets.RightFootTarget,
                              Vector3(0.0f, -1.0f, 0.0f), rootRot.Rotate(Vector3(0.0f, 0.0f, 1.0f)),
                              kUpperLegLen, kLowerLegLen, upperWorld, lowerLocal, ext);
        outPose.SetRotation(Animation::HumanBone::RightUpperLeg, (invRoot * upperWorld).Normalized());
        outPose.SetRotation(Animation::HumanBone::RightLowerLeg, lowerLocal);
        if (mediumDensity)
        {
            const Quaternion lowerWorld = (upperWorld * lowerLocal).Normalized();
            const Quaternion levelFoot = (lowerWorld.Conjugated() * rootRot).Normalized();
            outPose.SetRotation(Animation::HumanBone::RightFoot,
                                Quaternion::Slerp(Quaternion::Identity(), levelFoot, fullDensity ? 0.85f : 0.55f));
            if (fullDensity)
            {
                const float toeLift = Mathematics::ToRadians(std::clamp((targets.RightFootTarget.y - 0.06f) * 45.0f, -8.0f, 20.0f));
                outPose.SetRotation(Animation::HumanBone::RightToes, Quaternion::FromAxisAngle(Vector3(1.0f, 0.0f, 0.0f), toeLift));
            }
        }
    }

    outPose.Sanitize();
}

} // namespace GameEngine::AjianMotion
