#include "AjianGaitController.h"

#include "AjianPoseReconstructor.h"
#include "Animation/HumanBone.h"
#include "Mathematics/Angle.h"
#include "Mathematics/Interpolation.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "Types/FormatNumber.h"
#include "Types/StringUtils.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace GameEngine::AjianMotion
{
namespace
{

using Animation::HumanBone;
using Mathematics::Quaternion;
using Mathematics::Vector3;

constexpr float kPi = std::numbers::pi_v<float>;
constexpr float kTwoPi = 2.0f * kPi;
constexpr float kBaseHipHeight = 0.96f;

float FiniteOr(float value, float fallback)
{
    return std::isfinite(value) ? value : fallback;
}

Quaternion EulerX(float radians)
{
    return Quaternion::FromAxisAngle(Vector3(1.0f, 0.0f, 0.0f), radians);
}

Quaternion EulerY(float radians)
{
    return Quaternion::FromAxisAngle(Vector3(0.0f, 1.0f, 0.0f), radians);
}

Quaternion EulerZ(float radians)
{
    return Quaternion::FromAxisAngle(Vector3(0.0f, 0.0f, 1.0f), radians);
}

void BlendBoneRotation(Animation::CanonicalHumanoidPose& pose,
                       HumanBone bone,
                       const Quaternion& target,
                       float weight)
{
    const float w = Math::Clamp01(weight);
    if (w <= 0.0f)
        return;
    const Quaternion current = pose.GetRotation(bone);
    pose.SetRotation(bone, Quaternion::Slerp(current, target, w));
}

void CurlRightFingers(Animation::CanonicalHumanoidPose& pose, float curlDeg, bool keepIndexStraight, float weight)
{
    const Quaternion curl = EulerZ(Mathematics::ToRadians(-curlDeg));
    const Quaternion halfCurl = EulerZ(Mathematics::ToRadians(-curlDeg * 0.65f));
    if (!keepIndexStraight)
    {
        BlendBoneRotation(pose, HumanBone::RightIndexProximal, curl, weight);
        BlendBoneRotation(pose, HumanBone::RightIndexIntermediate, curl, weight);
        BlendBoneRotation(pose, HumanBone::RightIndexDistal, halfCurl, weight);
    }
    BlendBoneRotation(pose, HumanBone::RightMiddleProximal, curl, weight);
    BlendBoneRotation(pose, HumanBone::RightMiddleIntermediate, curl, weight);
    BlendBoneRotation(pose, HumanBone::RightRingProximal, curl, weight);
    BlendBoneRotation(pose, HumanBone::RightRingIntermediate, curl, weight);
    BlendBoneRotation(pose, HumanBone::RightLittleProximal, curl, weight);
    BlendBoneRotation(pose, HumanBone::RightLittleIntermediate, curl, weight);
}

void ApplyWaveGesture(Animation::CanonicalHumanoidPose& pose, float gestureTime, float weight, float speed)
{
    const float osc = std::sin(gestureTime * kTwoPi * std::max(0.1f, speed));
    BlendBoneRotation(pose, HumanBone::RightShoulder, EulerZ(Mathematics::ToRadians(-14.0f)), weight);
    BlendBoneRotation(pose, HumanBone::RightUpperArm,
                      EulerZ(Mathematics::ToRadians(-125.0f)) * EulerX(Mathematics::ToRadians(-18.0f)), weight);
    BlendBoneRotation(pose, HumanBone::RightLowerArm,
                      EulerZ(Mathematics::ToRadians(-36.0f + 22.0f * osc)), weight);
    BlendBoneRotation(pose, HumanBone::RightHand,
                      EulerZ(Mathematics::ToRadians(18.0f * osc)), weight);
    BlendBoneRotation(pose, HumanBone::Head,
                      EulerY(Mathematics::ToRadians(8.0f)) * EulerZ(Mathematics::ToRadians(-4.0f * osc)), weight * 0.5f);
}

void ApplyPointGesture(Animation::CanonicalHumanoidPose& pose, float gestureTime, float weight, float speed)
{
    const float pulse = 0.5f + 0.5f * std::sin(gestureTime * kTwoPi * 0.45f * std::max(0.1f, speed));
    const float aim = Math::Lerp(0.85f, 1.0f, pulse);
    BlendBoneRotation(pose, HumanBone::Chest, EulerY(Mathematics::ToRadians(-10.0f * aim)), weight * 0.5f);
    BlendBoneRotation(pose, HumanBone::Head, EulerY(Mathematics::ToRadians(-8.0f * aim)), weight * 0.6f);
    BlendBoneRotation(pose, HumanBone::RightShoulder, EulerY(Mathematics::ToRadians(-12.0f * aim)), weight);
    BlendBoneRotation(pose, HumanBone::RightUpperArm,
                      EulerX(Mathematics::ToRadians(-84.0f * aim)) * EulerY(Mathematics::ToRadians(8.0f)), weight);
    BlendBoneRotation(pose, HumanBone::RightLowerArm, EulerX(Mathematics::ToRadians(-8.0f)), weight);
    BlendBoneRotation(pose, HumanBone::RightHand, EulerX(Mathematics::ToRadians(4.0f * pulse)), weight);
    CurlRightFingers(pose, 68.0f, /*keepIndexStraight=*/true, weight);
}

void ApplyBeckonGesture(Animation::CanonicalHumanoidPose& pose, float gestureTime, float weight, float speed)
{
    const float wave = 0.5f + 0.5f * std::sin(gestureTime * kTwoPi * 1.15f * std::max(0.1f, speed));
    BlendBoneRotation(pose, HumanBone::RightShoulder, EulerY(Mathematics::ToRadians(-10.0f)), weight);
    BlendBoneRotation(pose, HumanBone::RightUpperArm,
                      EulerX(Mathematics::ToRadians(-52.0f)) * EulerZ(Mathematics::ToRadians(-22.0f)), weight);
    BlendBoneRotation(pose, HumanBone::RightLowerArm,
                      EulerX(Mathematics::ToRadians(-56.0f - 28.0f * wave)), weight);
    BlendBoneRotation(pose, HumanBone::RightHand,
                      EulerX(Mathematics::ToRadians(24.0f - 36.0f * wave)), weight);
    CurlRightFingers(pose, 20.0f + 50.0f * wave, /*keepIndexStraight=*/false, weight);
    BlendBoneRotation(pose, HumanBone::Head, EulerX(Mathematics::ToRadians(-4.0f + 6.0f * wave)), weight * 0.45f);
}

void ApplySaluteGesture(Animation::CanonicalHumanoidPose& pose, float gestureTime, float weight, float speed)
{
    const float hold = Math::Clamp01(0.85f + 0.15f * std::sin(gestureTime * kTwoPi * 0.35f * std::max(0.1f, speed)));
    BlendBoneRotation(pose, HumanBone::Spine, EulerX(Mathematics::ToRadians(-2.0f * hold)), weight * 0.5f);
    BlendBoneRotation(pose, HumanBone::Chest, EulerX(Mathematics::ToRadians(-3.0f * hold)), weight * 0.5f);
    BlendBoneRotation(pose, HumanBone::RightShoulder, EulerZ(Mathematics::ToRadians(-16.0f * hold)), weight);
    BlendBoneRotation(pose, HumanBone::RightUpperArm,
                      EulerZ(Mathematics::ToRadians(-88.0f * hold)) * EulerX(Mathematics::ToRadians(-34.0f * hold)), weight);
    BlendBoneRotation(pose, HumanBone::RightLowerArm,
                      EulerZ(Mathematics::ToRadians(-112.0f * hold)) * EulerY(Mathematics::ToRadians(24.0f * hold)), weight);
    BlendBoneRotation(pose, HumanBone::RightHand, EulerY(Mathematics::ToRadians(-14.0f * hold)), weight);
}

void ApplyChopCutGesture(Animation::CanonicalHumanoidPose& pose, float gestureTime, float weight, float speed)
{
    const float cycle = std::fmod(gestureTime * std::max(0.1f, speed) * 1.4f, 1.0f);
    // Sharp downward slice followed by controlled lift (wrist-led cutting cadence).
    const float lift = (cycle < 0.35f) ? std::sin((cycle / 0.35f) * kPi * 0.5f)
                                       : (cycle < 0.55f ? (1.0f - (cycle - 0.35f) / 0.20f) : 0.0f);
    const float sweep = std::sin(gestureTime * kTwoPi * 0.25f * std::max(0.1f, speed));

    BlendBoneRotation(pose, HumanBone::Spine, EulerX(Mathematics::ToRadians(11.0f)), weight * 0.7f);
    BlendBoneRotation(pose, HumanBone::Chest, EulerX(Mathematics::ToRadians(8.0f)) * EulerY(Mathematics::ToRadians(-5.0f * sweep)), weight * 0.7f);
    BlendBoneRotation(pose, HumanBone::Head, EulerX(Mathematics::ToRadians(18.0f)), weight * 0.75f);

    // Stabilizer left arm holding item on worktop.
    BlendBoneRotation(pose, HumanBone::LeftUpperArm,
                      EulerX(Mathematics::ToRadians(-44.0f)) * EulerZ(Mathematics::ToRadians(28.0f)), weight);
    BlendBoneRotation(pose, HumanBone::LeftLowerArm,
                      EulerX(Mathematics::ToRadians(-68.0f)) * EulerY(Mathematics::ToRadians(-18.0f)), weight);

    // Right wrist-led chopping arm.
    BlendBoneRotation(pose, HumanBone::RightShoulder, EulerX(Mathematics::ToRadians(-8.0f * lift)), weight);
    BlendBoneRotation(pose, HumanBone::RightUpperArm,
                      EulerX(Mathematics::ToRadians(-38.0f - 18.0f * lift)) * EulerZ(Mathematics::ToRadians(-22.0f + 5.0f * sweep)), weight);
    BlendBoneRotation(pose, HumanBone::RightLowerArm,
                      EulerX(Mathematics::ToRadians(-66.0f - 28.0f * lift)), weight);
    BlendBoneRotation(pose, HumanBone::RightHand,
                      EulerX(Mathematics::ToRadians(16.0f - 34.0f * lift)), weight);
    CurlRightFingers(pose, 76.0f, /*keepIndexStraight=*/false, weight);
}

void ApplyCheerGesture(Animation::CanonicalHumanoidPose& pose, float gestureTime, float weight, float speed)
{
    const float pump = std::sin(gestureTime * kTwoPi * 1.35f * std::max(0.1f, speed));
    BlendBoneRotation(pose, HumanBone::Chest, EulerX(Mathematics::ToRadians(-8.0f + 4.0f * pump)), weight * 0.6f);
    BlendBoneRotation(pose, HumanBone::Head, EulerX(Mathematics::ToRadians(-10.0f + 4.0f * pump)), weight * 0.6f);
    BlendBoneRotation(pose, HumanBone::LeftShoulder, EulerZ(Mathematics::ToRadians(22.0f)), weight);
    BlendBoneRotation(pose, HumanBone::RightShoulder, EulerZ(Mathematics::ToRadians(-22.0f)), weight);
    BlendBoneRotation(pose, HumanBone::LeftUpperArm,
                      EulerZ(Mathematics::ToRadians(142.0f + 10.0f * pump)) * EulerX(Mathematics::ToRadians(-14.0f)), weight);
    BlendBoneRotation(pose, HumanBone::RightUpperArm,
                      EulerZ(Mathematics::ToRadians(-142.0f - 10.0f * pump)) * EulerX(Mathematics::ToRadians(-14.0f)), weight);
    BlendBoneRotation(pose, HumanBone::LeftLowerArm, EulerZ(Mathematics::ToRadians(22.0f + 18.0f * pump)), weight);
    BlendBoneRotation(pose, HumanBone::RightLowerArm, EulerZ(Mathematics::ToRadians(-22.0f - 18.0f * pump)), weight);
}

void ApplyThinkGesture(Animation::CanonicalHumanoidPose& pose, float gestureTime, float weight, float speed)
{
    const float nod = std::sin(gestureTime * kTwoPi * 0.35f * std::max(0.1f, speed));
    BlendBoneRotation(pose, HumanBone::Chest, EulerX(Mathematics::ToRadians(4.0f)) * EulerY(Mathematics::ToRadians(6.0f)), weight * 0.6f);
    BlendBoneRotation(pose, HumanBone::Head,
                      EulerX(Mathematics::ToRadians(10.0f + 4.0f * nod)) * EulerZ(Mathematics::ToRadians(7.0f)), weight * 0.85f);
    // Left forearm across torso supporting right elbow.
    BlendBoneRotation(pose, HumanBone::LeftUpperArm,
                      EulerX(Mathematics::ToRadians(-28.0f)) * EulerZ(Mathematics::ToRadians(44.0f)), weight);
    BlendBoneRotation(pose, HumanBone::LeftLowerArm,
                      EulerX(Mathematics::ToRadians(-84.0f)) * EulerY(Mathematics::ToRadians(-38.0f)), weight);
    // Right hand raised to chin.
    BlendBoneRotation(pose, HumanBone::RightUpperArm,
                      EulerX(Mathematics::ToRadians(-56.0f)) * EulerZ(Mathematics::ToRadians(-26.0f)), weight);
    BlendBoneRotation(pose, HumanBone::RightLowerArm,
                      EulerX(Mathematics::ToRadians(-108.0f)) * EulerY(Mathematics::ToRadians(26.0f)), weight);
    BlendBoneRotation(pose, HumanBone::RightHand, EulerX(Mathematics::ToRadians(-14.0f)), weight);
}

void ApplyReachOverlay(Animation::CanonicalHumanoidPose& pose, float gestureTime, float weight, float speed)
{
    const float w = Math::Clamp01(weight);
    if (w <= 1e-4f)
        return;
    const float pulse = 0.5f + 0.5f * std::sin(gestureTime * kTwoPi * 0.5f * std::max(0.1f, speed));
    const float reach = Math::Lerp(0.45f, 1.0f, pulse);
    BlendBoneRotation(pose, HumanBone::Spine, EulerX(Mathematics::ToRadians(8.0f * reach)), w * 0.6f);
    BlendBoneRotation(pose, HumanBone::Chest, EulerX(Mathematics::ToRadians(6.0f * reach)), w * 0.6f);
    BlendBoneRotation(pose, HumanBone::RightUpperArm,
                      EulerX(Mathematics::ToRadians(-72.0f * reach)) * EulerY(Mathematics::ToRadians(10.0f)), w);
    BlendBoneRotation(pose, HumanBone::RightLowerArm,
                      EulerX(Mathematics::ToRadians(-24.0f * (1.0f - 0.6f * reach))), w);
    BlendBoneRotation(pose, HumanBone::RightHand, EulerX(Mathematics::ToRadians(10.0f * reach)), w);
    BlendBoneRotation(pose, HumanBone::LeftUpperArm,
                      EulerX(Mathematics::ToRadians(-18.0f * reach)) * EulerZ(Mathematics::ToRadians(12.0f)), w * 0.5f);
}

float ModeCadenceScale(AjianGaitMode mode)
{
    switch (mode)
    {
    case AjianGaitMode::Idle: return 0.25f;
    case AjianGaitMode::Walk: return 1.0f;
    case AjianGaitMode::Run: return 1.55f;
    case AjianGaitMode::Sprint: return 2.05f;
    case AjianGaitMode::Wave: return 0.35f;
    case AjianGaitMode::Reach: return 0.35f;
    case AjianGaitMode::Turn: return 0.85f;
    }
    return 1.0f;
}

AjianGaitParams MakeSkillParams(float stride,
                                float cadence,
                                float stepHeight,
                                float armSwing,
                                float hipBounce,
                                float hipSway,
                                float torsoLeanDeg,
                                float turnRateDeg = 45.0f,
                                AjianTravelDirection travel = AjianTravelDirection::Straight,
                                AjianGestureKind gesture = AjianGestureKind::None,
                                float gestureWeight = 0.0f,
                                float gestureSpeed = 1.25f)
{
    AjianGaitParams p;
    p.StrideLength = stride;
    p.CadenceHz = cadence;
    p.StepHeight = stepHeight;
    p.ArmSwing = armSwing;
    p.HipBounce = hipBounce;
    p.HipSway = hipSway;
    p.TorsoLeanDegrees = torsoLeanDeg;
    p.TurnRateDegreesPerSec = turnRateDeg;
    p.TravelDirection = travel;
    p.Gesture = gesture;
    p.GestureWeight = gestureWeight;
    p.GestureSpeed = gestureSpeed;
    p.Sanitize();
    return p;
}

const std::array<AjianSkillPreset, 35>& BuildSkillLibrary()
{
    using Cat = AjianSkillCategory;
    using Cam = Components::AjianCameraPreset;
    static const std::array<AjianSkillPreset, 35> kLibrary = {{
        // --- Locomotion (6) ---
        {0, "move/firstwalk", Cat::Locomotion, "body12", "Natural Walk",
         "Procedural gait · Steady baseline walk",
         "Balanced heel-to-toe stride with natural counter-phase arm swing and pelvis sway.",
         5.0f, Cam::Angle42, false, AjianGaitMode::Walk,
         MakeSkillParams(0.72f, 1.65f, 0.14f, 0.65f, 0.04f, 0.03f, 6.0f)},
        {1, "move/longStep", Cat::Locomotion, "body12", "Long Stride Walk",
         "Procedural gait · Extended stride length",
         "Longer step envelope with deeper hip rotation and broader counter-swinging arms.",
         5.0f, Cam::Side90, false, AjianGaitMode::Walk,
         MakeSkillParams(1.06f, 1.42f, 0.18f, 0.85f, 0.05f, 0.038f, 8.5f)},
        {2, "move/variable", Cat::Locomotion, "route12", "Variable Pace Walk",
         "Parametric motion · Dynamic tempo ramp",
         "Transitions smoothly from relaxed stroll through brisk pace and back to calm walk.",
         7.9f, Cam::Angle42, false, AjianGaitMode::Walk,
         MakeSkillParams(0.84f, 1.75f, 0.16f, 0.75f, 0.045f, 0.032f, 7.5f)},
        {3, "move/briskJog", Cat::Locomotion, "body12", "Steady Jog",
         "Procedural gait · Aerobic running cadence",
         "Elevated knee drive, bent elbows, and springy double-frequency pelvis bounce.",
         4.0f, Cam::Angle42, false, AjianGaitMode::Run,
         MakeSkillParams(1.12f, 1.85f, 0.24f, 1.05f, 0.065f, 0.028f, 11.0f)},
        {4, "move/fastSprint", Cat::Locomotion, "body12", "Forward Sprint",
         "Procedural gait · High-energy sprint drive",
         "Aggressive forward torso lean with rapid high-knee cycle and full arm drive.",
         3.5f, Cam::Side90, false, AjianGaitMode::Sprint,
         MakeSkillParams(1.42f, 2.20f, 0.30f, 1.35f, 0.08f, 0.025f, 16.0f)},
        {5, "terrain/SoftTrail", Cat::Locomotion, "hike12", "Rolling Terrain Hike",
         "Parametric motion · Undulating trail locomotion",
         "Adaptive stride cadence and hip elevation tracking rolling ground contours.",
         6.5f, Cam::Angle42, false, AjianGaitMode::Walk,
         MakeSkillParams(0.76f, 1.50f, 0.22f, 0.72f, 0.055f, 0.04f, 9.5f)},

        // --- Turns & Pivots (5) ---
        {6, "move/p180", Cat::TurnsAndPivots, "pivot12", "Turn in Place 180",
         "Parametric motion · Planted 180-degree pivot",
         "Shifts weight onto the lead foot, cross-steps smoothly through 180 degrees, and settles.",
         3.2f, Cam::Front0, false, AjianGaitMode::Turn,
         MakeSkillParams(0.45f, 1.35f, 0.12f, 0.50f, 0.025f, 0.035f, 4.0f, 90.0f, AjianTravelDirection::TurnLeft)},
        {7, "reverse/ApprovedReverse", Cat::TurnsAndPivots, "pivot12", "Sprint and Reverse",
         "Parametric motion · High-speed brake and 180 cut",
         "Decelerates sharply from sprint, plants low into a hairpin reversal, and accelerates out.",
         4.4f, Cam::Angle42, false, AjianGaitMode::Run,
         MakeSkillParams(1.18f, 1.95f, 0.24f, 1.10f, 0.06f, 0.04f, 13.0f, 110.0f, AjianTravelDirection::TurnRight)},
        {8, "passby/YieldRight14", Cat::TurnsAndPivots, "pass_by12", "Yield and Rejoin",
         "Parametric motion · Lateral sidestep avoidance",
         "Rotates shoulders sideways to yield right around an obstacle before rejoining the travel line.",
         6.0f, Cam::Front0, false, AjianGaitMode::Walk,
         MakeSkillParams(0.70f, 1.58f, 0.14f, 0.55f, 0.035f, 0.06f, 5.5f, 35.0f, AjianTravelDirection::TurnRight)},
        {9, "move/arcLeft", Cat::TurnsAndPivots, "route12", "Curved Stride Left",
         "Stride steering · Left-banking walk arc",
         "Walks continuously along a left-turning arc with natural inward torso bank.",
         4.5f, Cam::Angle42, false, AjianGaitMode::Walk,
         MakeSkillParams(0.78f, 1.65f, 0.15f, 0.68f, 0.04f, 0.035f, 6.5f, 52.0f, AjianTravelDirection::TurnLeft)},
        {10, "move/arcRight", Cat::TurnsAndPivots, "route12", "Curved Stride Right",
         "Stride steering · Right-banking walk arc",
         "Walks continuously along a right-turning arc with counter-balanced hip yaw.",
         4.5f, Cam::Angle42, false, AjianGaitMode::Walk,
         MakeSkillParams(0.78f, 1.65f, 0.15f, 0.68f, 0.04f, 0.035f, 6.5f, 52.0f, AjianTravelDirection::TurnRight)},

        // --- Gestures & Emotes (5) ---
        {11, "emote/FriendlyWave", Cat::GesturesAndEmotes, "gesture", "Friendly Wave",
         "Editable gesture · Overhead greeting wave",
         "Relaxed standing base layered with a raised right-arm greeting wave and head tilt.",
         3.0f, Cam::Front0, false, AjianGaitMode::Idle,
         MakeSkillParams(0.0f, 0.80f, 0.05f, 0.25f, 0.01f, 0.02f, 2.0f, 0.0f, AjianTravelDirection::Straight, AjianGestureKind::Wave, 1.0f, 1.35f)},
        {12, "emote/PointForward", Cat::GesturesAndEmotes, "gesture", "Point Direction",
         "Editable gesture · Directional forward point",
         "Extends the right arm toward a target with index finger extended and torso alignment.",
         3.2f, Cam::Angle42, false, AjianGaitMode::Idle,
         MakeSkillParams(0.0f, 0.75f, 0.05f, 0.20f, 0.01f, 0.02f, 3.0f, 0.0f, AjianTravelDirection::Straight, AjianGestureKind::Point, 1.0f, 1.0f)},
        {13, "emote/BeckonCloser", Cat::GesturesAndEmotes, "gesture", "Beckon Closer",
         "Editable gesture · Rhythmic come-here beckon",
         "Raises right forearm with rhythmic palm-inward beckoning curl and encouraging nod.",
         3.0f, Cam::Front0, false, AjianGaitMode::Idle,
         MakeSkillParams(0.0f, 0.85f, 0.05f, 0.20f, 0.01f, 0.02f, 2.0f, 0.0f, AjianTravelDirection::Straight, AjianGestureKind::Beckon, 1.0f, 1.25f)},
        {14, "emote/FormalSalute", Cat::GesturesAndEmotes, "gesture", "Formal Salute",
         "Editable gesture · Crisp brow salute",
         "Upright attentive stance with right hand raised cleanly to the brow.",
         2.8f, Cam::Front0, false, AjianGaitMode::Idle,
         MakeSkillParams(0.0f, 0.60f, 0.04f, 0.10f, 0.005f, 0.01f, -1.0f, 0.0f, AjianTravelDirection::Straight, AjianGestureKind::Salute, 1.0f, 0.9f)},
        {15, "emote/VictoryCheer", Cat::GesturesAndEmotes, "gesture", "Victory Cheer",
         "Editable gesture · Two-arm celebration",
         "Energetic two-arm overhead pump with upbeat bounce and lifted gaze.",
         3.5f, Cam::Front0, false, AjianGaitMode::Idle,
         MakeSkillParams(0.0f, 1.20f, 0.08f, 0.45f, 0.045f, 0.025f, -3.0f, 0.0f, AjianTravelDirection::Straight, AjianGestureKind::Cheer, 1.0f, 1.45f)},

        // --- Reaching & Grasping (5) ---
        {16, "pick/Put", Cat::ReachingAndGrasping, "acquire12", "Pick and Place Cup",
         "Parametric motion · Forward grasp and placement",
         "Hinges at the hips to reach forward, grasp a tabletop cup, lift, and set it back cleanly.",
         4.2f, Cam::Angle42, true, AjianGaitMode::Reach,
         MakeSkillParams(0.25f, 1.0f, 0.08f, 0.40f, 0.02f, 0.025f, 12.0f)},
        {17, "along/FruitGo14", Cat::ReachingAndGrasping, "acquire12", "Pick Up on the Move",
         "Parametric motion · Stride-coupled side pickup",
         "Maintains walking momentum while reaching smoothly across to scoop an item on the pass.",
         4.8f, Cam::Angle42, true, AjianGaitMode::Walk,
         MakeSkillParams(0.86f, 1.72f, 0.16f, 0.72f, 0.045f, 0.035f, 10.0f)},
        {18, "counter/CounterCup14", Cat::ReachingAndGrasping, "acquire12", "High Shelf Reach",
         "Parametric motion · Overhead shelf placement",
         "Extends torso and right arm above shoulder height with gentle counterweight left arm.",
         3.6f, Cam::Angle42, true, AjianGaitMode::Reach,
         MakeSkillParams(0.20f, 0.90f, 0.08f, 0.35f, 0.02f, 0.02f, -4.0f)},
        {19, "threshold/PressGate14", Cat::ReachingAndGrasping, "swingdoor12", "Push Through Door",
         "Parametric motion · Latch press and side pass",
         "Extends left hand to press a door lever, rotates torso sideways, and steps smoothly through.",
         3.8f, Cam::Angle42, true, AjianGaitMode::Walk,
         MakeSkillParams(0.68f, 1.48f, 0.13f, 0.55f, 0.035f, 0.045f, 7.5f)},
        {20, "threshold/DrawSupport14", Cat::ReachingAndGrasping, "drawer12", "Drawer to Bowl",
         "Parametric motion · Low drawer pull and transfer",
         "Crouches slightly to pull a low drawer open, retrieves an item, and rises cleanly.",
         5.4f, Cam::Angle42, true, AjianGaitMode::Idle,
         MakeSkillParams(0.25f, 1.05f, 0.10f, 0.45f, 0.03f, 0.025f, 16.0f)},

        // --- Props & Cutting (5) ---
        {21, "kitchen/WristLedChop", Cat::PropsAndCutting, "worktop12", "Wrist-Led Chopping",
         "Wrist-led cuts · 7-slice worktop cadence",
         "Stabilizes with the left hand while driving rhythmic wrist-led slices across the cutting board.",
         4.5f, Cam::Angle42, true, AjianGaitMode::Idle,
         MakeSkillParams(0.0f, 1.10f, 0.04f, 0.30f, 0.015f, 0.02f, 11.0f, 0.0f, AjianTravelDirection::Straight, AjianGestureKind::ChopCut, 1.0f, 1.25f)},
        {22, "laborFlow/RelayTray17", Cat::PropsAndCutting, "worktop12", "Wipe a Tray",
         "Parametric motion · Circular bimanual tray wipe",
         "Sweeps a wide circular wiping arc across a held tray and relays grips between hands.",
         5.2f, Cam::Front0, true, AjianGaitMode::Idle,
         MakeSkillParams(0.15f, 1.15f, 0.06f, 0.50f, 0.02f, 0.035f, 9.0f)},
        {23, "work/CarryCrate", Cat::PropsAndCutting, "crate12", "Two-Hand Crate Carry",
         "Parametric motion · Loaded bimanual carry walk",
         "Cradles a medium crate in front of the chest with steady knee-damped loaded walking steps.",
         4.6f, Cam::Angle42, true, AjianGaitMode::Walk,
         MakeSkillParams(0.62f, 1.48f, 0.12f, 0.15f, 0.032f, 0.038f, 4.0f)},
        {24, "work/YardSweep", Cat::PropsAndCutting, "yard12", "Yard Sweep",
         "Parametric motion · Two-hand broom sweep cycle",
         "Twists through shoulders and hips to sweep wide rhythmic arcs across the ground.",
         4.8f, Cam::Angle42, true, AjianGaitMode::Idle,
         MakeSkillParams(0.30f, 1.25f, 0.08f, 0.65f, 0.025f, 0.055f, 12.0f)},
        {25, "work/EarthDig", Cat::PropsAndCutting, "earth12", "Shovel Dig Cycle",
         "Parametric motion · Drive, scoop, and toss cycle",
         "Alternates foot-driven blade press, deep hip hinge scoop, and lateral toss follow-through.",
         5.0f, Cam::Side90, true, AjianGaitMode::Idle,
         MakeSkillParams(0.32f, 1.10f, 0.16f, 0.70f, 0.045f, 0.04f, 15.0f)},

        // --- Athletic & Combat (5) ---
        {26, "flight/RailDash", Cat::AthleticAndCombat, "vault12", "Vault and Run",
         "Parametric motion · Approach, single-hand vault, runout",
         "Approaches at speed, plants one hand to vault cleanly over a waist rail, and accelerates out.",
         4.0f, Cam::Angle42, true, AjianGaitMode::Run,
         MakeSkillParams(1.24f, 2.05f, 0.30f, 1.15f, 0.07f, 0.035f, 14.0f)},
        {27, "jump/Spring", Cat::AthleticAndCombat, "jump12", "Running Jump",
         "Parametric motion · Run-up takeoff and landing",
         "Builds forward velocity, drives knees upward into a mid-air tuck, and absorbs the landing.",
         2.8f, Cam::Side90, false, AjianGaitMode::Run,
         MakeSkillParams(1.10f, 1.95f, 0.32f, 1.15f, 0.075f, 0.025f, 11.5f)},
        {28, "stairFlow/ArmFlowFree", Cat::AthleticAndCombat, "through_stairs12", "Stairs Stop and Run",
         "Parametric motion · Ascend stairs, pivot, sprint",
         "High-knee stair ascent transitioning through a crisp landing platform turn into a brisk run.",
         6.0f, Cam::Angle42, false, AjianGaitMode::Run,
         MakeSkillParams(0.78f, 1.90f, 0.34f, 0.95f, 0.065f, 0.03f, 12.5f, 75.0f, AjianTravelDirection::TurnRight)},
        {29, "climb/LadderWalk", Cat::AthleticAndCombat, "ladder12", "Climb a Ladder",
         "Parametric motion · Vertical alternating rung climb",
         "Alternates contralateral overhead rung reaches with high knee lifts along a vertical ladder.",
         6.2f, Cam::Side90, true, AjianGaitMode::Walk,
         MakeSkillParams(0.45f, 1.30f, 0.36f, 1.05f, 0.04f, 0.045f, 8.0f)},
        {30, "regain/CatchFromRush14", Cat::AthleticAndCombat, "balance12", "Recover Balance",
         "Parametric motion · Stumble catch and stabilization",
         "Recovers from a forward misstep with wide counter-balancing arms and a stabilizing catch step.",
         3.6f, Cam::Angle42, false, AjianGaitMode::Run,
         MakeSkillParams(0.92f, 1.85f, 0.22f, 1.25f, 0.06f, 0.065f, 18.0f)},

        // --- Sitting & Idle (4) ---
        {31, "move/shift", Cat::SittingAndIdle, "rest12", "Standing Weight Shift",
         "Parametric motion · Natural standing weight transfer",
         "Shifts balance gradually between left and right feet while glancing left and right.",
         6.0f, Cam::Front0, false, AjianGaitMode::Idle,
         MakeSkillParams(0.0f, 0.70f, 0.04f, 0.15f, 0.012f, 0.055f, 1.5f)},
        {32, "seating/SteadyLearn14", Cat::SittingAndIdle, "seat12", "Rise and Walk",
         "Parametric motion · Sit-to-stand transition into walk",
         "Leans forward from seated posture, extends smoothly to standing, and steps out into a walk.",
         3.9f, Cam::Angle42, false, AjianGaitMode::Walk,
         MakeSkillParams(0.70f, 1.55f, 0.14f, 0.60f, 0.038f, 0.03f, 8.0f)},
        {33, "seating/StoolPerch", Cat::SittingAndIdle, "stool12", "Seated Idle",
         "Parametric motion · Relaxed seated perch",
         "Seated hip and knee flexion with resting hands on thighs and gentle breathing cadence.",
         5.0f, Cam::Angle42, false, AjianGaitMode::Idle,
         MakeSkillParams(0.0f, 0.65f, 0.04f, 0.10f, 0.008f, 0.02f, 4.0f)},
        {34, "emote/DeepThink", Cat::SittingAndIdle, "rest12", "Pensive Idle",
         "Editable gesture · Standing contemplative pose",
         "Gentle standing weight shift paired with crossed support arm and chin-resting hand.",
         4.5f, Cam::Front0, false, AjianGaitMode::Idle,
         MakeSkillParams(0.0f, 0.65f, 0.04f, 0.12f, 0.01f, 0.035f, 3.0f, 0.0f, AjianTravelDirection::Straight, AjianGestureKind::Think, 1.0f, 0.85f)},
    }};
    return kLibrary;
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

const char* AjianTravelDirectionToString(AjianTravelDirection direction)
{
    switch (direction)
    {
    case AjianTravelDirection::Straight: return "Straight";
    case AjianTravelDirection::TurnLeft: return "Turn Left";
    case AjianTravelDirection::TurnRight: return "Turn Right";
    }
    return "Straight";
}

const char* AjianGestureKindToString(AjianGestureKind gesture)
{
    switch (gesture)
    {
    case AjianGestureKind::None: return "None";
    case AjianGestureKind::Wave: return "Wave";
    case AjianGestureKind::Point: return "Point";
    case AjianGestureKind::Beckon: return "Beckon";
    case AjianGestureKind::Salute: return "Salute";
    case AjianGestureKind::ChopCut: return "Chop / Cut";
    case AjianGestureKind::Cheer: return "Cheer";
    case AjianGestureKind::Think: return "Think";
    }
    return "None";
}

const char* AjianSkillCategoryToString(AjianSkillCategory category)
{
    switch (category)
    {
    case AjianSkillCategory::Locomotion: return "Locomotion";
    case AjianSkillCategory::TurnsAndPivots: return "Turns & Pivots";
    case AjianSkillCategory::GesturesAndEmotes: return "Gestures & Emotes";
    case AjianSkillCategory::ReachingAndGrasping: return "Reaching & Grasping";
    case AjianSkillCategory::PropsAndCutting: return "Props & Cutting";
    case AjianSkillCategory::AthleticAndCombat: return "Athletic & Combat";
    case AjianSkillCategory::SittingAndIdle: return "Sitting & Idle";
    }
    return "Locomotion";
}

const char* AjianCameraPresetToString(Components::AjianCameraPreset preset)
{
    switch (preset)
    {
    case Components::AjianCameraPreset::Front0: return "Front 0 deg";
    case Components::AjianCameraPreset::Angle42: return "Angle 42 deg";
    case Components::AjianCameraPreset::Side90: return "Side 90 deg";
    case Components::AjianCameraPreset::Back180: return "Back 180 deg";
    }
    return "Angle 42 deg";
}

float AjianCameraPresetDegrees(Components::AjianCameraPreset preset)
{
    switch (preset)
    {
    case Components::AjianCameraPreset::Front0: return 0.0f;
    case Components::AjianCameraPreset::Angle42: return 42.0f;
    case Components::AjianCameraPreset::Side90: return 90.0f;
    case Components::AjianCameraPreset::Back180: return 180.0f;
    }
    return 42.0f;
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
    GestureWeight = Math::Clamp01(FiniteOr(GestureWeight, 0.0f));
    GestureSpeed = std::clamp(FiniteOr(GestureSpeed, 1.25f), 0.1f, 5.0f);
    TurnRateDegreesPerSec = std::clamp(FiniteOr(TurnRateDegreesPerSec, 45.0f), -360.0f, 360.0f);
    if (static_cast<std::uint8_t>(TravelDirection) > static_cast<std::uint8_t>(AjianTravelDirection::TurnRight))
        TravelDirection = AjianTravelDirection::Straight;
    if (static_cast<std::uint8_t>(Gesture) > static_cast<std::uint8_t>(AjianGestureKind::Think))
        Gesture = AjianGestureKind::None;
}

void ApplyEditableGestureOverlay(Animation::CanonicalHumanoidPose& pose,
                                 AjianGestureKind gesture,
                                 float gestureTimeSeconds,
                                 float weight,
                                 float speed)
{
    const float w = Math::Clamp01(FiniteOr(weight, 0.0f));
    if (w <= 1e-4f || gesture == AjianGestureKind::None)
        return;
    const float gTime = (std::isfinite(gestureTimeSeconds) && gestureTimeSeconds >= 0.0f) ? gestureTimeSeconds : 0.0f;
    const float safeSpeed = std::clamp(FiniteOr(speed, 1.25f), 0.1f, 5.0f);

    switch (gesture)
    {
    case AjianGestureKind::Wave: ApplyWaveGesture(pose, gTime, w, safeSpeed); break;
    case AjianGestureKind::Point: ApplyPointGesture(pose, gTime, w, safeSpeed); break;
    case AjianGestureKind::Beckon: ApplyBeckonGesture(pose, gTime, w, safeSpeed); break;
    case AjianGestureKind::Salute: ApplySaluteGesture(pose, gTime, w, safeSpeed); break;
    case AjianGestureKind::ChopCut: ApplyChopCutGesture(pose, gTime, w, safeSpeed); break;
    case AjianGestureKind::Cheer: ApplyCheerGesture(pose, gTime, w, safeSpeed); break;
    case AjianGestureKind::Think: ApplyThinkGesture(pose, gTime, w, safeSpeed); break;
    case AjianGestureKind::None: break;
    }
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

    const float modeScale = ModeCadenceScale(mode);
    m_PhaseRadians = std::fmod(m_PhaseRadians + deltaSeconds * kTwoPi * params.CadenceHz * modeScale, kTwoPi);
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

    // Base breathing idle posture shared across modes (preserves upright rest orientation).
    const float breath = std::sin(phase);
    outPose.SetRootTranslation(Vector3(0.0f, kBaseHipHeight + 0.008f * breath, 0.0f));
    outPose.SetRotation(HumanBone::Hips, Quaternion::Identity());
    outPose.SetRotation(HumanBone::Spine, EulerX(Mathematics::ToRadians(1.2f * breath)));
    outPose.SetRotation(HumanBone::Chest, EulerX(Mathematics::ToRadians(1.8f * breath)));
    outPose.SetRotation(HumanBone::UpperChest, Quaternion::Identity());
    outPose.SetRotation(HumanBone::Neck, Quaternion::Identity());
    outPose.SetRotation(HumanBone::Head, EulerX(Mathematics::ToRadians(-1.0f * breath)));
    outPose.SetRotation(HumanBone::LeftShoulder, Quaternion::Identity());
    outPose.SetRotation(HumanBone::RightShoulder, Quaternion::Identity());
    outPose.SetRotation(HumanBone::LeftUpperArm, EulerZ(Mathematics::ToRadians(74.0f)));
    outPose.SetRotation(HumanBone::RightUpperArm, EulerZ(Mathematics::ToRadians(-74.0f)));
    outPose.SetRotation(HumanBone::LeftLowerArm, EulerX(Mathematics::ToRadians(-10.0f)));
    outPose.SetRotation(HumanBone::RightLowerArm, EulerX(Mathematics::ToRadians(-10.0f)));
    outPose.SetRotation(HumanBone::LeftHand, Quaternion::Identity());
    outPose.SetRotation(HumanBone::RightHand, Quaternion::Identity());
    outPose.SetRotation(HumanBone::LeftUpperLeg, Quaternion::Identity());
    outPose.SetRotation(HumanBone::RightUpperLeg, Quaternion::Identity());
    outPose.SetRotation(HumanBone::LeftLowerLeg, Quaternion::Identity());
    outPose.SetRotation(HumanBone::RightLowerLeg, Quaternion::Identity());
    outPose.SetRotation(HumanBone::LeftFoot, Quaternion::Identity());
    outPose.SetRotation(HumanBone::RightFoot, Quaternion::Identity());
    outPose.SetRotation(HumanBone::LeftToes, Quaternion::Identity());
    outPose.SetRotation(HumanBone::RightToes, Quaternion::Identity());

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

        const float steerSign = (params.TravelDirection == AjianTravelDirection::TurnLeft)
                                    ? 1.0f
                                    : (params.TravelDirection == AjianTravelDirection::TurnRight ? -1.0f : 0.0f);
        const float steerRate = std::max(12.0f, std::abs(params.TurnRateDegreesPerSec));
        const float steerYawBiasDeg = steerSign * std::clamp(steerRate * 0.28f, 6.0f, 28.0f);
        const float steerBankDeg = steerSign * std::clamp(steerRate * 0.12f, 2.5f, 12.0f);

        const float hipYawDeg = (mode == AjianGaitMode::Turn)
                                    ? std::fmod(gTime * (steerSign != 0.0f ? steerSign * steerRate : params.TurnRateDegreesPerSec), 360.0f)
                                    : (5.5f * strideGain * sinP + steerYawBiasDeg * 0.55f);
        const float hipRollDeg = 3.2f * cosP * (params.HipSway / 0.03f) + steerBankDeg * 0.35f;
        const float hipY = kBaseHipHeight + params.HipBounce * bounceScale * (0.5f * (1.0f + doubleSin)) - 0.02f * strideGain;
        const float hipX = params.HipSway * sinP + steerSign * 0.035f;
        const float hipZ = (mode == AjianGaitMode::Turn) ? 0.0f : (0.04f * params.StrideLength * cosP);

        outPose.SetRootTranslation(Vector3(hipX, hipY, hipZ));
        outPose.SetRotation(HumanBone::Hips,
                            EulerY(Mathematics::ToRadians(hipYawDeg)) * EulerZ(Mathematics::ToRadians(hipRollDeg)));

        const float leanRad = Mathematics::ToRadians(params.TorsoLeanDegrees * leanScale);
        const float counterTwistRad = Mathematics::ToRadians(-7.5f * strideGain * sinP + steerYawBiasDeg * 0.45f);
        const float bankRad = Mathematics::ToRadians(steerBankDeg * 0.5f);
        outPose.SetRotation(HumanBone::Spine, EulerX(leanRad * 0.45f) * EulerY(counterTwistRad * 0.45f) * EulerZ(bankRad * 0.5f));
        outPose.SetRotation(HumanBone::Chest, EulerX(leanRad * 0.35f) * EulerY(counterTwistRad * 0.55f) * EulerZ(bankRad * 0.5f));
        outPose.SetRotation(HumanBone::UpperChest, EulerX(leanRad * 0.20f) * EulerY(counterTwistRad * 0.35f));
        outPose.SetRotation(HumanBone::Neck, EulerX(-leanRad * 0.40f) * EulerY(Mathematics::ToRadians(steerYawBiasDeg * 0.35f)));
        outPose.SetRotation(HumanBone::Head, EulerX(-leanRad * 0.45f) * EulerY(-counterTwistRad * 0.35f + Mathematics::ToRadians(steerYawBiasDeg * 0.45f)));

        // Left & right legs (180 degrees out of phase; asymmetric gain during curved turns).
        const float leftGain = strideGain * (1.0f - 0.14f * steerSign);
        const float rightGain = strideGain * (1.0f + 0.14f * steerSign);
        const float leftSwing = std::max(0.0f, cosP);
        const float rightSwing = std::max(0.0f, -cosP);
        const float lHipPitch = Mathematics::ToRadians(-legAmpDeg * leftGain * sinP);
        const float rHipPitch = Mathematics::ToRadians(legAmpDeg * rightGain * sinP);
        const float lKneePitch = Mathematics::ToRadians(kneeLiftDeg * stepGain * leftSwing + 6.0f);
        const float rKneePitch = Mathematics::ToRadians(kneeLiftDeg * stepGain * rightSwing + 6.0f);
        const float lAnklePitch = Mathematics::ToRadians(-14.0f * leftSwing + 10.0f * sinP);
        const float rAnklePitch = Mathematics::ToRadians(-14.0f * rightSwing - 10.0f * sinP);
        const float lToePitch = Mathematics::ToRadians(std::max(0.0f, -sinP) * 18.0f);
        const float rToePitch = Mathematics::ToRadians(std::max(0.0f, sinP) * 18.0f);

        outPose.SetRotation(HumanBone::LeftUpperLeg, EulerX(lHipPitch) * EulerY(Mathematics::ToRadians(steerYawBiasDeg * 0.25f)));
        outPose.SetRotation(HumanBone::RightUpperLeg, EulerX(rHipPitch) * EulerY(Mathematics::ToRadians(steerYawBiasDeg * 0.25f)));
        outPose.SetRotation(HumanBone::LeftLowerLeg, EulerX(lKneePitch));
        outPose.SetRotation(HumanBone::RightLowerLeg, EulerX(rKneePitch));
        outPose.SetRotation(HumanBone::LeftFoot, EulerX(lAnklePitch));
        outPose.SetRotation(HumanBone::RightFoot, EulerX(rAnklePitch));
        outPose.SetRotation(HumanBone::LeftToes, EulerX(lToePitch));
        outPose.SetRotation(HumanBone::RightToes, EulerX(rToePitch));

        // Opposite-phase arm swing.
        const float lArmPitch = Mathematics::ToRadians(armSwingDeg * swingGain * sinP);
        const float rArmPitch = Mathematics::ToRadians(-armSwingDeg * swingGain * sinP);
        const float lElbow = Mathematics::ToRadians(-elbowBendDeg - 14.0f * swingGain * std::max(0.0f, sinP));
        const float rElbow = Mathematics::ToRadians(-elbowBendDeg - 14.0f * swingGain * std::max(0.0f, -sinP));

        outPose.SetRotation(HumanBone::LeftUpperArm,
                            EulerX(lArmPitch) * EulerZ(Mathematics::ToRadians(72.0f)));
        outPose.SetRotation(HumanBone::RightUpperArm,
                            EulerX(rArmPitch) * EulerZ(Mathematics::ToRadians(-72.0f)));
        outPose.SetRotation(HumanBone::LeftLowerArm, EulerX(lElbow));
        outPose.SetRotation(HumanBone::RightLowerArm, EulerX(rElbow));
    }

    if (mode == AjianGaitMode::Wave)
    {
        ApplyEditableGestureOverlay(outPose, AjianGestureKind::Wave, gTime, 1.0f, params.GestureSpeed);
    }
    else if (mode == AjianGaitMode::Reach)
    {
        ApplyReachOverlay(outPose, gTime, 1.0f, params.GestureSpeed);
    }
    else if (params.GestureWeight > 1e-4f)
    {
        const AjianGestureKind activeGesture =
            (params.Gesture == AjianGestureKind::None) ? AjianGestureKind::Wave : params.Gesture;
        ApplyEditableGestureOverlay(outPose, activeGesture, gTime, params.GestureWeight, params.GestureSpeed);
    }

    outPose.Sanitize();
}

std::span<const AjianSkillPreset> GetAjianSkillLibrary()
{
    return BuildSkillLibrary();
}

const AjianSkillPreset* FindAjianSkillByIndex(std::int32_t index)
{
    const auto lib = GetAjianSkillLibrary();
    if (index < 0 || static_cast<std::size_t>(index) >= lib.size())
        return nullptr;
    return &lib[static_cast<std::size_t>(index)];
}

const AjianSkillPreset* FindAjianSkillById(std::string_view id)
{
    if (id.empty())
        return nullptr;
    for (const AjianSkillPreset& preset : GetAjianSkillLibrary())
    {
        if (EqualsIgnoreCase(preset.Id, id))
            return &preset;
    }
    return nullptr;
}

void EvaluateSkillPreset(const AjianSkillPreset& preset,
                         const AjianGaitParams& rawParams,
                         float timeSeconds,
                         Animation::CanonicalHumanoidPose& outPose)
{
    AjianGaitParams params = rawParams;
    params.Sanitize();
    const float t = (std::isfinite(timeSeconds) && timeSeconds >= 0.0f) ? timeSeconds : 0.0f;
    const float dur = std::max(0.25f, preset.DurationSeconds);
    const float u = std::fmod(t, dur) / dur; // normalized [0, 1)

    AjianGaitController ctrl;
    const float phase = t * kTwoPi * params.CadenceHz * ModeCadenceScale(preset.BaseMode);
    ctrl.Evaluate(preset.BaseMode, params, phase, t, outPose);

    const std::string_view id(preset.Id);

    // Deterministic skill-specific kinematic shapers keyed to each upstream solver family.
    if (id == "move/variable")
    {
        const float paceMod = 0.65f + 0.55f * std::sin(u * kTwoPi);
        AjianGaitParams varied = params;
        varied.StrideLength *= paceMod;
        varied.StepHeight *= paceMod;
        ctrl.Evaluate(AjianGaitMode::Walk, varied, phase * (0.85f + 0.25f * paceMod), t, outPose);
    }
    else if (id == "terrain/SoftTrail")
    {
        const float undulation = 0.08f * std::sin(u * kTwoPi * 2.0f);
        Vector3 root = outPose.RootTranslation;
        root.y += undulation;
        outPose.SetRootTranslation(root);
        BlendBoneRotation(outPose, HumanBone::Spine, EulerX(Mathematics::ToRadians(12.0f + 8.0f * std::cos(u * kTwoPi * 2.0f))), 0.45f);
    }
    else if (id == "move/p180")
    {
        const float turnAlpha = Math::Clamp01(std::sin(u * kPi));
        const float yawRad = Mathematics::ToRadians(180.0f * turnAlpha);
        outPose.SetRotation(HumanBone::Hips, EulerY(yawRad));
        BlendBoneRotation(outPose, HumanBone::Chest, EulerY(Mathematics::ToRadians(24.0f * std::sin(u * kTwoPi))), 0.5f);
    }
    else if (id == "reverse/ApprovedReverse")
    {
        const float reverseEnv = (u < 0.45f) ? 0.0f : (u < 0.65f ? (u - 0.45f) / 0.20f : 1.0f);
        const float brakeDip = std::sin(Math::Clamp01((u - 0.35f) / 0.30f) * kPi);
        Vector3 root = outPose.RootTranslation;
        root.y -= 0.14f * brakeDip;
        outPose.SetRootTranslation(root);
        outPose.SetRotation(HumanBone::Hips, outPose.GetRotation(HumanBone::Hips) * EulerY(Mathematics::ToRadians(180.0f * reverseEnv)));
        BlendBoneRotation(outPose, HumanBone::LeftLowerLeg, EulerX(Mathematics::ToRadians(48.0f * brakeDip)), 0.65f);
        BlendBoneRotation(outPose, HumanBone::RightLowerLeg, EulerX(Mathematics::ToRadians(48.0f * brakeDip)), 0.65f);
    }
    else if (id == "passby/YieldRight14")
    {
        const float yieldEnv = std::sin(u * kPi);
        Vector3 root = outPose.RootTranslation;
        root.x += 0.26f * yieldEnv;
        outPose.SetRootTranslation(root);
        BlendBoneRotation(outPose, HumanBone::Chest, EulerY(Mathematics::ToRadians(-36.0f * yieldEnv)), 0.75f);
        BlendBoneRotation(outPose, HumanBone::Head, EulerY(Mathematics::ToRadians(28.0f * yieldEnv)), 0.75f);
    }
    else if (id == "pick/Put" || id == "along/FruitGo14")
    {
        const float reachEnv = std::sin(u * kPi);
        Vector3 root = outPose.RootTranslation;
        root.y -= 0.11f * reachEnv;
        outPose.SetRootTranslation(root);
        BlendBoneRotation(outPose, HumanBone::Spine, EulerX(Mathematics::ToRadians(22.0f * reachEnv)), 0.75f);
        BlendBoneRotation(outPose, HumanBone::RightUpperArm,
                          EulerX(Mathematics::ToRadians(-88.0f * reachEnv)) * EulerY(Mathematics::ToRadians(14.0f * reachEnv)), 0.85f);
        BlendBoneRotation(outPose, HumanBone::RightLowerArm, EulerX(Mathematics::ToRadians(-28.0f * (1.0f - 0.5f * reachEnv))), 0.85f);
        CurlRightFingers(outPose, 70.0f * reachEnv, false, 0.85f);
    }
    else if (id == "counter/CounterCup14")
    {
        const float liftEnv = std::sin(u * kPi);
        Vector3 root = outPose.RootTranslation;
        root.y += 0.045f * liftEnv;
        outPose.SetRootTranslation(root);
        BlendBoneRotation(outPose, HumanBone::Spine, EulerX(Mathematics::ToRadians(-7.0f * liftEnv)), 0.7f);
        BlendBoneRotation(outPose, HumanBone::RightShoulder, EulerZ(Mathematics::ToRadians(-20.0f * liftEnv)), 0.85f);
        BlendBoneRotation(outPose, HumanBone::RightUpperArm,
                          EulerX(Mathematics::ToRadians(-138.0f * liftEnv)) * EulerZ(Mathematics::ToRadians(-18.0f * liftEnv)), 0.9f);
        BlendBoneRotation(outPose, HumanBone::RightLowerArm, EulerX(Mathematics::ToRadians(-18.0f * liftEnv)), 0.8f);
    }
    else if (id == "threshold/PressGate14")
    {
        const float openEnv = std::sin(u * kPi);
        BlendBoneRotation(outPose, HumanBone::Chest, EulerY(Mathematics::ToRadians(34.0f * openEnv)), 0.8f);
        BlendBoneRotation(outPose, HumanBone::LeftUpperArm,
                          EulerX(Mathematics::ToRadians(-68.0f * openEnv)) * EulerZ(Mathematics::ToRadians(18.0f)), 0.9f);
        BlendBoneRotation(outPose, HumanBone::LeftLowerArm, EulerX(Mathematics::ToRadians(-26.0f * openEnv)), 0.85f);
    }
    else if (id == "threshold/DrawSupport14")
    {
        const float squatEnv = std::sin(u * kPi);
        Vector3 root = outPose.RootTranslation;
        root.y -= 0.24f * squatEnv;
        outPose.SetRootTranslation(root);
        BlendBoneRotation(outPose, HumanBone::LeftUpperLeg, EulerX(Mathematics::ToRadians(-48.0f * squatEnv)), 0.85f);
        BlendBoneRotation(outPose, HumanBone::RightUpperLeg, EulerX(Mathematics::ToRadians(-48.0f * squatEnv)), 0.85f);
        BlendBoneRotation(outPose, HumanBone::LeftLowerLeg, EulerX(Mathematics::ToRadians(78.0f * squatEnv)), 0.85f);
        BlendBoneRotation(outPose, HumanBone::RightLowerLeg, EulerX(Mathematics::ToRadians(78.0f * squatEnv)), 0.85f);
        BlendBoneRotation(outPose, HumanBone::Spine, EulerX(Mathematics::ToRadians(26.0f * squatEnv)), 0.85f);
        BlendBoneRotation(outPose, HumanBone::RightUpperArm, EulerX(Mathematics::ToRadians(-62.0f * squatEnv)), 0.85f);
        BlendBoneRotation(outPose, HumanBone::LeftUpperArm, EulerX(Mathematics::ToRadians(-48.0f * squatEnv)), 0.75f);
    }
    else if (id == "laborFlow/RelayTray17")
    {
        const float sweepX = std::sin(u * kTwoPi * 2.0f);
        const float sweepZ = std::cos(u * kTwoPi * 2.0f);
        BlendBoneRotation(outPose, HumanBone::Spine, EulerX(Mathematics::ToRadians(12.0f)), 0.75f);
        BlendBoneRotation(outPose, HumanBone::LeftUpperArm,
                          EulerX(Mathematics::ToRadians(-46.0f)) * EulerZ(Mathematics::ToRadians(22.0f)), 0.85f);
        BlendBoneRotation(outPose, HumanBone::LeftLowerArm, EulerX(Mathematics::ToRadians(-72.0f)), 0.85f);
        BlendBoneRotation(outPose, HumanBone::RightUpperArm,
                          EulerX(Mathematics::ToRadians(-48.0f + 16.0f * sweepZ)) * EulerY(Mathematics::ToRadians(22.0f * sweepX)), 0.9f);
        BlendBoneRotation(outPose, HumanBone::RightLowerArm,
                          EulerX(Mathematics::ToRadians(-58.0f - 18.0f * sweepZ)), 0.9f);
    }
    else if (id == "work/CarryCrate")
    {
        BlendBoneRotation(outPose, HumanBone::LeftUpperArm,
                          EulerX(Mathematics::ToRadians(-42.0f)) * EulerZ(Mathematics::ToRadians(20.0f)), 0.95f);
        BlendBoneRotation(outPose, HumanBone::RightUpperArm,
                          EulerX(Mathematics::ToRadians(-42.0f)) * EulerZ(Mathematics::ToRadians(-20.0f)), 0.95f);
        BlendBoneRotation(outPose, HumanBone::LeftLowerArm, EulerX(Mathematics::ToRadians(-82.0f)), 0.95f);
        BlendBoneRotation(outPose, HumanBone::RightLowerArm, EulerX(Mathematics::ToRadians(-82.0f)), 0.95f);
    }
    else if (id == "work/YardSweep")
    {
        const float sweep = std::sin(u * kTwoPi * 2.0f);
        BlendBoneRotation(outPose, HumanBone::Spine, EulerX(Mathematics::ToRadians(14.0f)) * EulerY(Mathematics::ToRadians(22.0f * sweep)), 0.85f);
        BlendBoneRotation(outPose, HumanBone::Chest, EulerY(Mathematics::ToRadians(18.0f * sweep)), 0.85f);
        BlendBoneRotation(outPose, HumanBone::LeftUpperArm, EulerX(Mathematics::ToRadians(-48.0f + 14.0f * sweep)) * EulerZ(Mathematics::ToRadians(26.0f)), 0.9f);
        BlendBoneRotation(outPose, HumanBone::RightUpperArm, EulerX(Mathematics::ToRadians(-58.0f - 18.0f * sweep)) * EulerZ(Mathematics::ToRadians(-24.0f)), 0.9f);
        BlendBoneRotation(outPose, HumanBone::LeftLowerArm, EulerX(Mathematics::ToRadians(-56.0f)), 0.85f);
        BlendBoneRotation(outPose, HumanBone::RightLowerArm, EulerX(Mathematics::ToRadians(-44.0f)), 0.85f);
    }
    else if (id == "work/EarthDig")
    {
        const float dig = std::sin(u * kTwoPi);
        const float dip = std::max(0.0f, dig);
        Vector3 root = outPose.RootTranslation;
        root.y -= 0.16f * dip;
        outPose.SetRootTranslation(root);
        BlendBoneRotation(outPose, HumanBone::Spine, EulerX(Mathematics::ToRadians(28.0f * dip)) * EulerY(Mathematics::ToRadians(-24.0f * dig)), 0.85f);
        BlendBoneRotation(outPose, HumanBone::LeftUpperLeg, EulerX(Mathematics::ToRadians(-34.0f * dip)), 0.75f);
        BlendBoneRotation(outPose, HumanBone::LeftLowerLeg, EulerX(Mathematics::ToRadians(52.0f * dip)), 0.75f);
        BlendBoneRotation(outPose, HumanBone::RightUpperArm, EulerX(Mathematics::ToRadians(-64.0f - 18.0f * dig)), 0.9f);
        BlendBoneRotation(outPose, HumanBone::LeftUpperArm, EulerX(Mathematics::ToRadians(-52.0f + 12.0f * dig)), 0.9f);
    }
    else if (id == "flight/RailDash")
    {
        const float vaultEnv = std::sin(Math::Clamp01((u - 0.25f) / 0.40f) * kPi);
        Vector3 root = outPose.RootTranslation;
        root.y += 0.36f * vaultEnv;
        outPose.SetRootTranslation(root);
        BlendBoneRotation(outPose, HumanBone::Hips, EulerZ(Mathematics::ToRadians(-28.0f * vaultEnv)) * EulerX(Mathematics::ToRadians(18.0f * vaultEnv)), 0.85f);
        BlendBoneRotation(outPose, HumanBone::LeftUpperLeg, EulerX(Mathematics::ToRadians(-68.0f * vaultEnv)), 0.85f);
        BlendBoneRotation(outPose, HumanBone::RightUpperLeg, EulerX(Mathematics::ToRadians(-54.0f * vaultEnv)), 0.85f);
        BlendBoneRotation(outPose, HumanBone::LeftLowerLeg, EulerX(Mathematics::ToRadians(88.0f * vaultEnv)), 0.85f);
        BlendBoneRotation(outPose, HumanBone::RightLowerLeg, EulerX(Mathematics::ToRadians(72.0f * vaultEnv)), 0.85f);
        BlendBoneRotation(outPose, HumanBone::RightUpperArm, EulerX(Mathematics::ToRadians(-90.0f * vaultEnv)) * EulerZ(Mathematics::ToRadians(-25.0f * vaultEnv)), 0.9f);
    }
    else if (id == "jump/Spring")
    {
        const float airEnv = std::sin(Math::Clamp01((u - 0.28f) / 0.44f) * kPi);
        const float crouchEnv = std::sin(Math::Clamp01((u - 0.14f) / 0.16f) * kPi) +
                                std::sin(Math::Clamp01((u - 0.72f) / 0.18f) * kPi);
        Vector3 root = outPose.RootTranslation;
        root.y += 0.44f * airEnv - 0.15f * std::min(1.0f, crouchEnv);
        outPose.SetRootTranslation(root);
        BlendBoneRotation(outPose, HumanBone::LeftUpperLeg, EulerX(Mathematics::ToRadians(-62.0f * airEnv - 32.0f * crouchEnv)), 0.85f);
        BlendBoneRotation(outPose, HumanBone::RightUpperLeg, EulerX(Mathematics::ToRadians(-56.0f * airEnv - 32.0f * crouchEnv)), 0.85f);
        BlendBoneRotation(outPose, HumanBone::LeftLowerLeg, EulerX(Mathematics::ToRadians(95.0f * airEnv + 58.0f * crouchEnv)), 0.85f);
        BlendBoneRotation(outPose, HumanBone::RightLowerLeg, EulerX(Mathematics::ToRadians(88.0f * airEnv + 58.0f * crouchEnv)), 0.85f);
        BlendBoneRotation(outPose, HumanBone::LeftUpperArm, EulerZ(Mathematics::ToRadians(125.0f * airEnv)), 0.75f);
        BlendBoneRotation(outPose, HumanBone::RightUpperArm, EulerZ(Mathematics::ToRadians(-125.0f * airEnv)), 0.75f);
    }
    else if (id == "climb/LadderWalk")
    {
        const float climbSin = std::sin(phase);
        const float climbCos = std::cos(phase);
        Vector3 root = outPose.RootTranslation;
        root.y = kBaseHipHeight + 0.06f * std::abs(climbSin);
        outPose.SetRootTranslation(root);
        outPose.SetRotation(HumanBone::LeftUpperArm, EulerX(Mathematics::ToRadians(-118.0f + 42.0f * climbSin)) * EulerZ(Mathematics::ToRadians(18.0f)));
        outPose.SetRotation(HumanBone::RightUpperArm, EulerX(Mathematics::ToRadians(-118.0f - 42.0f * climbSin)) * EulerZ(Mathematics::ToRadians(-18.0f)));
        outPose.SetRotation(HumanBone::LeftLowerArm, EulerX(Mathematics::ToRadians(-45.0f - 35.0f * std::max(0.0f, -climbSin))));
        outPose.SetRotation(HumanBone::RightLowerArm, EulerX(Mathematics::ToRadians(-45.0f - 35.0f * std::max(0.0f, climbSin))));
        outPose.SetRotation(HumanBone::LeftUpperLeg, EulerX(Mathematics::ToRadians(-48.0f - 34.0f * climbCos)));
        outPose.SetRotation(HumanBone::RightUpperLeg, EulerX(Mathematics::ToRadians(-48.0f + 34.0f * climbCos)));
        outPose.SetRotation(HumanBone::LeftLowerLeg, EulerX(Mathematics::ToRadians(62.0f + 36.0f * std::max(0.0f, climbCos))));
        outPose.SetRotation(HumanBone::RightLowerLeg, EulerX(Mathematics::ToRadians(62.0f + 36.0f * std::max(0.0f, -climbCos))));
    }
    else if (id == "regain/CatchFromRush14")
    {
        const float stumble = std::sin(Math::Clamp01((u - 0.15f) / 0.55f) * kPi);
        BlendBoneRotation(outPose, HumanBone::Spine, EulerX(Mathematics::ToRadians(26.0f * stumble)) * EulerZ(Mathematics::ToRadians(14.0f * stumble)), 0.85f);
        BlendBoneRotation(outPose, HumanBone::LeftUpperArm, EulerZ(Mathematics::ToRadians(28.0f)) * EulerX(Mathematics::ToRadians(-38.0f * stumble)), 0.85f);
        BlendBoneRotation(outPose, HumanBone::RightUpperArm, EulerZ(Mathematics::ToRadians(-28.0f)) * EulerX(Mathematics::ToRadians(32.0f * stumble)), 0.85f);
    }
    else if (id == "move/shift")
    {
        const float shift = std::sin(u * kTwoPi);
        const float gaze = std::sin(u * kTwoPi * 0.5f + 0.6f);
        Vector3 root = outPose.RootTranslation;
        root.x += 0.065f * shift;
        outPose.SetRootTranslation(root);
        BlendBoneRotation(outPose, HumanBone::Hips, EulerZ(Mathematics::ToRadians(4.5f * shift)), 0.8f);
        BlendBoneRotation(outPose, HumanBone::Head, EulerY(Mathematics::ToRadians(20.0f * gaze)), 0.8f);
    }
    else if (id == "seating/SteadyLearn14")
    {
        const float sitFactor = 1.0f - Math::Clamp01(u / 0.45f);
        Vector3 root = outPose.RootTranslation;
        root.y = Math::Lerp(root.y, 0.56f, sitFactor);
        outPose.SetRootTranslation(root);
        BlendBoneRotation(outPose, HumanBone::Spine, EulerX(Mathematics::ToRadians(18.0f * sitFactor)), 0.9f);
        BlendBoneRotation(outPose, HumanBone::LeftUpperLeg, EulerX(Mathematics::ToRadians(-84.0f * sitFactor)), 0.95f);
        BlendBoneRotation(outPose, HumanBone::RightUpperLeg, EulerX(Mathematics::ToRadians(-84.0f * sitFactor)), 0.95f);
        BlendBoneRotation(outPose, HumanBone::LeftLowerLeg, EulerX(Mathematics::ToRadians(86.0f * sitFactor)), 0.95f);
        BlendBoneRotation(outPose, HumanBone::RightLowerLeg, EulerX(Mathematics::ToRadians(86.0f * sitFactor)), 0.95f);
    }
    else if (id == "seating/StoolPerch")
    {
        const float sway = std::sin(u * kTwoPi);
        Vector3 root = outPose.RootTranslation;
        root.y = 0.58f + 0.008f * sway;
        outPose.SetRootTranslation(root);
        outPose.SetRotation(HumanBone::LeftUpperLeg, EulerX(Mathematics::ToRadians(-86.0f)));
        outPose.SetRotation(HumanBone::RightUpperLeg, EulerX(Mathematics::ToRadians(-86.0f)));
        outPose.SetRotation(HumanBone::LeftLowerLeg, EulerX(Mathematics::ToRadians(88.0f)));
        outPose.SetRotation(HumanBone::RightLowerLeg, EulerX(Mathematics::ToRadians(88.0f)));
        outPose.SetRotation(HumanBone::LeftUpperArm, EulerX(Mathematics::ToRadians(-28.0f)) * EulerZ(Mathematics::ToRadians(58.0f)));
        outPose.SetRotation(HumanBone::RightUpperArm, EulerX(Mathematics::ToRadians(-28.0f)) * EulerZ(Mathematics::ToRadians(-58.0f)));
        outPose.SetRotation(HumanBone::LeftLowerArm, EulerX(Mathematics::ToRadians(-52.0f)));
        outPose.SetRotation(HumanBone::RightLowerArm, EulerX(Mathematics::ToRadians(-52.0f)));
        BlendBoneRotation(outPose, HumanBone::Head, EulerY(Mathematics::ToRadians(12.0f * sway)), 0.7f);
    }

    // Preserve user-selected additive gesture overlay on top of any skill preset.
    if (params.Gesture != AjianGestureKind::None && params.GestureWeight > 1e-4f)
        ApplyEditableGestureOverlay(outPose, params.Gesture, t, params.GestureWeight, params.GestureSpeed);

    outPose.Sanitize();
}

Vector3 SamplePropTrailPoint(const AjianSkillPreset* preset,
                             const AjianGaitParams& rawParams,
                             float timeSeconds)
{
    AjianGaitParams params = rawParams;
    params.Sanitize();
    const float t = std::isfinite(timeSeconds) ? timeSeconds : 0.0f;
    const float speed = std::max(0.1f, params.GestureSpeed);

    if (preset && std::string_view(preset->Id) == "kitchen/WristLedChop")
    {
        const float cycle = std::fmod(std::max(0.0f, t) * speed * 1.4f, 1.0f);
        const float lift = (cycle < 0.35f) ? std::sin((cycle / 0.35f) * kPi * 0.5f)
                                           : (cycle < 0.55f ? (1.0f - (cycle - 0.35f) / 0.20f) : 0.0f);
        const float xDrift = 0.08f * std::sin(t * kTwoPi * 0.25f * speed);
        return Vector3(0.16f + xDrift, 0.92f + 0.19f * lift, 0.42f + 0.05f * std::cos(cycle * kTwoPi));
    }

    if (preset && std::string_view(preset->Id) == "laborFlow/RelayTray17")
    {
        const float a = t * kTwoPi * 0.45f * speed;
        return Vector3(0.14f + 0.18f * std::sin(a), 1.02f + 0.03f * std::sin(2.0f * a), 0.38f + 0.14f * std::cos(a));
    }

    if (preset && std::string_view(preset->Id) == "work/YardSweep")
    {
        const float a = t * kTwoPi * 0.45f * speed;
        return Vector3(0.42f * std::sin(a), 0.14f + 0.06f * std::abs(std::sin(a)), 0.52f + 0.16f * std::cos(a));
    }

    // Generic right-hand / prop arc following gait swing and gesture cadence.
    const float phase = t * kTwoPi * std::max(0.25f, params.CadenceHz);
    const float reach = (preset && preset->HasPropTrail) ? 0.44f : 0.32f;
    return Vector3(0.24f + 0.10f * std::cos(phase * 0.5f),
                   1.04f + 0.14f * std::sin(phase),
                   reach + 0.16f * params.ArmSwing * std::sin(phase));
}

AjianGaitParams ExtractGaitParamsFromComponent(const Components::AjianMotion& comp)
{
    AjianGaitParams p;
    p.StrideLength = comp.StrideLength;
    p.CadenceHz = comp.CadenceHz;
    p.StepHeight = comp.StepHeight;
    p.ArmSwing = comp.ArmSwing;
    p.HipBounce = comp.HipBounce;
    p.HipSway = comp.HipSway;
    p.TorsoLeanDegrees = comp.TorsoLeanDegrees;
    p.GestureWeight = comp.GestureWeight;
    p.GestureSpeed = comp.GestureSpeed;
    p.TurnRateDegreesPerSec = comp.TurnRateDegreesPerSec;
    p.TravelDirection = static_cast<AjianTravelDirection>(static_cast<std::uint8_t>(comp.TravelDirection));
    p.Gesture = static_cast<AjianGestureKind>(static_cast<std::uint8_t>(comp.GesturePreset));
    p.Sanitize();
    return p;
}

void ApplySkillPresetToComponent(const AjianSkillPreset& preset, Components::AjianMotion& comp)
{
    comp.UseSkillPreset = true;
    comp.UseClipPlayback = false;
    comp.SparseReconstructionMode = false;
    comp.SkillPresetIndex = preset.Index;
    comp.Mode = static_cast<Components::AjianGaitModeId>(static_cast<std::uint8_t>(preset.BaseMode));
    comp.DurationSeconds = preset.DurationSeconds;
    comp.CameraPreset = preset.RecommendedCamera;
    comp.ShowPropTrail = preset.HasPropTrail;

    comp.StrideLength = preset.DefaultParams.StrideLength;
    comp.CadenceHz = preset.DefaultParams.CadenceHz;
    comp.StepHeight = preset.DefaultParams.StepHeight;
    comp.ArmSwing = preset.DefaultParams.ArmSwing;
    comp.HipBounce = preset.DefaultParams.HipBounce;
    comp.HipSway = preset.DefaultParams.HipSway;
    comp.TorsoLeanDegrees = preset.DefaultParams.TorsoLeanDegrees;
    comp.TurnRateDegreesPerSec = preset.DefaultParams.TurnRateDegreesPerSec;
    comp.TravelDirection = static_cast<Components::AjianTravelDirection>(static_cast<std::uint8_t>(preset.DefaultParams.TravelDirection));
    comp.GesturePreset = static_cast<Components::AjianGesturePreset>(static_cast<std::uint8_t>(preset.DefaultParams.Gesture));
    comp.GestureWeight = preset.DefaultParams.GestureWeight;
    comp.GestureSpeed = preset.DefaultParams.GestureSpeed;
    comp.RequestSeek(0.0f);
}

void EvaluateComponentPose(const Components::AjianMotion& comp,
                           float timeSeconds,
                           Animation::CanonicalHumanoidPose& outPose)
{
    const AjianGaitParams params = ExtractGaitParamsFromComponent(comp);
    const float t = (std::isfinite(timeSeconds) && timeSeconds >= 0.0f) ? timeSeconds : 0.0f;

    if (comp.SparseReconstructionMode)
    {
        AjianSparseTargets targets;
        targets.RootPosition = Vector3(0.0f, kBaseHipHeight, 0.0f);
        targets.InputPoseCount = static_cast<std::uint8_t>(comp.SparsePoseCount);
        const float steerSign = (params.TravelDirection == AjianTravelDirection::TurnLeft)
                                    ? 1.0f
                                    : (params.TravelDirection == AjianTravelDirection::TurnRight ? -1.0f : 0.0f);
        targets.RootYawRadians = Mathematics::ToRadians(steerSign * 18.0f);
        targets.HeadTarget = comp.SparseHeadTarget;
        targets.HasHeadTarget = true;
        targets.LeftHandTarget = comp.SparseLeftHandTarget;
        targets.HasLeftHandTarget = true;
        targets.RightHandTarget = comp.SparseRightHandTarget;
        targets.HasRightHandTarget = true;
        targets.LeftFootTarget = comp.SparseLeftFootTarget;
        targets.HasLeftFootTarget = true;
        targets.RightFootTarget = comp.SparseRightFootTarget;
        targets.HasRightFootTarget = true;

        ReconstructPoseFromSparseTargets(targets, outPose);
        if (params.Gesture != AjianGestureKind::None && params.GestureWeight > 1e-4f)
            ApplyEditableGestureOverlay(outPose, params.Gesture, t, params.GestureWeight, params.GestureSpeed);
        outPose.Sanitize();
        return;
    }

    if (comp.UseSkillPreset)
    {
        if (const AjianSkillPreset* preset = FindAjianSkillByIndex(comp.SkillPresetIndex))
        {
            EvaluateSkillPreset(*preset, params, t, outPose);
            return;
        }
    }

    const auto mode = static_cast<AjianGaitMode>(
        std::clamp(static_cast<int>(comp.Mode), 0, static_cast<int>(AjianGaitMode::Turn)));
    const float phase = t * kTwoPi * params.CadenceHz * ModeCadenceScale(mode);
    AjianGaitController ctrl;
    ctrl.Evaluate(mode, params, phase, t, outPose);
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

AjianMotionClip BuildClipFromSkill(const AjianSkillPreset& preset,
                                   const AjianGaitParams& rawParams,
                                   float sampleRateHz)
{
    AjianGaitParams params = rawParams;
    params.Sanitize();
    const float duration = std::clamp(FiniteOr(preset.DurationSeconds, 4.0f), 0.25f, 30.0f);
    const float fps = std::clamp(FiniteOr(sampleRateHz, 30.0f), 5.0f, 120.0f);
    const int frameCount = std::max(2, static_cast<int>(std::round(duration * fps)) + 1);

    AjianMotionClip clip;
    clip.Name = std::string(preset.Id);
    clip.Looping = true;
    clip.Frames.reserve(static_cast<std::size_t>(frameCount));

    const float dt = duration / static_cast<float>(frameCount - 1);
    for (int i = 0; i < frameCount; ++i)
    {
        AjianMotionFrame frame;
        frame.TimeSeconds = static_cast<float>(i) * dt;
        EvaluateSkillPreset(preset, params, frame.TimeSeconds, frame.Pose);
        clip.Frames.push_back(std::move(frame));
    }
    return clip;
}

std::string BuildAjianPromptSummary(const Components::AjianMotion& comp)
{
    const AjianGaitParams params = ExtractGaitParamsFromComponent(comp);
    std::string out = "Ajian Motion";

    if (comp.SparseReconstructionMode)
    {
        out += " | Sparse Reconstruction (" +
               std::to_string(static_cast<int>(comp.SparsePoseCount)) + " input poses)";
    }
    else if (comp.UseClipPlayback && !comp.GetClipPathView().empty())
    {
        out += " | Imported Clip: " + std::string(comp.GetClipPathView());
    }
    else if (comp.UseSkillPreset)
    {
        if (const AjianSkillPreset* preset = FindAjianSkillByIndex(comp.SkillPresetIndex))
        {
            out += " | Preset: " + std::string(preset->Id) + " (" + preset->Title + ", " +
                   AjianSkillCategoryToString(preset->Category) + ", solver=" + preset->SolverTag + ")";
        }
    }
    else
    {
        const auto mode = static_cast<AjianGaitMode>(
            std::clamp(static_cast<int>(comp.Mode), 0, static_cast<int>(AjianGaitMode::Turn)));
        out += " | Gait Mode: " + std::string(AjianGaitModeToString(mode));
    }

    out += " | Travel: " + std::string(AjianTravelDirectionToString(params.TravelDirection));
    out += " | Stride: " + FormatFixed(params.StrideLength, 2) + "m";
    out += " | Cadence: " + FormatFixed(params.CadenceHz, 2) + "Hz";
    out += " | Step: " + FormatFixed(params.StepHeight, 2) + "m";
    out += " | Speed: " + FormatFixed(comp.PlaybackSpeed, 2) + "x";
    out += " | Gesture: " + std::string(AjianGestureKindToString(params.Gesture)) +
           " (w=" + FormatFixed(params.GestureWeight, 2) + ")";
    out += " | Duration: " + FormatFixed(comp.DurationSeconds, 2) + "s";
    return out;
}

} // namespace GameEngine::AjianMotion
