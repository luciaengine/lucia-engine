#include "KimodoConstraintSolver.h"

#include "Mathematics/Interpolation.h"
#include "Types/Fnv1a.h"
#include "Types/StringUtils.h"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace GameEngine::KimodoMotion
{
namespace
{

using Animation::CanonicalHumanoidPose;
using Animation::HumanBone;
using Mathematics::Quaternion;
using Mathematics::Vector3;

constexpr float kPi = std::numbers::pi_v<float>;
constexpr float kTwoPi = 2.0f * kPi;
constexpr float kDegToRad = kPi / 180.0f;

struct SampleVariation
{
    float CadenceScale = 1.0f;
    float PhaseOffset = 0.0f;
    float ArmAmplitudeScale = 1.0f;
    float SwayScale = 1.0f;
    float TorsoLeanBias = 0.0f;
    float HeadYawBias = 0.0f;
    float LateralArcBias = 0.0f;
    float StepRipple = 0.0f;
};

float HashToSignedUnit(uint64 hash)
{
    const uint32 bits = static_cast<uint32>((hash >> 16u) & 0x00FFFFFFu);
    const float u = static_cast<float>(bits) / static_cast<float>(0x00FFFFFFu);
    return u * 2.0f - 1.0f;
}

SampleVariation ComputeSampleVariation(const KimodoMotionRequest& request)
{
    const uint64 base = Hashing::HashCombine(
        Hashing::HashCombine(Hashing::kFnv1a64OffsetBasis, static_cast<uint64>(request.Seed)),
        static_cast<uint64>(request.SampleIndex) * 0x9E3779B97F4A7C15ULL + 17ULL);
    const uint64 h0 = Hashing::HashCombine(base, 101u);
    const uint64 h1 = Hashing::HashCombine(base, 211u);
    const uint64 h2 = Hashing::HashCombine(base, 307u);
    const uint64 h3 = Hashing::HashCombine(base, 401u);
    const uint64 h4 = Hashing::HashCombine(base, 503u);
    const uint64 h5 = Hashing::HashCombine(base, 607u);
    const uint64 h6 = Hashing::HashCombine(base, 709u);

    const float cfgTextScale = request.UseCfg
        ? std::clamp(0.65f + 0.175f * request.CfgTextWeight, 0.5f, 1.8f)
        : 0.75f;
    const float cfgConstraintDamp = request.UseCfg
        ? (1.0f / (1.0f + 0.25f * std::max(0.0f, request.CfgConstraintWeight)))
        : 1.0f;
    const float marginScale = Math::Clamp01(std::max(0.0f, request.RootMargin) / 0.12f);
    const float stepsFactor = 1.0f - Math::Clamp01((static_cast<float>(request.DiffusionSteps) - 10.0f) / 90.0f);

    SampleVariation v;
    v.CadenceScale = 1.0f + 0.11f * HashToSignedUnit(h0);
    v.PhaseOffset = 0.65f * HashToSignedUnit(h1);
    v.ArmAmplitudeScale = cfgTextScale * (1.0f + 0.16f * HashToSignedUnit(h2));
    v.SwayScale = (0.75f + 0.5f * marginScale) * (1.0f + 0.18f * HashToSignedUnit(h3));
    v.TorsoLeanBias = 0.055f * cfgTextScale * HashToSignedUnit(h4);
    v.HeadYawBias = 0.14f * HashToSignedUnit(h5);
    v.LateralArcBias = 0.14f * cfgConstraintDamp * (0.25f + 0.75f * marginScale) * HashToSignedUnit(h6);
    v.StepRipple = 0.018f * stepsFactor;
    return v;
}

float WrapAngle(float rad)
{
    while (rad > kPi) rad -= kTwoPi;
    while (rad < -kPi) rad += kTwoPi;
    return rad;
}

float LerpAngle(float a, float b, float t)
{
    return Math::Lerp(a, a + WrapAngle(b - a), Math::Clamp01(t));
}

float CatmullRom(float p0, float p1, float p2, float p3, float t)
{
    const float t2 = t * t;
    const float t3 = t2 * t;
    return 0.5f * ((2.0f * p1) +
                   (-p0 + p2) * t +
                   (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3) * t2 +
                   (-p0 + 3.0f * p1 - 3.0f * p2 + p3) * t3);
}

float SmoothWindow(float dist, float radius)
{
    if (radius <= 1e-5f)
        return (dist <= 1e-4f) ? 1.0f : 0.0f;
    const float u = Math::Clamp01(1.0f - dist / radius);
    return u * u * (3.0f - 2.0f * u);
}

Quaternion FromEulerXYZ(float pitchRad, float yawRad, float rollRad)
{
    const Quaternion qx = Quaternion::FromAxisAngle(Vector3(1.0f, 0.0f, 0.0f), pitchRad);
    const Quaternion qy = Quaternion::FromAxisAngle(Vector3(0.0f, 1.0f, 0.0f), yawRad);
    const Quaternion qz = Quaternion::FromAxisAngle(Vector3(0.0f, 0.0f, 1.0f), rollRad);
    return (qy * qx * qz).Normalized();
}

Vector3 ToEulerPitchYawRoll(const Quaternion& q)
{
    const glm::vec3 e = glm::eulerAngles(q.Normalized().GetGLM());
    return Vector3(e.x, e.y, e.z);
}

Quaternion FromToRotation(const Vector3& fromDir, const Vector3& toDir)
{
    const Vector3 f = fromDir.NormalizeOr(Vector3(0.0f, -1.0f, 0.0f));
    const Vector3 t = toDir.NormalizeOr(Vector3(0.0f, -1.0f, 0.0f));
    const float dot = std::clamp(Vector3::Dot(f, t), -1.0f, 1.0f);
    if (dot > 0.9999f)
        return Quaternion::Identity();
    if (dot < -0.9999f)
    {
        Vector3 ortho = Vector3::Cross(f, Vector3(1.0f, 0.0f, 0.0f));
        if (ortho.LengthSquared() < 1e-4f)
            ortho = Vector3::Cross(f, Vector3(0.0f, 0.0f, 1.0f));
        return Quaternion::FromAxisAngle(ortho.NormalizeOr(Vector3(0.0f, 0.0f, 1.0f)), kPi);
    }
    const Vector3 axis = Vector3::Cross(f, t).NormalizeOr(Vector3(0.0f, 1.0f, 0.0f));
    return Quaternion::FromAxisAngle(axis, std::acos(dot)).Normalized();
}

float GetHipHeight(KimodoSkeletonKind kind)
{
    return (kind == KimodoSkeletonKind::G1) ? 0.78f : 0.96f;
}

float GetArmScale(KimodoSkeletonKind kind)
{
    return (kind == KimodoSkeletonKind::G1) ? 0.76f : 1.0f;
}

Vector3 GetChainWorldPoint(const std::vector<Vector3>& offsets,
                           const std::vector<Quaternion>& localRots,
                           const Vector3& rootWorldPos)
{
    Vector3 pos = rootWorldPos;
    Quaternion rot = Quaternion::Identity();
    for (size_t i = 0u; i < offsets.size(); ++i)
    {
        if (i < localRots.size())
            rot = (rot * localRots[i]).Normalized();
        pos = pos + rot.Rotate(offsets[i]);
    }
    return pos;
}

struct LimbSpec
{
    HumanBone UpperBone;
    HumanBone LowerBone;
    HumanBone EndBone;
    bool IsLeft;
    bool IsLeg;
};

bool ResolveLimbSpec(HumanBone effector, LimbSpec& outSpec)
{
    switch (effector)
    {
    case HumanBone::LeftHand:
        outSpec = {HumanBone::LeftUpperArm, HumanBone::LeftLowerArm, HumanBone::LeftHand, true, false};
        return true;
    case HumanBone::RightHand:
        outSpec = {HumanBone::RightUpperArm, HumanBone::RightLowerArm, HumanBone::RightHand, false, false};
        return true;
    case HumanBone::LeftFoot:
        outSpec = {HumanBone::LeftUpperLeg, HumanBone::LeftLowerLeg, HumanBone::LeftFoot, true, true};
        return true;
    case HumanBone::RightFoot:
        outSpec = {HumanBone::RightUpperLeg, HumanBone::RightLowerLeg, HumanBone::RightFoot, false, true};
        return true;
    default:
        return false;
    }
}

void GetLimbSegments(KimodoSkeletonKind kind, const LimbSpec& spec, Vector3& outUpperOffset, Vector3& outLowerOffset)
{
    const float s = (kind == KimodoSkeletonKind::G1) ? 0.76f : 1.0f;
    if (spec.IsLeg)
    {
        outUpperOffset = Vector3(0.0f, -0.44f * s, 0.0f);
        outLowerOffset = Vector3(0.0f, -0.42f * s, 0.0f);
    }
    else
    {
        const float dir = spec.IsLeft ? -1.0f : 1.0f;
        outUpperOffset = Vector3(dir * 0.28f * s, 0.0f, 0.0f);
        outLowerOffset = Vector3(dir * 0.25f * s, 0.0f, 0.0f);
    }
}

Quaternion GetBoneWorldRotation(const CanonicalHumanoidPose& pose, HumanBone bone)
{
    std::array<HumanBone, 8> chain{};
    size_t depth = 0u;
    switch (bone)
    {
    case HumanBone::LeftUpperArm:
        chain = {HumanBone::Hips, HumanBone::Spine, HumanBone::Chest, HumanBone::UpperChest, HumanBone::LeftShoulder};
        depth = 5u;
        break;
    case HumanBone::RightUpperArm:
        chain = {HumanBone::Hips, HumanBone::Spine, HumanBone::Chest, HumanBone::UpperChest, HumanBone::RightShoulder};
        depth = 5u;
        break;
    case HumanBone::LeftUpperLeg:
    case HumanBone::RightUpperLeg:
        chain = {HumanBone::Hips};
        depth = 1u;
        break;
    default:
        break;
    }

    Quaternion q = Quaternion::Identity();
    for (size_t i = 0u; i < depth; ++i)
        q = (q * pose.GetRotation(chain[i])).Normalized();
    return q;
}

void ApplyLimbIK(CanonicalHumanoidPose& pose,
                 KimodoSkeletonKind kind,
                 const LimbSpec& spec,
                 const Vector3& targetWorld,
                 float weight)
{
    const float w = Math::Clamp01(weight);
    if (w <= 1e-4f)
        return;

    const Vector3 upperPos = ComputeCanonicalBoneWorldPosition(pose, kind, spec.UpperBone);
    const Quaternion parentWorldRot = GetBoneWorldRotation(pose, spec.UpperBone);
    const Quaternion parentInv = parentWorldRot.Conjugated();

    Vector3 upperOffset{};
    Vector3 lowerOffset{};
    GetLimbSegments(kind, spec, upperOffset, lowerOffset);

    const Vector3 localTarget = parentInv.Rotate(targetWorld - upperPos);
    const Vector3 poleLocal = spec.IsLeg
        ? Vector3(0.0f, 0.0f, 1.0f)
        : Vector3(0.0f, -0.35f, -0.94f);

    Quaternion solvedUpper{};
    Quaternion solvedLower{};
    if (!SolveTwoBoneIK(Vector3(0.0f, 0.0f, 0.0f), upperOffset, lowerOffset, localTarget, poleLocal, solvedUpper, solvedLower))
        return;

    const Quaternion curUpper = pose.GetRotation(spec.UpperBone);
    const Quaternion curLower = pose.GetRotation(spec.LowerBone);
    pose.SetRotation(spec.UpperBone, Quaternion::Slerp(curUpper, solvedUpper, w));
    pose.SetRotation(spec.LowerBone, Quaternion::Slerp(curLower, solvedLower, w));
}

void SynthesizeBasePose(KimodoMotionIntent intent,
                        KimodoSkeletonKind kind,
                        const KimodoTrajectorySample& traj,
                        float duration,
                        float turnSign,
                        const SampleVariation& variation,
                        CanonicalHumanoidPose& outPose)
{
    outPose.Reset();
    const float hipBase = GetHipHeight(kind);
    const float t = traj.TimeSeconds;
    const float phase = traj.StridePhase;
    const float s = std::sin(phase);
    const float c = std::cos(phase);
    const float armScale = GetArmScale(kind);
    const float u = (duration > 1e-4f) ? Math::Clamp01(t / duration) : 0.0f;

    float hipBob = 0.0f;
    float hipSway = 0.0f;
    float spinePitch = 0.0f;
    float spineYaw = 0.0f;
    float headPitch = 0.0f;
    float headYaw = 0.0f;

    float leftHipPitch = 0.0f;
    float rightHipPitch = 0.0f;
    float leftKneePitch = 0.0f;
    float rightKneePitch = 0.0f;
    float leftAnklePitch = 0.0f;
    float rightAnklePitch = 0.0f;

    float leftArmRoll = 1.25f;
    float rightArmRoll = -1.25f;
    float leftArmPitch = 0.0f;
    float rightArmPitch = 0.0f;
    float leftElbowPitch = 0.0f;
    float rightElbowPitch = 0.0f;
    float leftElbowYaw = 0.0f;
    float rightElbowYaw = 0.0f;

    switch (intent)
    {
    case KimodoMotionIntent::Walk:
        hipBob = 0.032f * std::abs(c);
        hipSway = 0.025f * s * variation.SwayScale;
        spinePitch = 0.05f + variation.TorsoLeanBias;
        spineYaw = -0.10f * s * variation.ArmAmplitudeScale;
        leftHipPitch = -0.46f * s;
        rightHipPitch = 0.46f * s;
        leftKneePitch = 0.62f * std::max(0.0f, c);
        rightKneePitch = 0.62f * std::max(0.0f, -c);
        leftAnklePitch = -0.22f * s;
        rightAnklePitch = 0.22f * s;
        leftArmPitch = 0.36f * s * variation.ArmAmplitudeScale;
        rightArmPitch = -0.36f * s * variation.ArmAmplitudeScale;
        leftElbowYaw = 0.30f + 0.14f * std::max(0.0f, s);
        rightElbowYaw = -0.30f - 0.14f * std::max(0.0f, -s);
        headYaw = variation.HeadYawBias * std::sin(u * kPi);
        break;
    case KimodoMotionIntent::Run:
        hipBob = 0.078f * std::abs(std::sin(phase));
        hipSway = 0.028f * s * variation.SwayScale;
        spinePitch = 0.20f + variation.TorsoLeanBias;
        spineYaw = -0.20f * s * variation.ArmAmplitudeScale;
        leftHipPitch = -0.82f * s;
        rightHipPitch = 0.82f * s;
        leftKneePitch = 1.15f * std::max(0.0f, c);
        rightKneePitch = 1.15f * std::max(0.0f, -c);
        leftAnklePitch = -0.34f * s;
        rightAnklePitch = 0.34f * s;
        leftArmPitch = 0.80f * s * variation.ArmAmplitudeScale;
        rightArmPitch = -0.80f * s * variation.ArmAmplitudeScale;
        leftArmRoll = 1.18f;
        rightArmRoll = -1.18f;
        leftElbowYaw = 1.15f;
        rightElbowYaw = -1.15f;
        headYaw = variation.HeadYawBias * 0.5f;
        break;
    case KimodoMotionIntent::Turn:
        hipBob = 0.018f * std::abs(std::sin(phase * 1.4f));
        spineYaw = turnSign * 0.28f * std::sin(u * kPi);
        headYaw = turnSign * 0.32f * std::sin(u * kPi) + variation.HeadYawBias * 0.4f;
        leftHipPitch = -0.20f * s;
        rightHipPitch = 0.20f * s;
        leftKneePitch = 0.28f * std::max(0.0f, c);
        rightKneePitch = 0.28f * std::max(0.0f, -c);
        leftArmRoll = 1.18f;
        rightArmRoll = -1.18f;
        leftElbowYaw = 0.25f;
        rightElbowYaw = -0.25f;
        break;
    case KimodoMotionIntent::Reach:
    {
        const float reach = std::sin(u * kPi);
        hipBob = -0.02f * reach;
        spinePitch = 0.14f * reach + variation.TorsoLeanBias * 0.5f;
        spineYaw = -0.18f * reach;
        rightArmRoll = Math::Lerp(-1.20f, -0.15f, reach);
        rightArmPitch = Math::Lerp(0.0f, -1.25f, reach);
        rightElbowYaw = Math::Lerp(-0.20f, -0.08f, reach);
        leftArmPitch = 0.16f * reach;
        leftElbowYaw = 0.30f;
        break;
    }
    case KimodoMotionIntent::Wave:
    {
        const float raise = SmoothWindow(std::abs(u - 0.5f), 0.55f);
        const float waveOsc = std::sin(t * 7.5f * variation.CadenceScale + variation.PhaseOffset);
        hipBob = 0.01f * std::sin(t * 2.2f);
        headYaw = 0.12f * waveOsc * raise + variation.HeadYawBias * 0.5f;
        rightArmRoll = Math::Lerp(-1.22f, 0.32f, raise);
        rightArmPitch = -0.22f * raise;
        rightElbowPitch = -0.55f * raise + 0.35f * waveOsc * raise * variation.ArmAmplitudeScale;
        rightElbowYaw = -0.20f * raise;
        leftArmRoll = 1.24f;
        leftElbowYaw = 0.24f;
        break;
    }
    case KimodoMotionIntent::Crouch:
    {
        const float depth = SmoothWindow(std::abs(u - 0.5f), 0.52f);
        hipBob = -0.32f * depth * armScale;
        spinePitch = 0.42f * depth + variation.TorsoLeanBias * 0.5f;
        headPitch = -0.28f * depth;
        leftHipPitch = -0.92f * depth;
        rightHipPitch = -0.92f * depth;
        leftKneePitch = 1.48f * depth;
        rightKneePitch = 1.48f * depth;
        leftAnklePitch = -0.52f * depth;
        rightAnklePitch = -0.52f * depth;
        leftArmRoll = Math::Lerp(1.24f, 0.95f, depth);
        rightArmRoll = Math::Lerp(-1.24f, -0.95f, depth);
        leftElbowYaw = 0.55f * depth;
        rightElbowYaw = -0.55f * depth;
        break;
    }
    case KimodoMotionIntent::PickUp:
    {
        const float dip = std::sin(u * kPi);
        hipBob = -0.38f * dip * armScale;
        spinePitch = 0.68f * dip;
        headPitch = -0.35f * dip;
        leftHipPitch = -0.85f * dip;
        rightHipPitch = -0.85f * dip;
        leftKneePitch = 1.25f * dip;
        rightKneePitch = 1.25f * dip;
        leftAnklePitch = -0.38f * dip;
        rightAnklePitch = -0.38f * dip;
        rightArmRoll = Math::Lerp(-1.22f, -0.25f, dip);
        rightArmPitch = -0.95f * dip;
        leftArmRoll = Math::Lerp(1.22f, 0.25f, dip);
        leftArmPitch = -0.82f * dip;
        break;
    }
    case KimodoMotionIntent::Balance:
    {
        const float sway = std::sin(t * 2.4f * variation.CadenceScale + variation.PhaseOffset);
        hipBob = -0.04f;
        hipSway = 0.045f * sway * variation.SwayScale;
        spineYaw = -0.08f * sway;
        leftHipPitch = -0.18f;
        rightHipPitch = 0.14f;
        leftKneePitch = 0.24f;
        rightKneePitch = 0.20f;
        leftArmRoll = 0.35f - 0.14f * sway * variation.ArmAmplitudeScale;
        rightArmRoll = -0.35f - 0.14f * sway * variation.ArmAmplitudeScale;
        leftElbowYaw = 0.22f;
        rightElbowYaw = -0.22f;
        break;
    }
    case KimodoMotionIntent::Idle:
    default:
    {
        const float breath = std::sin(t * 2.0f * variation.CadenceScale + variation.PhaseOffset);
        hipBob = 0.012f * breath;
        spinePitch = 0.025f * breath + variation.TorsoLeanBias * 0.4f;
        headYaw = 0.08f * std::sin(t * 0.9f + variation.PhaseOffset) + variation.HeadYawBias;
        leftArmRoll = 1.26f - 0.03f * breath;
        rightArmRoll = -1.26f + 0.03f * breath;
        leftElbowYaw = 0.18f;
        rightElbowYaw = -0.18f;
        break;
    }
    }

    if (variation.StepRipple > 1e-4f)
        spineYaw += variation.StepRipple * std::sin(t * 17.0f + variation.PhaseOffset);

    outPose.SetRootTranslation(Vector3(traj.RootX + hipSway, hipBase + hipBob + traj.RootY, traj.RootZ));
    outPose.SetRotation(HumanBone::Hips, FromEulerXYZ(0.0f, traj.HeadingRadians, hipSway * 1.4f));
    outPose.SetRotation(HumanBone::Spine, FromEulerXYZ(spinePitch * 0.45f, spineYaw * 0.5f, -hipSway * 0.8f));
    outPose.SetRotation(HumanBone::Chest, FromEulerXYZ(spinePitch * 0.35f, spineYaw * 0.5f, 0.0f));
    outPose.SetRotation(HumanBone::UpperChest, FromEulerXYZ(spinePitch * 0.20f, 0.0f, 0.0f));
    outPose.SetRotation(HumanBone::Neck, FromEulerXYZ(headPitch * 0.5f, headYaw * 0.5f, 0.0f));
    outPose.SetRotation(HumanBone::Head, FromEulerXYZ(headPitch * 0.5f, headYaw * 0.5f, 0.0f));

    outPose.SetRotation(HumanBone::LeftUpperArm, FromEulerXYZ(leftArmPitch, 0.0f, leftArmRoll));
    outPose.SetRotation(HumanBone::LeftLowerArm, FromEulerXYZ(0.0f, leftElbowYaw, 0.0f));
    outPose.SetRotation(HumanBone::RightUpperArm, FromEulerXYZ(rightArmPitch, 0.0f, rightArmRoll));
    outPose.SetRotation(HumanBone::RightLowerArm, FromEulerXYZ(rightElbowPitch, rightElbowYaw, 0.0f));

    outPose.SetRotation(HumanBone::LeftUpperLeg, FromEulerXYZ(leftHipPitch, 0.0f, 0.0f));
    outPose.SetRotation(HumanBone::LeftLowerLeg, FromEulerXYZ(leftKneePitch, 0.0f, 0.0f));
    outPose.SetRotation(HumanBone::LeftFoot, FromEulerXYZ(leftAnklePitch, 0.0f, 0.0f));
    outPose.SetRotation(HumanBone::RightUpperLeg, FromEulerXYZ(rightHipPitch, 0.0f, 0.0f));
    outPose.SetRotation(HumanBone::RightLowerLeg, FromEulerXYZ(rightKneePitch, 0.0f, 0.0f));
    outPose.SetRotation(HumanBone::RightFoot, FromEulerXYZ(rightAnklePitch, 0.0f, 0.0f));
    outPose.Sanitize();
}

KimodoStoredConstraint MakeWaypoint(float t, float x, float z, float headingDeg = 0.0f, bool hasHeading = false, bool dense = false)
{
    KimodoStoredConstraint c{};
    c.Kind = dense ? KimodoConstraintKind::DensePath2D : KimodoConstraintKind::RootWaypoint2D;
    c.HasHeading = hasHeading ? 1u : 0u;
    c.TimeSeconds = t;
    c.PosX = x;
    c.PosY = 0.0f;
    c.PosZ = z;
    c.HeadingDeg = headingDeg;
    c.Weight = 1.0f;
    return c;
}

KimodoStoredConstraint MakeEffector(float t, KimodoEffectorSlot slot, float x, float y, float z, float weight = 1.0f)
{
    KimodoStoredConstraint c{};
    c.Kind = KimodoConstraintKind::EndEffector;
    c.Effector = slot;
    c.TimeSeconds = t;
    c.PosX = x;
    c.PosY = y;
    c.PosZ = z;
    c.Weight = weight;
    return c;
}

KimodoStoredConstraint MakeFullBody(float t, KimodoMotionIntent preset, float x, float z, float headingDeg = 0.0f, float weight = 1.0f)
{
    KimodoStoredConstraint c{};
    c.Kind = KimodoConstraintKind::FullBodyKeyframe;
    c.PosePreset = static_cast<uint8>(preset);
    c.HasHeading = 1u;
    c.TimeSeconds = t;
    c.PosX = x;
    c.PosY = 0.0f;
    c.PosZ = z;
    c.HeadingDeg = headingDeg;
    c.Weight = weight;
    return c;
}

} // namespace

const char* KimodoMotionIntentToString(KimodoMotionIntent intent)
{
    switch (intent)
    {
    case KimodoMotionIntent::Idle: return "Idle";
    case KimodoMotionIntent::Walk: return "Walk";
    case KimodoMotionIntent::Run: return "Run";
    case KimodoMotionIntent::Turn: return "Turn";
    case KimodoMotionIntent::Reach: return "Reach";
    case KimodoMotionIntent::Wave: return "Wave";
    case KimodoMotionIntent::Crouch: return "Crouch";
    case KimodoMotionIntent::PickUp: return "PickUp";
    case KimodoMotionIntent::Balance: return "Balance";
    }
    return "Idle";
}

const char* KimodoDatasetToString(KimodoDataset dataset)
{
    switch (dataset)
    {
    case KimodoDataset::BonesSeed: return "Bones-SEED";
    case KimodoDataset::UnitreeG1: return "Unitree G1";
    }
    return "Bones-SEED";
}

const char* KimodoSkeletonProfileToString(KimodoSkeletonProfile profile)
{
    switch (profile)
    {
    case KimodoSkeletonProfile::Soma77: return "SOMA-77";
    case KimodoSkeletonProfile::Soma30Core: return "SOMA-30 Core";
    case KimodoSkeletonProfile::G1_34: return "G1-34";
    }
    return "SOMA-30 Core";
}

const char* KimodoModelVersionToString(KimodoModelVersion version)
{
    switch (version)
    {
    case KimodoModelVersion::LocalKinematicV1: return "Local Kinematic v1.0";
    case KimodoModelVersion::RemotePyTorchServer: return "Remote PyTorch Server";
    }
    return "Local Kinematic v1.0";
}

const char* KimodoConstraintKindToString(KimodoConstraintKind kind)
{
    switch (kind)
    {
    case KimodoConstraintKind::RootWaypoint2D: return "2D Root Waypoint";
    case KimodoConstraintKind::DensePath2D: return "2D Dense Path";
    case KimodoConstraintKind::EndEffector: return "End-Effector";
    case KimodoConstraintKind::FullBodyKeyframe: return "Full-Body Keyframe";
    }
    return "2D Root Waypoint";
}

const char* KimodoEffectorSlotToString(KimodoEffectorSlot slot)
{
    switch (slot)
    {
    case KimodoEffectorSlot::RightHand: return "Right Hand";
    case KimodoEffectorSlot::LeftHand: return "Left Hand";
    case KimodoEffectorSlot::RightFoot: return "Right Foot";
    case KimodoEffectorSlot::LeftFoot: return "Left Foot";
    }
    return "Right Hand";
}

const char* KimodoGizmoSpaceToString(KimodoGizmoSpace space)
{
    switch (space)
    {
    case KimodoGizmoSpace::World: return "World";
    case KimodoGizmoSpace::Local: return "Local";
    }
    return "Local";
}

HumanBone EffectorSlotToHumanBone(KimodoEffectorSlot slot)
{
    switch (slot)
    {
    case KimodoEffectorSlot::RightHand: return HumanBone::RightHand;
    case KimodoEffectorSlot::LeftHand: return HumanBone::LeftHand;
    case KimodoEffectorSlot::RightFoot: return HumanBone::RightFoot;
    case KimodoEffectorSlot::LeftFoot: return HumanBone::LeftFoot;
    }
    return HumanBone::RightHand;
}

KimodoEffectorSlot HumanBoneToEffectorSlot(HumanBone bone)
{
    switch (bone)
    {
    case HumanBone::LeftHand: return KimodoEffectorSlot::LeftHand;
    case HumanBone::RightFoot: return KimodoEffectorSlot::RightFoot;
    case HumanBone::LeftFoot: return KimodoEffectorSlot::LeftFoot;
    case HumanBone::RightHand:
    default: return KimodoEffectorSlot::RightHand;
    }
}

const std::vector<KimodoExamplePreset>& GetKimodoExamples()
{
    static const std::vector<KimodoExamplePreset> s_Examples = {
        {
            "Walk Forward",
            "Steady bipedal walk along a straight forward 2D root corridor.",
            "walk forward smoothly",
            4.0f,
            1.35f,
            false,
            {
                MakeWaypoint(0.0f, 0.0f, 0.0f, 0.0f, true),
                MakeWaypoint(4.0f, 0.0f, 5.2f, 0.0f, true),
            },
        },
        {
            "Run & Turn",
            "High-cadence run entering a sweeping left turn with explicit heading targets.",
            "run forward and turn left",
            4.5f,
            2.80f,
            false,
            {
                MakeWaypoint(0.0f, 0.0f, 0.0f, 0.0f, true),
                MakeWaypoint(2.25f, 0.0f, 4.5f, -35.0f, true),
                MakeWaypoint(4.5f, -2.8f, 7.2f, -85.0f, true),
            },
        },
        {
            "Curved Path Slalom",
            "Smooth dense 2D slalom path weaving around alternating ground-plane gates.",
            "walk slalom curve forward",
            6.0f,
            1.45f,
            true,
            {
                MakeWaypoint(0.0f, 0.0f, 0.0f, 0.0f, false, true),
                MakeWaypoint(1.5f, 1.1f, 1.8f, 0.0f, false, true),
                MakeWaypoint(3.0f, -1.1f, 3.8f, 0.0f, false, true),
                MakeWaypoint(4.5f, 1.1f, 5.8f, 0.0f, false, true),
                MakeWaypoint(6.0f, 0.0f, 7.6f, 0.0f, false, true),
            },
        },
        {
            "Reach & Pick Up",
            "Bimanual reach-and-lift constrained by dual hand end-effector IK targets.",
            "reach forward and pick up box",
            3.5f,
            0.0f,
            false,
            {
                MakeWaypoint(0.0f, 0.0f, 0.0f, 0.0f, true),
                MakeWaypoint(3.5f, 0.0f, 0.35f, 0.0f, true),
                MakeEffector(1.75f, KimodoEffectorSlot::RightHand, 0.34f, 0.72f, 0.62f, 1.0f),
                MakeEffector(1.75f, KimodoEffectorSlot::LeftHand, -0.28f, 0.78f, 0.58f, 1.0f),
            },
        },
        {
            "Wave Greeting",
            "Friendly overhead wave anchored by a high right-hand end-effector target.",
            "wave hello warmly",
            3.0f,
            0.0f,
            false,
            {
                MakeWaypoint(0.0f, 0.0f, 0.0f, 0.0f, true),
                MakeWaypoint(3.0f, 0.0f, 0.0f, 0.0f, true),
                MakeEffector(1.5f, KimodoEffectorSlot::RightHand, 0.38f, 1.66f, 0.28f, 0.9f),
            },
        },
        {
            "Crouch & Balance",
            "Deep crouch keyframe transitioning into steady stance with foot pins.",
            "crouch low and balance steady",
            4.0f,
            0.0f,
            false,
            {
                MakeWaypoint(0.0f, 0.0f, 0.0f, 0.0f, true),
                MakeWaypoint(4.0f, 0.0f, 0.0f, 0.0f, true),
                MakeFullBody(2.0f, KimodoMotionIntent::Crouch, 0.0f, 0.0f, 0.0f, 1.0f),
                MakeEffector(2.0f, KimodoEffectorSlot::LeftFoot, -0.15f, 0.06f, 0.02f, 0.85f),
                MakeEffector(2.0f, KimodoEffectorSlot::RightFoot, 0.15f, 0.06f, 0.02f, 0.85f),
            },
        },
        {
            "Multi-Waypoint Patrol",
            "Closed four-corner patrol loop with headings along each corridor.",
            "walk patrol route smoothly",
            8.0f,
            1.35f,
            false,
            {
                MakeWaypoint(0.0f, 0.0f, 0.0f, 0.0f, true),
                MakeWaypoint(2.0f, 0.0f, 3.0f, 45.0f, true),
                MakeWaypoint(4.0f, 2.5f, 3.0f, 135.0f, true),
                MakeWaypoint(6.0f, 2.5f, 0.0f, -135.0f, true),
                MakeWaypoint(8.0f, 0.0f, 0.0f, 0.0f, true),
            },
        },
    };
    return s_Examples;
}

bool ApplyKimodoExampleToComponent(uint32 exampleIndex, Components::KimodoMotion& comp)
{
    const auto& examples = GetKimodoExamples();
    if (exampleIndex >= examples.size())
        return false;

    const KimodoExamplePreset& ex = examples[exampleIndex];
    comp.ActiveExampleIndex = static_cast<uint8>(exampleIndex);
    comp.SetPrompt(ex.Prompt);
    comp.DurationSeconds = ex.DurationSeconds;
    comp.TargetSpeedMps = ex.TargetSpeedMps;
    comp.PlaybackTime = 0.0f;
    comp.ClearAllConstraints();
    comp.DensePath = ex.DensePath;

    bool foundEndWaypoint = false;
    for (const KimodoStoredConstraint& item : ex.Constraints)
    {
        comp.UpsertConstraint(item);
        if (item.Kind == KimodoConstraintKind::RootWaypoint2D ||
            item.Kind == KimodoConstraintKind::DensePath2D)
        {
            comp.WaypointEndX = item.PosX;
            comp.WaypointEndZ = item.PosZ;
            foundEndWaypoint = true;
        }
        else if (item.Kind == KimodoConstraintKind::EndEffector &&
                 item.Effector == KimodoEffectorSlot::RightHand)
        {
            comp.HandTargetX = item.PosX;
            comp.HandTargetY = item.PosY;
            comp.HandTargetZ = item.PosZ;
        }
    }
    if (!foundEndWaypoint)
    {
        comp.WaypointEndX = 0.0f;
        comp.WaypointEndZ = 0.0f;
    }
    if (comp.ConstraintCount > 0u)
        PopulateDraftFromConstraint(comp, 0u);
    ++comp.DirtyRevision;
    return true;
}

KimodoMotionRequest BuildKimodoRequestFromComponent(const Components::KimodoMotion& comp)
{
    KimodoMotionRequest req;
    req.Dataset = comp.Dataset;
    req.SkeletonKind = comp.SkeletonKind;
    req.Core30Only = comp.Core30Only;
    req.ModelVersion = comp.ModelVersion;
    req.Prompt = std::string(comp.GetPromptView());
    req.DurationSeconds = std::max(0.25f, std::isfinite(comp.DurationSeconds) ? comp.DurationSeconds : 4.0f);
    req.Fps = std::clamp(std::isfinite(comp.ModelFps) ? comp.ModelFps : 30.0f, 15.0f, 60.0f);
    req.TargetSpeedMps = std::max(0.0f, std::isfinite(comp.TargetSpeedMps) ? comp.TargetSpeedMps : 1.35f);
    req.Looping = comp.Looping;
    req.FootLockEnabled = comp.FootLockEnabled;
    req.Seed = comp.Seed;

    req.NumSamples = std::clamp(comp.NumSamples, 1u, 8u);
    req.SampleIndex = std::min(comp.ActiveSampleIndex, req.NumSamples - 1u);
    req.DiffusionSteps = std::clamp(comp.DiffusionSteps, 10u, 100u);
    req.UseCfg = comp.UseCfg;
    req.CfgTextWeight = std::clamp(std::isfinite(comp.CfgTextWeight) ? comp.CfgTextWeight : 2.0f, 0.0f, 10.0f);
    req.CfgConstraintWeight =
        std::clamp(std::isfinite(comp.CfgConstraintWeight) ? comp.CfgConstraintWeight : 2.0f, 0.0f, 10.0f);
    req.NumTransitionFrames = std::clamp(comp.NumTransitionFrames, 1u, 30u);
    req.UseSomaLayerSkin = comp.UseSomaLayerSkin;
    req.RootMargin = std::clamp(std::isfinite(comp.RootMargin) ? comp.RootMargin : 0.04f, 0.0f, 0.5f);
    req.RealRobotRotations = comp.RealRobotRotations;
    req.DensePathMode = comp.DensePath;

    const uint32 count = std::min(comp.ConstraintCount, kMaxKimodoConstraints);
    std::vector<KimodoStoredConstraint> densePoints;
    for (uint32 i = 0u; i < count; ++i)
    {
        const KimodoStoredConstraint& c = comp.Constraints[i];
        switch (c.Kind)
        {
        case KimodoConstraintKind::RootWaypoint2D:
            req.Waypoints.push_back(KimodoWaypoint2D{
                std::clamp(c.TimeSeconds, 0.0f, req.DurationSeconds),
                c.PosX,
                c.PosZ,
                c.HeadingDeg * kDegToRad,
                c.HasHeading != 0u,
            });
            break;
        case KimodoConstraintKind::DensePath2D:
            densePoints.push_back(c);
            break;
        case KimodoConstraintKind::EndEffector:
            req.EndEffectorConstraints.push_back(KimodoEndEffectorConstraint{
                std::clamp(c.TimeSeconds, 0.0f, req.DurationSeconds),
                EffectorSlotToHumanBone(c.Effector),
                Vector3(c.PosX, c.PosY, c.PosZ),
                Math::Clamp01(c.Weight),
            });
            break;
        case KimodoConstraintKind::FullBodyKeyframe:
        {
            const auto presetIntent = static_cast<KimodoMotionIntent>(
                std::min<uint8>(c.PosePreset, static_cast<uint8>(KimodoMotionIntent::Balance)));
            KimodoTrajectorySample refSample{};
            refSample.TimeSeconds = std::clamp(c.TimeSeconds, 0.0f, req.DurationSeconds);
            refSample.RootX = c.PosX;
            refSample.RootY = c.PosY;
            refSample.RootZ = c.PosZ;
            refSample.HeadingRadians = c.HeadingDeg * kDegToRad;
            refSample.StridePhase = refSample.TimeSeconds * 3.0f;
            CanonicalHumanoidPose keyPose;
            SynthesizeBasePose(presetIntent, req.SkeletonKind, refSample, req.DurationSeconds, 1.0f,
                               SampleVariation{}, keyPose);
            req.PoseKeyframes.push_back(KimodoPoseKeyframe{
                refSample.TimeSeconds,
                keyPose,
                Math::Clamp01(c.Weight),
            });
            break;
        }
        }
    }

    if (!densePoints.empty())
    {
        std::sort(densePoints.begin(), densePoints.end(),
                  [](const KimodoStoredConstraint& a, const KimodoStoredConstraint& b) {
                      return a.TimeSeconds < b.TimeSeconds;
                  });
        req.DensePath2D.reserve(densePoints.size());
        for (const KimodoStoredConstraint& dp : densePoints)
            req.DensePath2D.push_back(KimodoPathPoint2D{dp.PosX, dp.PosZ});
    }

    // Fallback quick endpoint when no explicit waypoints/dense path were authored.
    if (req.Waypoints.empty() && req.DensePath2D.empty())
    {
        const KimodoMotionIntent intent = ParseKimodoPromptIntent(req.Prompt);
        if ((std::fabs(comp.WaypointEndX) > 1e-3f || std::fabs(comp.WaypointEndZ) > 1e-3f) &&
            (intent == KimodoMotionIntent::Walk || intent == KimodoMotionIntent::Run))
        {
            req.Waypoints = {
                {0.0f, 0.0f, 0.0f, 0.0f, false},
                {req.DurationSeconds, comp.WaypointEndX, comp.WaypointEndZ, 0.0f, false},
            };
        }
    }

    // Optional quick right-hand IK constraint toggle.
    if (comp.UseHandConstraint)
    {
        req.EndEffectorConstraints.push_back(KimodoEndEffectorConstraint{
            req.DurationSeconds * 0.5f,
            HumanBone::RightHand,
            Vector3(comp.HandTargetX, comp.HandTargetY, comp.HandTargetZ),
            1.0f,
        });
    }

    return req;
}

bool SnapComponentToNearestConstraint(Components::KimodoMotion& comp)
{
    const uint32 count = std::min(comp.ConstraintCount, kMaxKimodoConstraints);
    if (count == 0u)
        return false;

    uint32 bestIdx = 0u;
    float bestDist = std::fabs(comp.Constraints[0].TimeSeconds - comp.PlaybackTime);
    for (uint32 i = 1u; i < count; ++i)
    {
        const float dist = std::fabs(comp.Constraints[i].TimeSeconds - comp.PlaybackTime);
        if (dist < bestDist)
        {
            bestDist = dist;
            bestIdx = i;
        }
    }

    comp.Playing = false;
    comp.PlaybackTime = std::clamp(comp.Constraints[bestIdx].TimeSeconds, 0.0f, std::max(0.1f, comp.DurationSeconds));
    PopulateDraftFromConstraint(comp, bestIdx);
    return true;
}

bool ResetConstraintAtCurrentTime(Components::KimodoMotion& comp)
{
    const uint32 count = std::min(comp.ConstraintCount, kMaxKimodoConstraints);
    if (count == 0u)
        return false;

    const int32 nearIdx = comp.FindConstraintNearTime(comp.PlaybackTime, 0.25f);
    const uint32 removeIdx = (nearIdx >= 0)
        ? static_cast<uint32>(nearIdx)
        : std::min(comp.ActiveConstraintIndex, count - 1u);
    const bool removed = comp.RemoveConstraintAt(removeIdx);
    if (removed && comp.ConstraintCount > 0u)
        PopulateDraftFromConstraint(comp, std::min(comp.ActiveConstraintIndex, comp.ConstraintCount - 1u));
    return removed;
}

bool PopulateDraftFromConstraint(Components::KimodoMotion& comp, uint32 index)
{
    const uint32 count = std::min(comp.ConstraintCount, kMaxKimodoConstraints);
    if (index >= count)
        return false;
    comp.ActiveConstraintIndex = index;
    comp.DraftConstraint = comp.Constraints[index];
    return true;
}

uint32 CommitDraftConstraint(Components::KimodoMotion& comp)
{
    KimodoStoredConstraint item = comp.DraftConstraint;
    item.TimeSeconds = std::clamp(item.TimeSeconds, 0.0f, std::max(0.1f, comp.DurationSeconds));
    item.Weight = Math::Clamp01(item.Weight);
    return comp.UpsertConstraint(item);
}

KimodoMotionIntent ParseKimodoPromptIntent(std::string_view prompt,
                                           float* outSuggestedSpeed,
                                           float* outSuggestedTurnSign)
{
    const std::string lower = GameEngine::ToLowerAscii(prompt);
    float speed = 0.0f;
    float turnSign = 1.0f;
    if (lower.find("left") != std::string::npos)
        turnSign = -1.0f;

    KimodoMotionIntent intent = KimodoMotionIntent::Idle;
    if (lower.find("pick up") != std::string::npos || lower.find("pickup") != std::string::npos || lower.find("lift") != std::string::npos)
    {
        intent = KimodoMotionIntent::PickUp;
        speed = 0.0f;
    }
    else if (lower.find("crouch") != std::string::npos || lower.find("duck") != std::string::npos || lower.find("squat") != std::string::npos)
    {
        intent = KimodoMotionIntent::Crouch;
        speed = 0.0f;
    }
    else if (lower.find("wave") != std::string::npos || lower.find("greet") != std::string::npos || lower.find("hello") != std::string::npos)
    {
        intent = KimodoMotionIntent::Wave;
        speed = 0.0f;
    }
    else if (lower.find("reach") != std::string::npos || lower.find("point") != std::string::npos || lower.find("grab") != std::string::npos)
    {
        intent = KimodoMotionIntent::Reach;
        speed = 0.0f;
    }
    else if (lower.find("balance") != std::string::npos || lower.find("steady") != std::string::npos)
    {
        intent = KimodoMotionIntent::Balance;
        speed = 0.0f;
    }
    else if (lower.find("run") != std::string::npos || lower.find("sprint") != std::string::npos || lower.find("jog") != std::string::npos)
    {
        intent = KimodoMotionIntent::Run;
        speed = (lower.find("sprint") != std::string::npos) ? 4.2f : 2.9f;
    }
    else if (lower.find("turn") != std::string::npos || lower.find("spin") != std::string::npos || lower.find("pivot") != std::string::npos)
    {
        intent = KimodoMotionIntent::Turn;
        speed = 0.35f;
    }
    else if (lower.find("walk") != std::string::npos || lower.find("stroll") != std::string::npos || lower.find("march") != std::string::npos)
    {
        intent = KimodoMotionIntent::Walk;
        speed = 1.35f;
    }

    if (outSuggestedSpeed)
        *outSuggestedSpeed = speed;
    if (outSuggestedTurnSign)
        *outSuggestedTurnSign = turnSign;
    return intent;
}

void SolveRootTrajectory(const KimodoMotionRequest& request,
                         KimodoMotionIntent intent,
                         float turnSign,
                         std::vector<KimodoTrajectorySample>& outTrajectory)
{
    const float duration = std::max(0.1f, std::isfinite(request.DurationSeconds) ? request.DurationSeconds : 4.0f);
    const float fps = std::clamp(std::isfinite(request.Fps) ? request.Fps : 30.0f, 5.0f, 120.0f);
    const size_t frameCount = std::max<size_t>(2u, static_cast<size_t>(std::round(duration * fps)) + 1u);
    const SampleVariation variation = ComputeSampleVariation(request);

    std::vector<KimodoWaypoint2D> knots;
    if (!request.Waypoints.empty())
    {
        knots = request.Waypoints;
        std::sort(knots.begin(), knots.end(), [](const KimodoWaypoint2D& a, const KimodoWaypoint2D& b) {
            return a.TimeSeconds < b.TimeSeconds;
        });
        // If dense path mode is requested on sparse waypoints, subdivide into smooth Catmull-Rom guide knots.
        if (request.DensePathMode && knots.size() >= 2u)
        {
            std::vector<KimodoWaypoint2D> denseKnots;
            constexpr size_t kSubSteps = 4u;
            denseKnots.reserve((knots.size() - 1u) * kSubSteps + 1u);
            for (size_t seg = 0u; seg + 1u < knots.size(); ++seg)
            {
                const KimodoWaypoint2D& k1 = knots[seg];
                const KimodoWaypoint2D& k2 = knots[seg + 1u];
                const KimodoWaypoint2D& k0 = (seg > 0u) ? knots[seg - 1u] : k1;
                const KimodoWaypoint2D& k3 = (seg + 2u < knots.size()) ? knots[seg + 2u] : k2;
                for (size_t s = 0u; s < kSubSteps; ++s)
                {
                    const float u = static_cast<float>(s) / static_cast<float>(kSubSteps);
                    denseKnots.push_back(KimodoWaypoint2D{
                        Math::Lerp(k1.TimeSeconds, k2.TimeSeconds, u),
                        CatmullRom(k0.X, k1.X, k2.X, k3.X, u),
                        CatmullRom(k0.Z, k1.Z, k2.Z, k3.Z, u),
                        (k1.HasHeading && k2.HasHeading) ? LerpAngle(k1.HeadingRadians, k2.HeadingRadians, u) : 0.0f,
                        k1.HasHeading && k2.HasHeading,
                    });
                }
            }
            denseKnots.push_back(knots.back());
            knots = std::move(denseKnots);
        }
    }
    else if (!request.DensePath2D.empty())
    {
        const size_t n = request.DensePath2D.size();
        knots.reserve(n);
        for (size_t i = 0u; i < n; ++i)
        {
            const float u = (n > 1u) ? static_cast<float>(i) / static_cast<float>(n - 1u) : 0.0f;
            knots.push_back(KimodoWaypoint2D{u * duration, request.DensePath2D[i].X, request.DensePath2D[i].Z, 0.0f, false});
        }
    }
    else
    {
        float suggestedSpeed = 0.0f;
        ParseKimodoPromptIntent(request.Prompt, &suggestedSpeed, nullptr);
        const float speed = (request.TargetSpeedMps > 0.01f && (intent == KimodoMotionIntent::Walk || intent == KimodoMotionIntent::Run))
            ? request.TargetSpeedMps
            : suggestedSpeed;

        if (intent == KimodoMotionIntent::Walk || intent == KimodoMotionIntent::Run)
        {
            const float dist = speed * duration;
            knots = {
                {0.0f, 0.0f, 0.0f, 0.0f, true},
                {duration, 0.0f, dist, 0.0f, true},
            };
        }
        else if (intent == KimodoMotionIntent::Turn)
        {
            knots = {
                {0.0f, 0.0f, 0.0f, 0.0f, true},
                {duration * 0.5f, turnSign * 0.15f, 0.25f, turnSign * (kPi * 0.5f), true},
                {duration, 0.0f, 0.30f, turnSign * kPi, true},
            };
        }
        else
        {
            knots = {
                {0.0f, 0.0f, 0.0f, 0.0f, true},
                {duration, 0.0f, 0.0f, 0.0f, true},
            };
        }
    }

    if (knots.size() == 1u)
    {
        KimodoWaypoint2D end = knots[0];
        end.TimeSeconds = duration;
        knots.push_back(end);
    }

    outTrajectory.clear();
    outTrajectory.reserve(frameCount);

    float stridePhase = variation.PhaseOffset;
    float prevX = knots.front().X;
    float prevZ = knots.front().Z;
    float prevHeading = knots.front().HasHeading ? knots.front().HeadingRadians : 0.0f;

    for (size_t f = 0u; f < frameCount; ++f)
    {
        const float t = (frameCount > 1u)
            ? (static_cast<float>(f) / static_cast<float>(frameCount - 1u)) * duration
            : 0.0f;

        size_t seg = 0u;
        while (seg + 1u < knots.size() && t > knots[seg + 1u].TimeSeconds)
            ++seg;
        if (seg + 1u >= knots.size())
            seg = knots.size() - 2u;

        const KimodoWaypoint2D& k1 = knots[seg];
        const KimodoWaypoint2D& k2 = knots[seg + 1u];
        const KimodoWaypoint2D& k0 = (seg > 0u) ? knots[seg - 1u] : k1;
        const KimodoWaypoint2D& k3 = (seg + 2u < knots.size()) ? knots[seg + 2u] : k2;

        const float span = std::max(1e-5f, k2.TimeSeconds - k1.TimeSeconds);
        const float localU = Math::Clamp01((t - k1.TimeSeconds) / span);

        // Catmull-Rom guarantees exact passage through every knot (k1 at u=0, k2 at u=1).
        float rx = CatmullRom(k0.X, k1.X, k2.X, k3.X, localU);
        float rz = CatmullRom(k0.Z, k1.Z, k2.Z, k3.Z, localU);

        // Apply deterministic per-sample lateral arc variation that vanishes at every knot.
        const float segDx = k2.X - k1.X;
        const float segDz = k2.Z - k1.Z;
        const float segLen = std::hypot(segDx, segDz);
        if (segLen > 0.05f && std::fabs(variation.LateralArcBias) > 1e-4f)
        {
            const float arcEnvelope = std::sin(localU * kPi);
            const float perpX = -segDz / segLen;
            const float perpZ = segDx / segLen;
            const float offset = variation.LateralArcBias * arcEnvelope * std::min(segLen * 0.25f, 1.0f);
            rx += perpX * offset;
            rz += perpZ * offset;
        }

        const float dx = rx - prevX;
        const float dz = rz - prevZ;
        const float stepDist = std::hypot(dx, dz);
        const float dt = (f > 0u) ? (duration / static_cast<float>(frameCount - 1u)) : (1.0f / fps);
        const float instSpeed = (f > 0u && dt > 1e-6f) ? (stepDist / dt) : 0.0f;

        float heading = prevHeading;
        if (k1.HasHeading && k2.HasHeading)
        {
            heading = LerpAngle(k1.HeadingRadians, k2.HeadingRadians, localU);
        }
        else if (stepDist > 1e-4f)
        {
            heading = LerpAngle(prevHeading, std::atan2(dx, dz), (f == 0u) ? 1.0f : 0.35f);
        }

        const float cadenceFreq = ((intent == KimodoMotionIntent::Run) ? 2.6f : 1.75f) * variation.CadenceScale;
        if (instSpeed > 0.05f || intent == KimodoMotionIntent::Walk || intent == KimodoMotionIntent::Run)
        {
            const float strideScale = ((intent == KimodoMotionIntent::Run) ? 1.35f : 1.0f) * variation.CadenceScale;
            stridePhase += std::max(instSpeed * strideScale * 2.2f,
                                    (intent == KimodoMotionIntent::Walk || intent == KimodoMotionIntent::Run) ? cadenceFreq : 0.0f) * dt;
        }
        else if (intent == KimodoMotionIntent::Turn)
        {
            stridePhase += 2.2f * variation.CadenceScale * dt;
        }

        const float c = std::cos(stridePhase);
        const bool moving = (instSpeed > 0.08f) || (intent == KimodoMotionIntent::Walk) ||
                            (intent == KimodoMotionIntent::Run) || (intent == KimodoMotionIntent::Turn);
        const bool leftContact = !moving || (c <= 0.12f);
        const bool rightContact = !moving || (c >= -0.12f);

        KimodoTrajectorySample sample;
        sample.TimeSeconds = t;
        sample.RootX = rx;
        sample.RootY = 0.0f;
        sample.RootZ = rz;
        sample.HeadingRadians = heading;
        sample.SpeedMps = instSpeed;
        sample.StridePhase = stridePhase;
        sample.LeftFootContact = leftContact;
        sample.RightFootContact = rightContact;
        outTrajectory.push_back(sample);

        prevX = rx;
        prevZ = rz;
        prevHeading = heading;
    }

    if (outTrajectory.size() > 1u)
        outTrajectory[0].SpeedMps = outTrajectory[1].SpeedMps;
}

bool SolveTwoBoneIK(const Vector3& rootPos,
                    const Vector3& midRestOffset,
                    const Vector3& endRestOffset,
                    const Vector3& targetWorldPos,
                    const Vector3& poleDirWorld,
                    Quaternion& outUpperRot,
                    Quaternion& outLowerRot)
{
    const float len1 = midRestOffset.Length();
    const float len2 = endRestOffset.Length();
    if (len1 < 1e-4f || len2 < 1e-4f)
        return false;

    const Vector3 toTarget = targetWorldPos - rootPos;
    const float rawDist = toTarget.Length();
    if (rawDist < 1e-4f)
        return false;

    const float maxReach = (len1 + len2) * 0.998f;
    const float minReach = std::max(0.01f, std::fabs(len1 - len2) * 1.005f);
    const float dist = std::clamp(rawDist, minReach, maxReach);
    const Vector3 targetDir = toTarget * (1.0f / rawDist);

    const float cosUpper = std::clamp(
        (len1 * len1 + dist * dist - len2 * len2) / (2.0f * len1 * dist), -1.0f, 1.0f);
    const float sinUpper = std::sqrt(std::max(0.0f, 1.0f - cosUpper * cosUpper));

    // Build orthonormal bend plane spanned by targetDir and poleDirWorld.
    Vector3 bendAxis = poleDirWorld - targetDir * Vector3::Dot(poleDirWorld, targetDir);
    if (bendAxis.LengthSquared() < 1e-5f)
    {
        bendAxis = Vector3::Cross(targetDir, Vector3(1.0f, 0.0f, 0.0f));
        if (bendAxis.LengthSquared() < 1e-5f)
            bendAxis = Vector3::Cross(targetDir, Vector3(0.0f, 0.0f, 1.0f));
    }
    bendAxis = bendAxis.NormalizeOr(Vector3(0.0f, 0.0f, 1.0f));

    const Vector3 desiredUpperDir = (targetDir * cosUpper + bendAxis * sinUpper).NormalizeOr(targetDir);
    const Vector3 midPos = rootPos + desiredUpperDir * len1;
    const Vector3 clampedTarget = rootPos + targetDir * dist;
    const Vector3 desiredLowerDir = (clampedTarget - midPos).NormalizeOr(targetDir);

    outUpperRot = FromToRotation(midRestOffset, desiredUpperDir);
    const Vector3 lowerRefInUpperSpace = outUpperRot.Conjugated().Rotate(desiredLowerDir);
    outLowerRot = FromToRotation(endRestOffset, lowerRefInUpperSpace);
    return true;
}

Vector3 ComputeCanonicalBoneWorldPosition(const CanonicalHumanoidPose& pose,
                                          KimodoSkeletonKind kind,
                                          HumanBone bone)
{
    const float s = (kind == KimodoSkeletonKind::G1) ? 0.76f : 1.0f;
    const Vector3 root = pose.HasRootTranslation ? pose.RootTranslation : Vector3(0.0f, GetHipHeight(kind), 0.0f);
    const Quaternion qHips = pose.GetRotation(HumanBone::Hips);
    const Quaternion qSpine = pose.GetRotation(HumanBone::Spine);
    const Quaternion qChest = pose.GetRotation(HumanBone::Chest);
    const Quaternion qUpperChest = pose.GetRotation(HumanBone::UpperChest);

    auto armBase = [&](bool left, Vector3& shoulderPos, Quaternion& upperChestWorld) {
        const Vector3 spinePos = root + qHips.Rotate(Vector3(0.0f, 0.10f * s, 0.0f));
        const Quaternion rSpine = (qHips * qSpine).Normalized();
        const Vector3 chestPos = spinePos + rSpine.Rotate(Vector3(0.0f, 0.13f * s, 0.0f));
        const Quaternion rChest = (rSpine * qChest).Normalized();
        const Vector3 uChestPos = chestPos + rChest.Rotate(Vector3(0.0f, 0.14f * s, 0.0f));
        upperChestWorld = (rChest * qUpperChest).Normalized();
        const float dir = left ? -1.0f : 1.0f;
        const HumanBone shBone = left ? HumanBone::LeftShoulder : HumanBone::RightShoulder;
        const Vector3 claviclePos = uChestPos + upperChestWorld.Rotate(Vector3(dir * 0.055f * s, 0.11f * s, 0.0f));
        upperChestWorld = (upperChestWorld * pose.GetRotation(shBone)).Normalized();
        shoulderPos = claviclePos + upperChestWorld.Rotate(Vector3(dir * 0.135f * s, -0.01f * s, 0.0f));
    };

    switch (bone)
    {
    case HumanBone::Hips:
        return root;
    case HumanBone::LeftUpperLeg:
        return root + qHips.Rotate(Vector3(-0.095f * s, -0.04f * s, 0.0f));
    case HumanBone::RightUpperLeg:
        return root + qHips.Rotate(Vector3(0.095f * s, -0.04f * s, 0.0f));
    case HumanBone::LeftFoot:
        return GetChainWorldPoint(
            {Vector3(-0.095f * s, -0.04f * s, 0.0f), Vector3(0.0f, -0.44f * s, 0.0f), Vector3(0.0f, -0.42f * s, 0.0f)},
            {qHips, pose.GetRotation(HumanBone::LeftUpperLeg), pose.GetRotation(HumanBone::LeftLowerLeg)},
            root);
    case HumanBone::RightFoot:
        return GetChainWorldPoint(
            {Vector3(0.095f * s, -0.04f * s, 0.0f), Vector3(0.0f, -0.44f * s, 0.0f), Vector3(0.0f, -0.42f * s, 0.0f)},
            {qHips, pose.GetRotation(HumanBone::RightUpperLeg), pose.GetRotation(HumanBone::RightLowerLeg)},
            root);
    case HumanBone::LeftUpperArm:
    case HumanBone::RightUpperArm:
    {
        Vector3 shPos{};
        Quaternion shRot{};
        armBase(bone == HumanBone::LeftUpperArm, shPos, shRot);
        return shPos;
    }
    case HumanBone::LeftHand:
    case HumanBone::RightHand:
    {
        const bool left = (bone == HumanBone::LeftHand);
        const float dir = left ? -1.0f : 1.0f;
        Vector3 shPos{};
        Quaternion shRot{};
        armBase(left, shPos, shRot);
        return GetChainWorldPoint(
            {Vector3(dir * 0.28f * s, 0.0f, 0.0f), Vector3(dir * 0.25f * s, 0.0f, 0.0f)},
            {shRot * pose.GetRotation(left ? HumanBone::LeftUpperArm : HumanBone::RightUpperArm),
             pose.GetRotation(left ? HumanBone::LeftLowerArm : HumanBone::RightLowerArm)},
            shPos);
    }
    default:
        return root;
    }
}

void ComputeCanonicalSkeletonJoints(const CanonicalHumanoidPose& pose,
                                    KimodoSkeletonKind kind,
                                    bool core30Only,
                                    std::vector<Vector3>& outPositions,
                                    std::vector<int32>& outParents)
{
    const auto table = GetKimodoJointTable(kind);
    std::vector<const KimodoJointDescriptor*> active;
    std::vector<int32> remap(table.size(), -1);
    active.reserve(GetKimodoJointCount(kind, core30Only));

    for (size_t i = 0u; i < table.size(); ++i)
    {
        if (kind == KimodoSkeletonKind::Soma && core30Only && !table[i].IsCore30)
            continue;
        remap[i] = static_cast<int32>(active.size());
        active.push_back(&table[i]);
    }

    const size_t count = active.size();
    outPositions.assign(count, Vector3{});
    outParents.assign(count, -1);
    std::vector<Quaternion> worldRots(count, Quaternion::Identity());

    for (size_t i = 0u; i < count; ++i)
    {
        const KimodoJointDescriptor* desc = active[i];
        int32 parent = -1;
        if (desc->ParentIndex >= 0 && static_cast<size_t>(desc->ParentIndex) < remap.size())
            parent = remap[static_cast<size_t>(desc->ParentIndex)];
        outParents[i] = parent;

        const Quaternion localRot = (desc->MappedBone != HumanBone::None)
            ? pose.GetRotation(desc->MappedBone)
            : Quaternion::Identity();
        if (parent < 0)
        {
            outPositions[i] = pose.HasRootTranslation ? pose.RootTranslation : desc->RestOffset;
            worldRots[i] = localRot.Normalized();
        }
        else
        {
            const size_t pIdx = static_cast<size_t>(parent);
            outPositions[i] = outPositions[pIdx] + worldRots[pIdx].Rotate(desc->RestOffset);
            worldRots[i] = (worldRots[pIdx] * localRot).Normalized();
        }
    }
}

void ApplyRealRobotJointLimits(CanonicalHumanoidPose& pose)
{
    auto clampBone = [&](HumanBone bone,
                         float minPitch, float maxPitch,
                         float minYaw, float maxYaw,
                         float minRoll, float maxRoll) {
        const size_t slot = static_cast<size_t>(bone);
        if (!pose.HasRotation[slot])
            return;
        const Vector3 e = ToEulerPitchYawRoll(pose.GetRotation(bone));
        const float px = std::clamp(e.x, minPitch, maxPitch);
        const float py = std::clamp(e.y, minYaw, maxYaw);
        const float pz = std::clamp(e.z, minRoll, maxRoll);
        pose.SetRotation(bone, FromEulerXYZ(px, py, pz));
    };

    // Unitree G1 clean-room actuator limits (1-DoF knees/elbows, bounded hips/ankles/waist/shoulders).
    clampBone(HumanBone::Spine, -0.35f, 0.55f, -0.95f, 0.95f, -0.30f, 0.30f);
    clampBone(HumanBone::Chest, -0.35f, 0.55f, -0.45f, 0.45f, -0.25f, 0.25f);
    clampBone(HumanBone::UpperChest, -0.25f, 0.35f, -0.30f, 0.30f, -0.20f, 0.20f);
    clampBone(HumanBone::LeftUpperLeg, -1.48f, 1.48f, -0.60f, 0.60f, -0.48f, 0.48f);
    clampBone(HumanBone::RightUpperLeg, -1.48f, 1.48f, -0.60f, 0.60f, -0.48f, 0.48f);
    clampBone(HumanBone::LeftLowerLeg, 0.0f, 2.25f, 0.0f, 0.0f, 0.0f, 0.0f);
    clampBone(HumanBone::RightLowerLeg, 0.0f, 2.25f, 0.0f, 0.0f, 0.0f, 0.0f);
    clampBone(HumanBone::LeftFoot, -0.70f, 0.70f, 0.0f, 0.0f, -0.35f, 0.35f);
    clampBone(HumanBone::RightFoot, -0.70f, 0.70f, 0.0f, 0.0f, -0.35f, 0.35f);
    clampBone(HumanBone::LeftUpperArm, -2.40f, 1.60f, -1.20f, 1.20f, -0.55f, 2.10f);
    clampBone(HumanBone::RightUpperArm, -2.40f, 1.60f, -1.20f, 1.20f, -2.10f, 0.55f);
    clampBone(HumanBone::LeftLowerArm, -0.95f, 0.95f, -0.10f, 2.15f, 0.0f, 0.0f);
    clampBone(HumanBone::RightLowerArm, -0.95f, 0.95f, -2.15f, 0.10f, 0.0f, 0.0f);
    pose.Sanitize();
}

KimodoMotionClip GenerateKimodoMotion(const KimodoMotionRequest& request)
{
    float suggestedSpeed = 0.0f;
    float turnSign = 1.0f;
    const KimodoMotionIntent intent = ParseKimodoPromptIntent(request.Prompt, &suggestedSpeed, &turnSign);
    const SampleVariation variation = ComputeSampleVariation(request);

    KimodoMotionClip clip;
    clip.SkeletonKind = request.SkeletonKind;
    clip.Core30Only = request.Core30Only;
    clip.Fps = std::clamp(std::isfinite(request.Fps) ? request.Fps : 30.0f, 5.0f, 120.0f);
    clip.DurationSeconds = std::max(0.1f, std::isfinite(request.DurationSeconds) ? request.DurationSeconds : 4.0f);
    clip.Intent = intent;
    clip.Seed = request.Seed;
    clip.NumSamples = std::clamp(request.NumSamples, 1u, 8u);
    clip.SampleIndex = std::min(request.SampleIndex, clip.NumSamples - 1u);
    clip.RealRobotRotations = request.RealRobotRotations;

    // Stage 1: Root trajectory & foot contact schedule.
    SolveRootTrajectory(request, intent, turnSign, clip.Trajectory);

    const uint32 transitionFrames = std::clamp(request.NumTransitionFrames, 1u, 30u);
    const float transitionWindowSec = std::max(0.25f, static_cast<float>(transitionFrames) / clip.Fps * 2.5f);
    const float constraintBoost = request.UseCfg
        ? std::clamp(0.55f + 0.225f * request.CfgConstraintWeight, 0.35f, 1.0f)
        : 0.75f;

    // Stage 2: Full-body pose synthesis + keyframe / joint / end-effector constraints + foot locking.
    clip.Frames.resize(clip.Trajectory.size());
    bool prevLeftContact = false;
    bool prevRightContact = false;
    Vector3 latchedLeftFoot{};
    Vector3 latchedRightFoot{};

    // Precompute smooth contact envelopes so heel-strike and toe-off ease in/out without snapping.
    const size_t nFrames = clip.Trajectory.size();
    auto buildContactWeights = [&](bool isLeft) {
        std::vector<float> weights(nFrames, 0.0f);
        constexpr size_t kRampFrames = 3u;
        size_t i = 0u;
        while (i < nFrames)
        {
            const bool active = isLeft ? clip.Trajectory[i].LeftFootContact : clip.Trajectory[i].RightFootContact;
            if (!active)
            {
                ++i;
                continue;
            }
            size_t end = i;
            while (end < nFrames && (isLeft ? clip.Trajectory[end].LeftFootContact : clip.Trajectory[end].RightFootContact))
                ++end;
            const bool touchesStart = (i == 0u);
            const bool touchesEnd = (end == nFrames);
            for (size_t k = i; k < end; ++k)
            {
                const float dStart = touchesStart ? static_cast<float>(kRampFrames)
                                                  : static_cast<float>(k - i);
                const float dEnd = touchesEnd ? static_cast<float>(kRampFrames)
                                              : static_cast<float>(end - 1u - k);
                const float u = Math::Clamp01(std::min(dStart, dEnd) / static_cast<float>(kRampFrames));
                weights[k] = u * u * (3.0f - 2.0f * u);
            }
            i = end;
        }
        return weights;
    };
    const std::vector<float> leftContactWeights = buildContactWeights(true);
    const std::vector<float> rightContactWeights = buildContactWeights(false);

    auto clampFootTargetToReach = [&](const CanonicalHumanoidPose& pose, const LimbSpec& spec, Vector3& target) {
        const Vector3 hipPos = ComputeCanonicalBoneWorldPosition(pose, clip.SkeletonKind, spec.UpperBone);
        Vector3 upperOffset{};
        Vector3 lowerOffset{};
        GetLimbSegments(clip.SkeletonKind, spec, upperOffset, lowerOffset);
        const float maxReach = 0.96f * (upperOffset.Length() + lowerOffset.Length());
        const Vector3 delta = target - hipPos;
        const float dist = delta.Length();
        if (dist > maxReach && dist > 1e-4f)
            target = hipPos + delta * (maxReach / dist);
    };

    for (size_t i = 0u; i < nFrames; ++i)
    {
        const KimodoTrajectorySample& traj = clip.Trajectory[i];
        CanonicalHumanoidPose& pose = clip.Frames[i];
        SynthesizeBasePose(intent, clip.SkeletonKind, traj, clip.DurationSeconds, turnSign, variation, pose);

        // Full-body pose keyframe blending.
        for (const KimodoPoseKeyframe& key : request.PoseKeyframes)
        {
            const float w = Math::Clamp01(key.Weight * constraintBoost) *
                            SmoothWindow(std::fabs(traj.TimeSeconds - key.TimeSeconds), transitionWindowSec);
            if (w > 1e-4f)
            {
                CanonicalHumanoidPose blended;
                CanonicalHumanoidPose::Blend(pose, key.Pose, w, blended);
                pose = blended;
            }
        }

        // Sparse joint orientation / root position constraints.
        for (const KimodoJointConstraint& jc : request.JointConstraints)
        {
            if (jc.Bone == HumanBone::None)
                continue;
            const float w = Math::Clamp01(jc.Weight * constraintBoost) *
                            SmoothWindow(std::fabs(traj.TimeSeconds - jc.TimeSeconds), transitionWindowSec * 0.85f);
            if (w <= 1e-4f)
                continue;
            if (jc.HasRotation)
                pose.SetRotation(jc.Bone, Quaternion::Slerp(pose.GetRotation(jc.Bone), jc.WorldRotation, w));
            if (jc.HasPosition && jc.Bone == HumanBone::Hips)
            {
                const Vector3 cur = pose.RootTranslation;
                pose.SetRootTranslation(Vector3(
                    Math::Lerp(cur.x, jc.WorldPosition.x, w),
                    Math::Lerp(cur.y, jc.WorldPosition.y, w),
                    Math::Lerp(cur.z, jc.WorldPosition.z, w)));
            }
        }

        // Ground-contact foot locking to suppress stance foot sliding with smooth ease-in/out.
        if (request.FootLockEnabled)
        {
            LimbSpec leftLeg{};
            LimbSpec rightLeg{};
            ResolveLimbSpec(HumanBone::LeftFoot, leftLeg);
            ResolveLimbSpec(HumanBone::RightFoot, rightLeg);

            const float pinStrength = Math::Lerp(0.95f, 0.65f, Math::Clamp01(request.RootMargin / 0.25f));
            if (traj.LeftFootContact)
            {
                if (!prevLeftContact)
                {
                    latchedLeftFoot = ComputeCanonicalBoneWorldPosition(pose, clip.SkeletonKind, HumanBone::LeftFoot);
                    latchedLeftFoot.y = 0.06f;
                }
                Vector3 target = latchedLeftFoot;
                clampFootTargetToReach(pose, leftLeg, target);
                ApplyLimbIK(pose, clip.SkeletonKind, leftLeg, target, pinStrength * leftContactWeights[i]);
            }
            if (traj.RightFootContact)
            {
                if (!prevRightContact)
                {
                    latchedRightFoot = ComputeCanonicalBoneWorldPosition(pose, clip.SkeletonKind, HumanBone::RightFoot);
                    latchedRightFoot.y = 0.06f;
                }
                Vector3 target = latchedRightFoot;
                clampFootTargetToReach(pose, rightLeg, target);
                ApplyLimbIK(pose, clip.SkeletonKind, rightLeg, target, pinStrength * rightContactWeights[i]);
            }
            prevLeftContact = traj.LeftFootContact;
            prevRightContact = traj.RightFootContact;
        }

        pose.Sanitize();
    }

    // Temporal denoising polish scaled by DiffusionSteps (higher steps = smoother frame transitions).
    if (clip.Frames.size() >= 3u && request.DiffusionSteps >= 40u)
    {
        const float smoothAlpha = 0.14f * Math::Clamp01((static_cast<float>(request.DiffusionSteps) - 35.0f) / 65.0f);
        std::vector<CanonicalHumanoidPose> smoothed = clip.Frames;
        for (size_t i = 1u; i + 1u < clip.Frames.size(); ++i)
        {
            CanonicalHumanoidPose neighborAvg;
            CanonicalHumanoidPose::Blend(clip.Frames[i - 1u], clip.Frames[i + 1u], 0.5f, neighborAvg);
            CanonicalHumanoidPose::Blend(clip.Frames[i], neighborAvg, smoothAlpha, smoothed[i]);
            smoothed[i].Sanitize();
        }
        clip.Frames = std::move(smoothed);
    }

    // Apply end-effector reach constraints and real-robot joint clamps after temporal polish
    // so exact IK targets and physical actuator limits are strictly respected.
    for (size_t i = 0u; i < clip.Trajectory.size(); ++i)
    {
        const KimodoTrajectorySample& traj = clip.Trajectory[i];
        CanonicalHumanoidPose& pose = clip.Frames[i];
        for (const KimodoEndEffectorConstraint& ee : request.EndEffectorConstraints)
        {
            LimbSpec spec{};
            if (!ResolveLimbSpec(ee.EffectorBone, spec))
                continue;
            const float dist = std::fabs(traj.TimeSeconds - ee.TimeSeconds);
            const float window = (request.EndEffectorConstraints.size() == 1u)
                ? 1.0f
                : SmoothWindow(dist, transitionWindowSec);
            const float w = Math::Clamp01(ee.Weight) * window;
            if (w > 1e-4f)
                ApplyLimbIK(pose, clip.SkeletonKind, spec, ee.WorldTarget, w);
        }

        if (request.RealRobotRotations)
            ApplyRealRobotJointLimits(pose);

        pose.Sanitize();
    }

    return clip;
}

void GenerateKimodoMotionBatch(const KimodoMotionRequest& request,
                               std::vector<KimodoMotionClip>& outSamples)
{
    const uint32 count = std::clamp(request.NumSamples, 1u, 8u);
    outSamples.clear();
    outSamples.reserve(count);
    for (uint32 i = 0u; i < count; ++i)
    {
        KimodoMotionRequest sampleReq = request;
        sampleReq.NumSamples = count;
        sampleReq.SampleIndex = i;
        outSamples.push_back(GenerateKimodoMotion(sampleReq));
    }
}

bool SampleKimodoClip(const KimodoMotionClip& clip,
                      float timeSeconds,
                      bool looping,
                      CanonicalHumanoidPose& outPose,
                      KimodoTrajectorySample& outRoot)
{
    if (clip.Frames.empty() || clip.Trajectory.empty())
        return false;

    const float duration = std::max(1e-4f, clip.DurationSeconds);
    float t = std::isfinite(timeSeconds) ? timeSeconds : 0.0f;
    if (looping && duration > 1e-4f)
    {
        t = std::fmod(t, duration);
        if (t < 0.0f) t += duration;
    }
    else
    {
        t = std::clamp(t, 0.0f, duration);
    }

    const size_t n = std::min(clip.Frames.size(), clip.Trajectory.size());
    if (n == 1u)
    {
        outPose = clip.Frames[0];
        outRoot = clip.Trajectory[0];
        return true;
    }

    const float fPos = (t / duration) * static_cast<float>(n - 1u);
    const size_t i0 = std::min(n - 1u, static_cast<size_t>(std::floor(fPos)));
    const size_t i1 = std::min(n - 1u, i0 + 1u);
    const float alpha = Math::Clamp01(fPos - static_cast<float>(i0));

    CanonicalHumanoidPose::Blend(clip.Frames[i0], clip.Frames[i1], alpha, outPose);

    const KimodoTrajectorySample& r0 = clip.Trajectory[i0];
    const KimodoTrajectorySample& r1 = clip.Trajectory[i1];
    outRoot.TimeSeconds = t;
    outRoot.RootX = Math::Lerp(r0.RootX, r1.RootX, alpha);
    outRoot.RootY = Math::Lerp(r0.RootY, r1.RootY, alpha);
    outRoot.RootZ = Math::Lerp(r0.RootZ, r1.RootZ, alpha);
    outRoot.HeadingRadians = LerpAngle(r0.HeadingRadians, r1.HeadingRadians, alpha);
    outRoot.SpeedMps = Math::Lerp(r0.SpeedMps, r1.SpeedMps, alpha);
    outRoot.StridePhase = Math::Lerp(r0.StridePhase, r1.StridePhase, alpha);
    outRoot.LeftFootContact = (alpha < 0.5f) ? r0.LeftFootContact : r1.LeftFootContact;
    outRoot.RightFootContact = (alpha < 0.5f) ? r0.RightFootContact : r1.RightFootContact;
    return true;
}

} // namespace GameEngine::KimodoMotion
