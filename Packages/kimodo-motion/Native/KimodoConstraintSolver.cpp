#include "KimodoConstraintSolver.h"

#include "Mathematics/Interpolation.h"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <array>
#include <cctype>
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

std::string ToLowerAscii(std::string_view input)
{
    std::string out;
    out.reserve(input.size());
    for (unsigned char c : input)
        out.push_back(static_cast<char>(std::tolower(c)));
    return out;
}

float WrapAngle(float rad)
{
    while (rad > kPi) rad -= kTwoPi;
    while (rad < -kPi) rad += kTwoPi;
    return rad;
}

float LerpAngle(float a, float b, float t)
{
    return Math::Lerp(a, a + WrapAngle(b - a), std::clamp(t, 0.0f, 1.0f));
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
    const float u = std::clamp(1.0f - dist / radius, 0.0f, 1.0f);
    return u * u * (3.0f - 2.0f * u);
}

Quaternion FromEulerXYZ(float pitchRad, float yawRad, float rollRad)
{
    const Quaternion qx = Quaternion::FromAxisAngle(Vector3(1.0f, 0.0f, 0.0f), pitchRad);
    const Quaternion qy = Quaternion::FromAxisAngle(Vector3(0.0f, 1.0f, 0.0f), yawRad);
    const Quaternion qz = Quaternion::FromAxisAngle(Vector3(0.0f, 0.0f, 1.0f), rollRad);
    return (qy * qx * qz).Normalized();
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
    const float w = std::clamp(weight, 0.0f, 1.0f);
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
                        CanonicalHumanoidPose& outPose)
{
    outPose.Reset();
    const float hipBase = GetHipHeight(kind);
    const float t = traj.TimeSeconds;
    const float phase = traj.StridePhase;
    const float s = std::sin(phase);
    const float c = std::cos(phase);
    const float armScale = GetArmScale(kind);
    const float u = (duration > 1e-4f) ? std::clamp(t / duration, 0.0f, 1.0f) : 0.0f;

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

    float leftArmRoll = -1.25f;
    float rightArmRoll = 1.25f;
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
        hipSway = 0.025f * s;
        spinePitch = 0.05f;
        spineYaw = -0.10f * s;
        leftHipPitch = -0.46f * s;
        rightHipPitch = 0.46f * s;
        leftKneePitch = 0.62f * std::max(0.0f, c);
        rightKneePitch = 0.62f * std::max(0.0f, -c);
        leftAnklePitch = -0.22f * s;
        rightAnklePitch = 0.22f * s;
        leftArmPitch = 0.36f * s;
        rightArmPitch = -0.36f * s;
        leftElbowYaw = 0.30f + 0.14f * std::max(0.0f, s);
        rightElbowYaw = -0.30f - 0.14f * std::max(0.0f, -s);
        break;
    case KimodoMotionIntent::Run:
        hipBob = 0.078f * std::abs(std::sin(phase));
        hipSway = 0.028f * s;
        spinePitch = 0.20f;
        spineYaw = -0.20f * s;
        leftHipPitch = -0.82f * s;
        rightHipPitch = 0.82f * s;
        leftKneePitch = 1.15f * std::max(0.0f, c);
        rightKneePitch = 1.15f * std::max(0.0f, -c);
        leftAnklePitch = -0.34f * s;
        rightAnklePitch = 0.34f * s;
        leftArmPitch = 0.80f * s;
        rightArmPitch = -0.80f * s;
        leftArmRoll = -1.18f;
        rightArmRoll = 1.18f;
        leftElbowYaw = 1.15f;
        rightElbowYaw = -1.15f;
        break;
    case KimodoMotionIntent::Turn:
        hipBob = 0.018f * std::abs(std::sin(phase * 1.4f));
        spineYaw = turnSign * 0.28f * std::sin(u * kPi);
        headYaw = turnSign * 0.32f * std::sin(u * kPi);
        leftHipPitch = -0.20f * s;
        rightHipPitch = 0.20f * s;
        leftKneePitch = 0.28f * std::max(0.0f, c);
        rightKneePitch = 0.28f * std::max(0.0f, -c);
        leftArmRoll = -1.18f;
        rightArmRoll = 1.18f;
        leftElbowYaw = 0.25f;
        rightElbowYaw = -0.25f;
        break;
    case KimodoMotionIntent::Reach:
    {
        const float reach = std::sin(u * kPi);
        hipBob = -0.02f * reach;
        spinePitch = 0.14f * reach;
        spineYaw = -0.18f * reach;
        rightArmRoll = Math::Lerp(1.20f, 0.15f, reach);
        rightArmPitch = Math::Lerp(0.0f, -1.25f, reach);
        rightElbowYaw = Math::Lerp(-0.20f, -0.08f, reach);
        leftArmPitch = 0.16f * reach;
        leftElbowYaw = 0.30f;
        break;
    }
    case KimodoMotionIntent::Wave:
    {
        const float raise = SmoothWindow(std::abs(u - 0.5f), 0.55f);
        const float waveOsc = std::sin(t * 7.5f);
        hipBob = 0.01f * std::sin(t * 2.2f);
        headYaw = 0.12f * waveOsc * raise;
        rightArmRoll = Math::Lerp(1.22f, -0.32f, raise);
        rightArmPitch = -0.22f * raise;
        rightElbowPitch = -0.55f * raise + 0.35f * waveOsc * raise;
        rightElbowYaw = -0.20f * raise;
        leftArmRoll = -1.24f;
        leftElbowYaw = 0.24f;
        break;
    }
    case KimodoMotionIntent::Crouch:
    {
        const float depth = SmoothWindow(std::abs(u - 0.5f), 0.52f);
        hipBob = -0.32f * depth * armScale;
        spinePitch = 0.42f * depth;
        headPitch = -0.28f * depth;
        leftHipPitch = -0.92f * depth;
        rightHipPitch = -0.92f * depth;
        leftKneePitch = 1.48f * depth;
        rightKneePitch = 1.48f * depth;
        leftAnklePitch = -0.52f * depth;
        rightAnklePitch = -0.52f * depth;
        leftArmRoll = Math::Lerp(-1.24f, -0.95f, depth);
        rightArmRoll = Math::Lerp(1.24f, 0.95f, depth);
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
        rightArmRoll = Math::Lerp(1.22f, 0.25f, dip);
        rightArmPitch = -0.95f * dip;
        leftArmRoll = Math::Lerp(-1.22f, -0.25f, dip);
        leftArmPitch = -0.82f * dip;
        break;
    }
    case KimodoMotionIntent::Balance:
    {
        const float sway = std::sin(t * 2.4f);
        hipBob = -0.04f;
        hipSway = 0.045f * sway;
        spineYaw = -0.08f * sway;
        leftHipPitch = -0.18f;
        rightHipPitch = 0.14f;
        leftKneePitch = 0.24f;
        rightKneePitch = 0.20f;
        leftArmRoll = -0.35f + 0.14f * sway;
        rightArmRoll = 0.35f + 0.14f * sway;
        leftElbowYaw = 0.22f;
        rightElbowYaw = -0.22f;
        break;
    }
    case KimodoMotionIntent::Idle:
    default:
    {
        const float breath = std::sin(t * 2.0f);
        hipBob = 0.012f * breath;
        spinePitch = 0.025f * breath;
        headYaw = 0.08f * std::sin(t * 0.9f);
        leftArmRoll = -1.26f + 0.03f * breath;
        rightArmRoll = 1.26f - 0.03f * breath;
        leftElbowYaw = 0.18f;
        rightElbowYaw = -0.18f;
        break;
    }
    }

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

KimodoMotionIntent ParseKimodoPromptIntent(std::string_view prompt,
                                           float* outSuggestedSpeed,
                                           float* outSuggestedTurnSign)
{
    const std::string lower = ToLowerAscii(prompt);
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

    std::vector<KimodoWaypoint2D> knots;
    if (!request.Waypoints.empty())
    {
        knots = request.Waypoints;
        std::sort(knots.begin(), knots.end(), [](const KimodoWaypoint2D& a, const KimodoWaypoint2D& b) {
            return a.TimeSeconds < b.TimeSeconds;
        });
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

    float stridePhase = 0.0f;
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
        const float localU = std::clamp((t - k1.TimeSeconds) / span, 0.0f, 1.0f);

        // Catmull-Rom guarantees exact passage through every knot (k1 at u=0, k2 at u=1).
        const float rx = CatmullRom(k0.X, k1.X, k2.X, k3.X, localU);
        const float rz = CatmullRom(k0.Z, k1.Z, k2.Z, k3.Z, localU);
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

        const float cadenceFreq = (intent == KimodoMotionIntent::Run) ? 2.6f : 1.75f;
        if (instSpeed > 0.05f || intent == KimodoMotionIntent::Walk || intent == KimodoMotionIntent::Run)
        {
            const float strideScale = (intent == KimodoMotionIntent::Run) ? 1.35f : 1.0f;
            stridePhase += std::max(instSpeed * strideScale * 2.2f, (intent == KimodoMotionIntent::Walk || intent == KimodoMotionIntent::Run) ? cadenceFreq : 0.0f) * dt;
        }
        else if (intent == KimodoMotionIntent::Turn)
        {
            stridePhase += 2.2f * dt;
        }

        const float s = std::sin(stridePhase);
        const bool moving = (instSpeed > 0.08f) || (intent == KimodoMotionIntent::Walk) || (intent == KimodoMotionIntent::Run) || (intent == KimodoMotionIntent::Turn);
        const bool leftContact = !moving || (s <= 0.15f);
        const bool rightContact = !moving || (s >= -0.15f);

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

KimodoMotionClip GenerateKimodoMotion(const KimodoMotionRequest& request)
{
    float suggestedSpeed = 0.0f;
    float turnSign = 1.0f;
    const KimodoMotionIntent intent = ParseKimodoPromptIntent(request.Prompt, &suggestedSpeed, &turnSign);

    KimodoMotionClip clip;
    clip.SkeletonKind = request.SkeletonKind;
    clip.Core30Only = request.Core30Only;
    clip.Fps = std::clamp(std::isfinite(request.Fps) ? request.Fps : 30.0f, 5.0f, 120.0f);
    clip.DurationSeconds = std::max(0.1f, std::isfinite(request.DurationSeconds) ? request.DurationSeconds : 4.0f);
    clip.Intent = intent;

    // Stage 1: Root trajectory & foot contact schedule.
    SolveRootTrajectory(request, intent, turnSign, clip.Trajectory);

    // Stage 2: Full-body pose synthesis + keyframe / joint / end-effector constraints + foot locking.
    clip.Frames.resize(clip.Trajectory.size());
    bool prevLeftContact = false;
    bool prevRightContact = false;
    Vector3 latchedLeftFoot{};
    Vector3 latchedRightFoot{};

    for (size_t i = 0u; i < clip.Trajectory.size(); ++i)
    {
        const KimodoTrajectorySample& traj = clip.Trajectory[i];
        CanonicalHumanoidPose& pose = clip.Frames[i];
        SynthesizeBasePose(intent, clip.SkeletonKind, traj, clip.DurationSeconds, turnSign, pose);

        // Full-body pose keyframe blending.
        for (const KimodoPoseKeyframe& key : request.PoseKeyframes)
        {
            const float w = std::clamp(key.Weight, 0.0f, 1.0f) *
                            SmoothWindow(std::fabs(traj.TimeSeconds - key.TimeSeconds), 0.45f);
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
            const float w = std::clamp(jc.Weight, 0.0f, 1.0f) *
                            SmoothWindow(std::fabs(traj.TimeSeconds - jc.TimeSeconds), 0.35f);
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

        // Ground-contact foot locking to suppress stance foot sliding.
        if (request.FootLockEnabled)
        {
            LimbSpec leftLeg{};
            LimbSpec rightLeg{};
            ResolveLimbSpec(HumanBone::LeftFoot, leftLeg);
            ResolveLimbSpec(HumanBone::RightFoot, rightLeg);

            if (traj.LeftFootContact)
            {
                if (!prevLeftContact)
                {
                    latchedLeftFoot = ComputeCanonicalBoneWorldPosition(pose, clip.SkeletonKind, HumanBone::LeftFoot);
                    latchedLeftFoot.y = 0.06f;
                }
                ApplyLimbIK(pose, clip.SkeletonKind, leftLeg, latchedLeftFoot, 0.85f);
            }
            if (traj.RightFootContact)
            {
                if (!prevRightContact)
                {
                    latchedRightFoot = ComputeCanonicalBoneWorldPosition(pose, clip.SkeletonKind, HumanBone::RightFoot);
                    latchedRightFoot.y = 0.06f;
                }
                ApplyLimbIK(pose, clip.SkeletonKind, rightLeg, latchedRightFoot, 0.85f);
            }
            prevLeftContact = traj.LeftFootContact;
            prevRightContact = traj.RightFootContact;
        }

        // End-effector reach constraints (applied last so IK honors exact user targets).
        for (const KimodoEndEffectorConstraint& ee : request.EndEffectorConstraints)
        {
            LimbSpec spec{};
            if (!ResolveLimbSpec(ee.EffectorBone, spec))
                continue;
            const float dist = std::fabs(traj.TimeSeconds - ee.TimeSeconds);
            const float window = (request.EndEffectorConstraints.size() == 1u)
                ? 1.0f
                : SmoothWindow(dist, 0.45f);
            const float w = std::clamp(ee.Weight, 0.0f, 1.0f) * window;
            if (w > 1e-4f)
                ApplyLimbIK(pose, clip.SkeletonKind, spec, ee.WorldTarget, w);
        }

        pose.Sanitize();
    }

    return clip;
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
    const float alpha = std::clamp(fPos - static_cast<float>(i0), 0.0f, 1.0f);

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
