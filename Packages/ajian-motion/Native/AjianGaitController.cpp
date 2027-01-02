#include "AjianGaitController.h"

#include "Animation/HumanBone.h"
#include "Mathematics/Angle.h"
#include "Mathematics/Interpolation.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace GameEngine::AjianMotion
{
namespace
{

constexpr float kTwoPi = 2.0f * std::numbers::pi_v<float>;
constexpr float kBaseHipHeight = 0.96f;

float FiniteOr(float value, float fallback)
{
    return std::isfinite(value) ? value : fallback;
}

Mathematics::Quaternion EulerX(float radians)
{
    return Mathematics::Quaternion::FromAxisAngle(Mathematics::Vector3(1.0f, 0.0f, 0.0f), radians);
}

Mathematics::Quaternion EulerY(float radians)
{
    return Mathematics::Quaternion::FromAxisAngle(Mathematics::Vector3(0.0f, 1.0f, 0.0f), radians);
}

Mathematics::Quaternion EulerZ(float radians)
{
    return Mathematics::Quaternion::FromAxisAngle(Mathematics::Vector3(0.0f, 0.0f, 1.0f), radians);
}

void BlendBoneRotation(Animation::CanonicalHumanoidPose& pose,
                       Animation::HumanBone bone,
                       const Mathematics::Quaternion& target,
                       float weight)
{
    const float w = Math::Clamp01(weight);
    if (w <= 0.0f)
        return;
    const Mathematics::Quaternion current = pose.GetRotation(bone);
    pose.SetRotation(bone, Mathematics::Quaternion::Slerp(current, target, w));
}

void ApplyWaveOverlay(Animation::CanonicalHumanoidPose& pose, float gestureTime, float weight, float speed)
{
    const float w = Math::Clamp01(weight);
    if (w <= 1e-4f)
        return;
    const float osc = std::sin(gestureTime * kTwoPi * std::max(0.1f, speed));
    BlendBoneRotation(pose, Animation::HumanBone::RightShoulder, EulerZ(Mathematics::ToRadians(-14.0f)), w);
    BlendBoneRotation(pose, Animation::HumanBone::RightUpperArm,
                      EulerZ(Mathematics::ToRadians(-125.0f)) * EulerX(Mathematics::ToRadians(-18.0f)), w);
    BlendBoneRotation(pose, Animation::HumanBone::RightLowerArm,
                      EulerZ(Mathematics::ToRadians(-36.0f + 22.0f * osc)), w);
    BlendBoneRotation(pose, Animation::HumanBone::RightHand,
                      EulerZ(Mathematics::ToRadians(18.0f * osc)), w);
    BlendBoneRotation(pose, Animation::HumanBone::Head,
                      EulerY(Mathematics::ToRadians(8.0f)) * EulerZ(Mathematics::ToRadians(-4.0f * osc)), w * 0.5f);
}

void ApplyReachOverlay(Animation::CanonicalHumanoidPose& pose, float gestureTime, float weight, float speed)
{
    const float w = Math::Clamp01(weight);
    if (w <= 1e-4f)
        return;
    const float pulse = 0.5f + 0.5f * std::sin(gestureTime * kTwoPi * 0.5f * std::max(0.1f, speed));
    const float reach = Math::Lerp(0.45f, 1.0f, pulse);
    BlendBoneRotation(pose, Animation::HumanBone::Spine, EulerX(Mathematics::ToRadians(8.0f * reach)), w * 0.6f);
    BlendBoneRotation(pose, Animation::HumanBone::Chest, EulerX(Mathematics::ToRadians(6.0f * reach)), w * 0.6f);
    BlendBoneRotation(pose, Animation::HumanBone::RightUpperArm,
                      EulerX(Mathematics::ToRadians(-72.0f * reach)) * EulerY(Mathematics::ToRadians(10.0f)), w);
    BlendBoneRotation(pose, Animation::HumanBone::RightLowerArm,
                      EulerX(Mathematics::ToRadians(-24.0f * (1.0f - 0.6f * reach))), w);
    BlendBoneRotation(pose, Animation::HumanBone::RightHand,
                      EulerX(Mathematics::ToRadians(10.0f * reach)), w);
    BlendBoneRotation(pose, Animation::HumanBone::LeftUpperArm,
                      EulerX(Mathematics::ToRadians(-18.0f * reach)) * EulerZ(Mathematics::ToRadians(12.0f)), w * 0.5f);
}

} // namespace

const char* AjianGaitModeToString(AjianGaitMode mode)
{
    switch (mode)
    {
    case AjianGaitMode::Idle: return "Idle";
    case AjianGaitMode::Walk: return "Walk";
    case AjianGaitMode::Run: return "Run";
    case AjianGaitMode::Sprint: return "Sprint";
    case AjianGaitMode::Wave: return "Wave";
    case AjianGaitMode::Reach: return "Reach";
    case AjianGaitMode::Turn: return "Turn";
    }
    return "Idle";
}

void AjianGaitParams::Sanitize()
{
    StrideLength = std::clamp(FiniteOr(StrideLength, 0.72f), 0.0f, 2.2f);
    CadenceHz = std::clamp(FiniteOr(CadenceHz, 1.65f), 0.0f, 6.0f);
    StepHeight = std::clamp(FiniteOr(StepHeight, 0.14f), 0.0f, 0.6f);
    ArmSwing = std::clamp(FiniteOr(ArmSwing, 0.65f), 0.0f, 2.0f);
    HipBounce = std::clamp(FiniteOr(HipBounce, 0.04f), 0.0f, 0.25f);
    HipSway = std::clamp(FiniteOr(HipSway, 0.03f), 0.0f, 0.25f);
    TorsoLeanDegrees = std::clamp(FiniteOr(TorsoLeanDegrees, 6.0f), -25.0f, 45.0f);
    GestureWeight = std::clamp(FiniteOr(GestureWeight, 0.0f), 0.0f, 1.0f);
    GestureSpeed = std::clamp(FiniteOr(GestureSpeed, 1.25f), 0.1f, 5.0f);
    TurnRateDegreesPerSec = std::clamp(FiniteOr(TurnRateDegreesPerSec, 45.0f), -360.0f, 360.0f);
}

void AjianGaitController::Reset()
{
    m_PhaseRadians = 0.0f;
    m_GestureTimeSeconds = 0.0f;
}

void AjianGaitController::SetPhaseRadians(float phaseRadians)
{
    if (!std::isfinite(phaseRadians))
        return;
    m_PhaseRadians = std::fmod(phaseRadians, kTwoPi);
    if (m_PhaseRadians < 0.0f)
        m_PhaseRadians += kTwoPi;
}

void AjianGaitController::SetGestureTimeSeconds(float gestureTimeSeconds)
{
    if (!std::isfinite(gestureTimeSeconds) || gestureTimeSeconds < 0.0f)
        return;
    m_GestureTimeSeconds = gestureTimeSeconds;
}

void AjianGaitController::Advance(float deltaSeconds, AjianGaitMode mode, const AjianGaitParams& rawParams)
{
    if (!std::isfinite(deltaSeconds) || deltaSeconds <= 0.0f)
        return;
    AjianGaitParams params = rawParams;
    params.Sanitize();

    float modeCadenceScale = 1.0f;
    switch (mode)
    {
    case AjianGaitMode::Idle: modeCadenceScale = 0.25f; break;
    case AjianGaitMode::Walk: modeCadenceScale = 1.0f; break;
    case AjianGaitMode::Run: modeCadenceScale = 1.55f; break;
    case AjianGaitMode::Sprint: modeCadenceScale = 2.05f; break;
    case AjianGaitMode::Wave: modeCadenceScale = 0.35f; break;
    case AjianGaitMode::Reach: modeCadenceScale = 0.35f; break;
    case AjianGaitMode::Turn: modeCadenceScale = 0.85f; break;
    }

    m_PhaseRadians = std::fmod(m_PhaseRadians + deltaSeconds * kTwoPi * params.CadenceHz * modeCadenceScale, kTwoPi);
    if (m_PhaseRadians < 0.0f)
        m_PhaseRadians += kTwoPi;
    m_GestureTimeSeconds += deltaSeconds;
}

void AjianGaitController::EvaluateCurrent(AjianGaitMode mode,
                                          const AjianGaitParams& params,
                                          Animation::CanonicalHumanoidPose& outPose) const
{
    Evaluate(mode, params, m_PhaseRadians, m_GestureTimeSeconds, outPose);
}

void AjianGaitController::Evaluate(AjianGaitMode mode,
                                   const AjianGaitParams& rawParams,
                                   float phaseRadians,
                                   float gestureTimeSeconds,
                                   Animation::CanonicalHumanoidPose& outPose) const
{
    AjianGaitParams params = rawParams;
    params.Sanitize();
    const float phase = std::isfinite(phaseRadians) ? phaseRadians : 0.0f;
    const float gTime = (std::isfinite(gestureTimeSeconds) && gestureTimeSeconds >= 0.0f) ? gestureTimeSeconds : 0.0f;

    outPose.Reset();

    const float sinP = std::sin(phase);
    const float cosP = std::cos(phase);
    const float doubleSin = std::sin(2.0f * phase);

    // Base breathing idle posture shared across modes.
    const float breath = std::sin(phase);
    outPose.SetRootTranslation(Mathematics::Vector3(0.0f, kBaseHipHeight + 0.008f * breath, 0.0f));
    outPose.SetRotation(Animation::HumanBone::Hips, Mathematics::Quaternion::Identity());
    outPose.SetRotation(Animation::HumanBone::Spine, EulerX(Mathematics::ToRadians(1.2f * breath)));
    outPose.SetRotation(Animation::HumanBone::Chest, EulerX(Mathematics::ToRadians(1.8f * breath)));
    outPose.SetRotation(Animation::HumanBone::UpperChest, Mathematics::Quaternion::Identity());
    outPose.SetRotation(Animation::HumanBone::Neck, Mathematics::Quaternion::Identity());
    outPose.SetRotation(Animation::HumanBone::Head, EulerX(Mathematics::ToRadians(-1.0f * breath)));
    outPose.SetRotation(Animation::HumanBone::LeftShoulder, Mathematics::Quaternion::Identity());
    outPose.SetRotation(Animation::HumanBone::RightShoulder, Mathematics::Quaternion::Identity());
    outPose.SetRotation(Animation::HumanBone::LeftUpperArm, EulerZ(Mathematics::ToRadians(74.0f)));
    outPose.SetRotation(Animation::HumanBone::RightUpperArm, EulerZ(Mathematics::ToRadians(-74.0f)));
    outPose.SetRotation(Animation::HumanBone::LeftLowerArm, EulerX(Mathematics::ToRadians(-10.0f)));
    outPose.SetRotation(Animation::HumanBone::RightLowerArm, EulerX(Mathematics::ToRadians(-10.0f)));
    outPose.SetRotation(Animation::HumanBone::LeftHand, Mathematics::Quaternion::Identity());
    outPose.SetRotation(Animation::HumanBone::RightHand, Mathematics::Quaternion::Identity());
    outPose.SetRotation(Animation::HumanBone::LeftUpperLeg, Mathematics::Quaternion::Identity());
    outPose.SetRotation(Animation::HumanBone::RightUpperLeg, Mathematics::Quaternion::Identity());
    outPose.SetRotation(Animation::HumanBone::LeftLowerLeg, Mathematics::Quaternion::Identity());
    outPose.SetRotation(Animation::HumanBone::RightLowerLeg, Mathematics::Quaternion::Identity());
    outPose.SetRotation(Animation::HumanBone::LeftFoot, Mathematics::Quaternion::Identity());
    outPose.SetRotation(Animation::HumanBone::RightFoot, Mathematics::Quaternion::Identity());
    outPose.SetRotation(Animation::HumanBone::LeftToes, Mathematics::Quaternion::Identity());
    outPose.SetRotation(Animation::HumanBone::RightToes, Mathematics::Quaternion::Identity());

    const bool isLocomotion = (mode == AjianGaitMode::Walk || mode == AjianGaitMode::Run ||
                               mode == AjianGaitMode::Sprint || mode == AjianGaitMode::Turn);
    if (isLocomotion)
    {
        float legAmpDeg = 28.0f;
        float kneeLiftDeg = 46.0f;
        float elbowBendDeg = 22.0f;
        float armSwingDeg = 32.0f;
        float bounceScale = 1.0f;
        float leanScale = 1.0f;

        if (mode == AjianGaitMode::Run)
        {
            legAmpDeg = 44.0f;
            kneeLiftDeg = 76.0f;
            elbowBendDeg = 82.0f;
            armSwingDeg = 50.0f;
            bounceScale = 1.65f;
            leanScale = 1.85f;
        }
        else if (mode == AjianGaitMode::Sprint)
        {
            legAmpDeg = 56.0f;
            kneeLiftDeg = 94.0f;
            elbowBendDeg = 96.0f;
            armSwingDeg = 64.0f;
            bounceScale = 2.1f;
            leanScale = 2.6f;
        }
        else if (mode == AjianGaitMode::Turn)
        {
            legAmpDeg = 16.0f;
            kneeLiftDeg = 28.0f;
            elbowBendDeg = 24.0f;
            armSwingDeg = 18.0f;
            bounceScale = 0.55f;
            leanScale = 0.35f;
        }

        const float strideGain = std::clamp(params.StrideLength / 0.72f, 0.2f, 2.0f);
        const float stepGain = std::clamp(params.StepHeight / 0.14f, 0.2f, 2.5f);
        const float swingGain = params.ArmSwing;

        const float hipYawDeg = (mode == AjianGaitMode::Turn)
                                    ? std::fmod(gTime * params.TurnRateDegreesPerSec, 360.0f)
                                    : (5.5f * strideGain * sinP);
        const float hipRollDeg = 3.2f * cosP * (params.HipSway / 0.03f);
        const float hipY = kBaseHipHeight + params.HipBounce * bounceScale * (0.5f * (1.0f + doubleSin)) - 0.02f * strideGain;
        const float hipX = params.HipSway * sinP;
        const float hipZ = (mode == AjianGaitMode::Turn) ? 0.0f : (0.04f * params.StrideLength * cosP);

        outPose.SetRootTranslation(Mathematics::Vector3(hipX, hipY, hipZ));
        outPose.SetRotation(Animation::HumanBone::Hips,
                            EulerY(Mathematics::ToRadians(hipYawDeg)) * EulerZ(Mathematics::ToRadians(hipRollDeg)));

        const float leanRad = Mathematics::ToRadians(params.TorsoLeanDegrees * leanScale);
        const float counterTwistRad = Mathematics::ToRadians(-7.5f * strideGain * sinP);
        outPose.SetRotation(Animation::HumanBone::Spine, EulerX(leanRad * 0.45f) * EulerY(counterTwistRad * 0.45f));
        outPose.SetRotation(Animation::HumanBone::Chest, EulerX(leanRad * 0.35f) * EulerY(counterTwistRad * 0.55f));
        outPose.SetRotation(Animation::HumanBone::UpperChest, EulerX(leanRad * 0.20f) * EulerY(counterTwistRad * 0.35f));
        outPose.SetRotation(Animation::HumanBone::Neck, EulerX(-leanRad * 0.40f));
        outPose.SetRotation(Animation::HumanBone::Head, EulerX(-leanRad * 0.45f) * EulerY(-counterTwistRad * 0.55f));

        // Left & right legs (180 degrees out of phase).
        const float leftSwing = std::max(0.0f, cosP);
        const float rightSwing = std::max(0.0f, -cosP);
        const float lHipPitch = Mathematics::ToRadians(-legAmpDeg * strideGain * sinP);
        const float rHipPitch = Mathematics::ToRadians(legAmpDeg * strideGain * sinP);
        const float lKneePitch = Mathematics::ToRadians(kneeLiftDeg * stepGain * leftSwing + 6.0f);
        const float rKneePitch = Mathematics::ToRadians(kneeLiftDeg * stepGain * rightSwing + 6.0f);
        const float lAnklePitch = Mathematics::ToRadians(-14.0f * leftSwing + 10.0f * sinP);
        const float rAnklePitch = Mathematics::ToRadians(-14.0f * rightSwing - 10.0f * sinP);
        const float lToePitch = Mathematics::ToRadians(std::max(0.0f, -sinP) * 18.0f);
        const float rToePitch = Mathematics::ToRadians(std::max(0.0f, sinP) * 18.0f);

        outPose.SetRotation(Animation::HumanBone::LeftUpperLeg, EulerX(lHipPitch));
        outPose.SetRotation(Animation::HumanBone::RightUpperLeg, EulerX(rHipPitch));
        outPose.SetRotation(Animation::HumanBone::LeftLowerLeg, EulerX(lKneePitch));
        outPose.SetRotation(Animation::HumanBone::RightLowerLeg, EulerX(rKneePitch));
        outPose.SetRotation(Animation::HumanBone::LeftFoot, EulerX(lAnklePitch));
        outPose.SetRotation(Animation::HumanBone::RightFoot, EulerX(rAnklePitch));
        outPose.SetRotation(Animation::HumanBone::LeftToes, EulerX(lToePitch));
        outPose.SetRotation(Animation::HumanBone::RightToes, EulerX(rToePitch));

        // Opposite-phase arm swing.
        const float lArmPitch = Mathematics::ToRadians(armSwingDeg * swingGain * sinP);
        const float rArmPitch = Mathematics::ToRadians(-armSwingDeg * swingGain * sinP);
        const float lElbow = Mathematics::ToRadians(-elbowBendDeg - 14.0f * swingGain * std::max(0.0f, sinP));
        const float rElbow = Mathematics::ToRadians(-elbowBendDeg - 14.0f * swingGain * std::max(0.0f, -sinP));

        outPose.SetRotation(Animation::HumanBone::LeftUpperArm,
                            EulerX(lArmPitch) * EulerZ(Mathematics::ToRadians(72.0f)));
        outPose.SetRotation(Animation::HumanBone::RightUpperArm,
                            EulerX(rArmPitch) * EulerZ(Mathematics::ToRadians(-72.0f)));
        outPose.SetRotation(Animation::HumanBone::LeftLowerArm, EulerX(lElbow));
        outPose.SetRotation(Animation::HumanBone::RightLowerArm, EulerX(rElbow));
    }

    if (mode == AjianGaitMode::Wave)
    {
        ApplyWaveOverlay(outPose, gTime, 1.0f, params.GestureSpeed);
    }
    else if (mode == AjianGaitMode::Reach)
    {
        ApplyReachOverlay(outPose, gTime, 1.0f, params.GestureSpeed);
    }
    else if (params.GestureWeight > 1e-4f)
    {
        // Additive wave overlay during locomotion or idle.
        ApplyWaveOverlay(outPose, gTime, params.GestureWeight, params.GestureSpeed);
    }

    outPose.Sanitize();
}

AjianMotionClip BuildClipFromGait(AjianGaitMode mode,
                                  const AjianGaitParams& rawParams,
                                  float durationSeconds,
                                  float sampleRateHz,
                                  const std::string& clipName)
{
    AjianGaitParams params = rawParams;
    params.Sanitize();

    const float duration = std::clamp(FiniteOr(durationSeconds, 2.0f), 0.1f, 30.0f);
    const float fps = std::clamp(FiniteOr(sampleRateHz, 30.0f), 5.0f, 120.0f);
    const int frameCount = std::max(2, static_cast<int>(std::round(duration * fps)) + 1);

    AjianMotionClip clip;
    clip.Name = clipName.empty() ? AjianGaitModeToString(mode) : clipName;
    clip.Looping = true;
    clip.Frames.reserve(static_cast<std::size_t>(frameCount));

    AjianGaitController controller;
    controller.Reset();
    const float dt = duration / static_cast<float>(frameCount - 1);
    for (int i = 0; i < frameCount; ++i)
    {
        AjianMotionFrame frame;
        frame.TimeSeconds = static_cast<float>(i) * dt;
        controller.EvaluateCurrent(mode, params, frame.Pose);
        clip.Frames.push_back(std::move(frame));
        controller.Advance(dt, mode, params);
    }
    return clip;
}

} // namespace GameEngine::AjianMotion
