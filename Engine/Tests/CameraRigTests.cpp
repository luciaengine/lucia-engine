#include "Engine/Camera/CameraShake.h"
#include "Engine/Camera/FollowCamera2D.h"
#include "Engine/Camera/SubjectFraming.h"
#include "Engine/Camera/ThirdPersonCamera.h"
#include "Engine/Camera/VirtualCameraRig.h"

#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <limits>
#include <vector>

using namespace GameEngine::Camera;
using GameEngine::Mathematics::AABB;
using GameEngine::Mathematics::Quaternion;
using GameEngine::Mathematics::Rect;
using GameEngine::Mathematics::Vector2;
using GameEngine::Mathematics::Vector3;

namespace
{

constexpr float kEpsilon = 1e-3f;
constexpr float kPi = 3.14159265358979323846f;

float VectorDistance(const Vector3& a, const Vector3& b)
{
    return (a - b).Length();
}

float RotationAngleRadians(const Quaternion& a, const Quaternion& b)
{
    const float dot = std::min(1.0f, std::abs(glm::dot(a.Normalized().GetGLM(), b.Normalized().GetGLM())));
    return 2.0f * std::acos(dot);
}

} // namespace

// ============================================================================
// VirtualCameraRig tests
// ============================================================================

TEST(VirtualCameraRigTests, BlendCurvesMatchBoundaryAndMonotonicity)
{
    const std::array<CameraBlendCurve, 6> smoothCurves{
        CameraBlendCurve::Linear,
        CameraBlendCurve::SmoothStep,
        CameraBlendCurve::EaseInCubic,
        CameraBlendCurve::EaseOutCubic,
        CameraBlendCurve::EaseInOutCubic,
        CameraBlendCurve::Exponential};

    for (CameraBlendCurve curve : smoothCurves)
    {
        EXPECT_NEAR(EvaluateBlendCurve(curve, 0.0f), 0.0f, 1e-5f);
        EXPECT_NEAR(EvaluateBlendCurve(curve, 1.0f), 1.0f, 1e-5f);
        EXPECT_NEAR(EvaluateBlendCurve(curve, -0.5f), 0.0f, 1e-5f);
        EXPECT_NEAR(EvaluateBlendCurve(curve, 1.5f), 1.0f, 1e-5f);

        float previous = 0.0f;
        for (int i = 1; i <= 20; ++i)
        {
            const float value = EvaluateBlendCurve(curve, static_cast<float>(i) / 20.0f);
            EXPECT_GE(value, previous - 1e-6f);
            previous = value;
        }
    }

    EXPECT_FLOAT_EQ(EvaluateBlendCurve(CameraBlendCurve::Cut, 0.0f), 0.0f);
    EXPECT_FLOAT_EQ(EvaluateBlendCurve(CameraBlendCurve::Cut, 0.01f), 1.0f);
    EXPECT_LT(EvaluateBlendCurve(CameraBlendCurve::EaseInCubic, 0.5f), 0.5f);
    EXPECT_GT(EvaluateBlendCurve(CameraBlendCurve::EaseOutCubic, 0.5f), 0.5f);
    EXPECT_GT(EvaluateBlendCurve(CameraBlendCurve::Exponential, 0.5f, 6.0f), 0.8f);
}

TEST(VirtualCameraRigTests, PrioritySelectionAndSmoothPoseBlending)
{
    VirtualCameraRig rig(8u, 4u);

    VirtualCamera lowCam{};
    lowCam.Id = 1u;
    lowCam.Priority = 10;
    lowCam.Pose.Position = Vector3{0.0f, 2.0f, -5.0f};
    lowCam.Pose.Rotation = BuildCameraRotation(Vector3{0.0f, 0.0f, 1.0f});
    lowCam.Pose.FieldOfViewYRadians = 1.0f;
    lowCam.BlendIn = CameraBlendSettings{CameraBlendCurve::Linear, 1.0f, 6.0f};

    VirtualCamera highCam{};
    highCam.Id = 2u;
    highCam.Priority = 20;
    highCam.Enabled = false;
    highCam.Pose.Position = Vector3{10.0f, 4.0f, 5.0f};
    highCam.Pose.Rotation = BuildCameraRotation(Vector3{1.0f, 0.0f, 0.0f});
    highCam.Pose.FieldOfViewYRadians = 1.4f;
    highCam.BlendIn = CameraBlendSettings{CameraBlendCurve::Linear, 1.0f, 6.0f};

    ASSERT_TRUE(rig.RegisterOrUpdateCamera(lowCam));
    ASSERT_TRUE(rig.RegisterOrUpdateCamera(highCam));
    EXPECT_FALSE(rig.RegisterOrUpdateCamera(VirtualCamera{}));

    const CameraPose& initial = rig.Update(0.016f);
    EXPECT_EQ(rig.GetActiveCameraId(), 1u);
    EXPECT_FALSE(rig.IsBlending());
    EXPECT_NEAR(VectorDistance(initial.Position, lowCam.Pose.Position), 0.0f, kEpsilon);

    ASSERT_TRUE(rig.SetCameraEnabled(2u, true));
    const CameraPose& mid = rig.Update(0.5f);
    EXPECT_EQ(rig.GetActiveCameraId(), 2u);
    EXPECT_EQ(rig.GetPreviousCameraId(), 1u);
    EXPECT_TRUE(rig.IsBlending());
    EXPECT_NEAR(rig.GetBlendProgress(), 0.5f, kEpsilon);
    EXPECT_NEAR(mid.Position.x, 5.0f, kEpsilon);
    EXPECT_NEAR(mid.Position.y, 3.0f, kEpsilon);
    EXPECT_NEAR(mid.Position.z, 0.0f, kEpsilon);
    EXPECT_NEAR(mid.FieldOfViewYRadians, 1.2f, kEpsilon);
    EXPECT_NEAR(RotationAngleRadians(mid.Rotation, lowCam.Pose.Rotation), kPi * 0.25f, 1e-2f);
    EXPECT_NEAR(RotationAngleRadians(mid.Rotation, highCam.Pose.Rotation), kPi * 0.25f, 1e-2f);

    const CameraPose& end = rig.Update(0.5f);
    EXPECT_FALSE(rig.IsBlending());
    EXPECT_NEAR(rig.GetBlendProgress(), 1.0f, kEpsilon);
    EXPECT_NEAR(VectorDistance(end.Position, highCam.Pose.Position), 0.0f, kEpsilon);
    EXPECT_NEAR(end.FieldOfViewYRadians, 1.4f, kEpsilon);
}

TEST(VirtualCameraRigTests, InterruptedBlendStartsFromCurrentPoseWithoutPop)
{
    VirtualCameraRig rig;

    VirtualCamera camA{};
    camA.Id = 1u;
    camA.Priority = 1;
    camA.Pose.Position = Vector3{0.0f, 0.0f, 0.0f};
    camA.BlendIn = CameraBlendSettings{CameraBlendCurve::Linear, 1.0f, 6.0f};

    VirtualCamera camB = camA;
    camB.Id = 2u;
    camB.Priority = 2;
    camB.Enabled = false;
    camB.Pose.Position = Vector3{10.0f, 0.0f, 0.0f};

    VirtualCamera camC = camA;
    camC.Id = 3u;
    camC.Priority = 3;
    camC.Enabled = false;
    camC.Pose.Position = Vector3{10.0f, 10.0f, 0.0f};

    rig.RegisterOrUpdateCamera(camA);
    rig.RegisterOrUpdateCamera(camB);
    rig.RegisterOrUpdateCamera(camC);
    rig.Update(0.0f);

    rig.SetCameraEnabled(2u, true);
    const CameraPose& midAB = rig.Update(0.5f);
    EXPECT_NEAR(midAB.Position.x, 5.0f, kEpsilon);

    rig.SetCameraEnabled(3u, true);
    const CameraPose& startToC = rig.Update(0.0f);
    EXPECT_NEAR(VectorDistance(startToC.Position, midAB.Position), 0.0f, kEpsilon);
    EXPECT_TRUE(rig.IsBlending());

    const CameraPose& midToC = rig.Update(0.5f);
    EXPECT_NEAR(midToC.Position.x, 7.5f, kEpsilon);
    EXPECT_NEAR(midToC.Position.y, 5.0f, kEpsilon);
}

TEST(VirtualCameraRigTests, TransitionRulesAndOverrideAndShortestPathSlerp)
{
    VirtualCameraRig rig;

    VirtualCamera camA{};
    camA.Id = 1u;
    camA.Priority = 5;
    camA.Pose.Rotation = Quaternion(1.0f, 0.0f, 0.0f, 0.0f);

    VirtualCamera camB{};
    camB.Id = 2u;
    camB.Priority = 1;
    // Negated quaternion represents the same orientation; slerp must stay at identity.
    camB.Pose.Rotation = Quaternion(-1.0f, 0.0f, 0.0f, 0.0f);
    camB.BlendIn = CameraBlendSettings{CameraBlendCurve::Cut, 0.0f, 6.0f};

    rig.RegisterOrUpdateCamera(camA);
    rig.RegisterOrUpdateCamera(camB);
    rig.SetTransitionRule(VirtualCameraTransitionRule{
        1u, 2u, CameraBlendSettings{CameraBlendCurve::SmoothStep, 1.0f, 6.0f}});

    rig.Update(0.0f);
    rig.SetActiveOverride(2u);
    const CameraPose& blended = rig.Update(0.5f);
    EXPECT_EQ(rig.GetActiveCameraId(), 2u);
    EXPECT_TRUE(rig.IsBlending());
    EXPECT_NEAR(RotationAngleRadians(blended.Rotation, camA.Pose.Rotation), 0.0f, 1e-4f);

    rig.SnapToActive();
    EXPECT_FALSE(rig.IsBlending());

    rig.ClearActiveOverride();
    rig.Update(0.0f);
    EXPECT_EQ(rig.GetActiveCameraId(), 1u);
}

// ============================================================================
// ThirdPersonCamera tests
// ============================================================================

TEST(ThirdPersonCameraTests, PitchClampingAndYawWrappingAndShoulderOffset)
{
    ThirdPersonCameraConfig config{};
    config.DefaultDistance = 5.0f;
    config.MinPitchRadians = -0.5f;
    config.MaxPitchRadians = 0.75f;
    config.ShoulderOffset = Vector3{0.8f, 0.2f, 0.0f};
    config.PivotOffset = Vector3{0.0f, 1.5f, 0.0f};
    config.FollowDamping = 0.0f;
    config.RotationDamping = 0.0f;
    config.DistanceDamping = 0.0f;

    ThirdPersonCamera camera(config);
    camera.Reset(Vector3{0.0f, 0.0f, 0.0f}, 0.0f, 0.0f);

    const ThirdPersonCameraOutput& baseOut = camera.Update(0.016f, Vector3{0.0f, 0.0f, 0.0f});
    EXPECT_NEAR(baseOut.Pose.Position.x, 0.8f, kEpsilon);
    EXPECT_NEAR(baseOut.Pose.Position.y, 1.7f, kEpsilon);
    EXPECT_NEAR(baseOut.Pose.Position.z, -5.0f, kEpsilon);
    EXPECT_FALSE(baseOut.IsOccluded);

    camera.ApplyLookInput(kPi * 1.5f, 5.0f);
    camera.Update(0.016f, Vector3{0.0f, 0.0f, 0.0f});
    EXPECT_NEAR(camera.GetPitchRadians(), config.MaxPitchRadians, 1e-5f);
    EXPECT_NEAR(camera.GetYawRadians(), -kPi * 0.5f, 1e-4f);

    camera.ApplyLookInput(0.0f, -10.0f);
    camera.Update(0.016f, Vector3{0.0f, 0.0f, 0.0f});
    EXPECT_NEAR(camera.GetPitchRadians(), config.MinPitchRadians, 1e-5f);
}

TEST(ThirdPersonCameraTests, SphereCastOcclusionPullsInFastAndRecoversSmoothly)
{
    ThirdPersonCameraConfig config{};
    config.DefaultDistance = 6.0f;
    config.MinDistance = 1.0f;
    config.MaxDistance = 10.0f;
    config.ShoulderOffset = Vector3{0.0f, 0.0f, 0.0f};
    config.PivotOffset = Vector3{0.0f, 1.5f, 0.0f};
    config.ProbeRadius = 0.25f;
    config.WallPadding = 0.1f;
    config.CollisionPullInSpeed = 35.0f;
    config.CollisionRecoverSpeed = 3.0f;
    config.FollowDamping = 0.0f;
    config.DistanceDamping = 0.0f;

    ThirdPersonCamera camera(config);
    camera.Reset(Vector3{0.0f, 0.0f, 0.0f}, 0.0f, 0.0f);

    bool wallPresent = true;
    const SphereCastCallback wallProbe =
        [&wallPresent](const Vector3& origin, const Vector3& dir, float maxDistance, float radius)
        {
            EXPECT_GT(radius, 0.0f);
            EXPECT_NEAR(dir.Length(), 1.0f, 1e-4f);
            CameraCollisionHit hit{};
            if (wallPresent && maxDistance >= 2.0f)
            {
                hit.Hit = true;
                hit.Distance = 2.0f;
                hit.Point = origin + dir * 2.0f;
                hit.Normal = dir * -1.0f;
            }
            return hit;
        };

    const ThirdPersonCameraOutput& occluded = camera.Update(0.05f, Vector3{0.0f, 0.0f, 0.0f}, wallProbe);
    EXPECT_TRUE(occluded.IsOccluded);
    // Fast pull-in must drop drastically closer to target clearance (1.9 m) on the first frame.
    EXPECT_LT(occluded.EffectiveDistance, 3.0f);

    for (int i = 0; i < 10; ++i)
        camera.Update(0.05f, Vector3{0.0f, 0.0f, 0.0f}, wallProbe);
    const float settledOccluded = camera.GetCurrentArmLength();
    EXPECT_NEAR(settledOccluded, 1.9f, 0.05f);

    // Clear the wall and verify recovery is monotonic and significantly slower than pull-in.
    wallPresent = false;
    const ThirdPersonCameraOutput& recoverFirst = camera.Update(0.05f, Vector3{0.0f, 0.0f, 0.0f}, wallProbe);
    EXPECT_FALSE(recoverFirst.IsOccluded);
    EXPECT_GT(recoverFirst.EffectiveDistance, settledOccluded);
    EXPECT_LT(recoverFirst.EffectiveDistance, 3.0f);

    float prevDistance = recoverFirst.EffectiveDistance;
    for (int i = 0; i < 30; ++i)
    {
        const ThirdPersonCameraOutput& step = camera.Update(0.05f, Vector3{0.0f, 0.0f, 0.0f}, wallProbe);
        EXPECT_GE(step.EffectiveDistance, prevDistance - 1e-5f);
        prevDistance = step.EffectiveDistance;
    }
    EXPECT_NEAR(prevDistance, config.DefaultDistance, 0.1f);
}

// ============================================================================
// FollowCamera2D tests
// ============================================================================

TEST(FollowCamera2DTests, AsymmetricDeadZoneHoldsInsideAndTracksOutside)
{
    FollowCamera2DConfig config{};
    config.DeadZoneLeft = 1.0f;
    config.DeadZoneRight = 2.0f;
    config.DeadZoneBottom = 0.5f;
    config.DeadZoneTop = 2.0f;
    config.BaseOffset = Vector2{0.0f, 0.0f};
    config.LookAheadDistance = Vector2{0.0f, 0.0f};
    config.HorizontalDamping = 0.0f;
    config.VerticalDamping = 0.0f;

    FollowCamera2D camera(config);
    camera.Reset(Vector2{0.0f, 0.0f});

    // Inside asymmetric dead zone: camera remains stationary.
    Vector2 pos = camera.Update(0.016f, Vector2{1.8f, 1.8f});
    EXPECT_NEAR(pos.x, 0.0f, 1e-5f);
    EXPECT_NEAR(pos.y, 0.0f, 1e-5f);

    pos = camera.Update(0.016f, Vector2{-0.9f, -0.4f});
    EXPECT_NEAR(pos.x, 0.0f, 1e-5f);
    EXPECT_NEAR(pos.y, 0.0f, 1e-5f);

    // Exiting left edge moves camera by exact overshoot.
    pos = camera.Update(0.016f, Vector2{-1.5f, 0.0f});
    EXPECT_NEAR(pos.x, -0.5f, 1e-4f);
    EXPECT_NEAR(pos.y, 0.0f, 1e-4f);

    // Exiting bottom edge moves camera down.
    pos = camera.Update(0.016f, Vector2{-1.5f, -1.2f});
    EXPECT_NEAR(pos.y, -0.7f, 1e-4f);
}

TEST(FollowCamera2DTests, VelocityLookAheadSeparateDampingAndLevelBounds)
{
    FollowCamera2DConfig config{};
    config.DeadZoneLeft = 0.0f;
    config.DeadZoneRight = 0.0f;
    config.DeadZoneBottom = 0.0f;
    config.DeadZoneTop = 0.0f;
    config.BaseOffset = Vector2{0.0f, 0.0f};
    config.LookAheadDistance = Vector2{3.0f, 1.0f};
    config.LookAheadSpeedThreshold = 0.5f;
    config.LookAheadReferenceSpeed = 6.0f;
    config.LookAheadSmoothing = 12.0f;
    config.HorizontalDamping = 20.0f;
    config.VerticalDamping = 2.0f;
    config.VerticalFallingDamping = 15.0f;
    config.ViewportHalfExtents = Vector2{8.0f, 4.5f};

    FollowCamera2D camera(config);
    camera.Reset(Vector2{0.0f, 0.0f});

    // Horizontal damping must converge much faster than vertical damping for the same step.
    const Vector2 afterStep = camera.Update(0.1f, Vector2{4.0f, 4.0f}, Vector2{0.0f, 0.0f});
    EXPECT_GT(afterStep.x, afterStep.y * 2.0f);

    // Positive velocity introduces positive look-ahead offset.
    camera.Reset(Vector2{10.0f, 10.0f});
    for (int i = 0; i < 40; ++i)
        camera.Update(0.05f, Vector2{10.0f, 10.0f}, Vector2{6.0f, 0.0f});
    EXPECT_NEAR(camera.GetLookAheadOffset().x, 3.0f, 0.05f);
    EXPECT_NEAR(camera.GetPosition().x, 13.0f, 0.05f);

    // Level bounds clamping keeps viewport entirely inside world rectangle.
    camera.SetLevelBounds(Rect{0.0f, 0.0f, 40.0f, 20.0f}, true);
    const Vector2 clampedLow = camera.Update(0.05f, Vector2{-20.0f, -10.0f}, Vector2{-6.0f, 0.0f});
    EXPECT_GE(clampedLow.x - config.ViewportHalfExtents.x, -1e-4f);
    EXPECT_GE(clampedLow.y - config.ViewportHalfExtents.y, -1e-4f);

    camera.Reset(Vector2{100.0f, 100.0f});
    EXPECT_NEAR(camera.GetPosition().x, 32.0f, 1e-4f);
    EXPECT_NEAR(camera.GetPosition().y, 15.5f, 1e-4f);

    // Level narrower than viewport centers camera horizontally and vertically.
    camera.SetLevelBounds(Rect{5.0f, 2.0f, 10.0f, 6.0f}, true);
    EXPECT_NEAR(camera.GetPosition().x, 10.0f, 1e-4f);
    EXPECT_NEAR(camera.GetPosition().y, 5.0f, 1e-4f);
}

// ============================================================================
// CameraShake tests
// ============================================================================

TEST(CameraShakeTests, TraumaFalloffDecayAndBounds)
{
    CameraShakeConfig quadConfig{};
    quadConfig.TraumaDecayPerSecond = 1.0f;
    quadConfig.Falloff = CameraShakeFalloff::Quadratic;
    quadConfig.MaxTranslationOffset = Vector3{0.4f, 0.3f, 0.2f};
    quadConfig.MaxRotationOffsetRadians = Vector3{0.05f, 0.04f, 0.08f};
    quadConfig.NoiseOctaves = 3u;

    CameraShake quadShake(quadConfig);
    quadShake.SetTrauma(0.5f);
    const CameraShakeOffset quadSample = quadShake.Evaluate();
    EXPECT_NEAR(quadSample.Intensity, 0.25f, 1e-5f);

    CameraShakeConfig cubicConfig = quadConfig;
    cubicConfig.Falloff = CameraShakeFalloff::Cubic;
    CameraShake cubicShake(cubicConfig);
    cubicShake.SetTrauma(0.5f);
    const CameraShakeOffset cubicSample = cubicShake.Evaluate();
    EXPECT_NEAR(cubicSample.Intensity, 0.125f, 1e-5f);

    // NaN / negative trauma ignored; >1 clamped.
    quadShake.AddTrauma(std::numeric_limits<float>::quiet_NaN());
    quadShake.AddTrauma(-2.0f);
    EXPECT_NEAR(quadShake.GetTrauma(), 0.5f, 1e-5f);
    quadShake.AddTrauma(5.0f);
    EXPECT_NEAR(quadShake.GetTrauma(), 1.0f, 1e-5f);

    // Coherent bounded offsets across time.
    for (int i = 0; i < 60; ++i)
    {
        quadShake.SetTrauma(1.0f);
        const CameraShakeOffset sample = quadShake.Update(1.0f / 60.0f);
        EXPECT_LE(std::abs(sample.TranslationOffset.x), quadConfig.MaxTranslationOffset.x + 1e-4f);
        EXPECT_LE(std::abs(sample.TranslationOffset.y), quadConfig.MaxTranslationOffset.y + 1e-4f);
        EXPECT_LE(std::abs(sample.TranslationOffset.z), quadConfig.MaxTranslationOffset.z + 1e-4f);
        EXPECT_LE(std::abs(sample.RotationOffsetRadians.x), quadConfig.MaxRotationOffsetRadians.x + 1e-4f);
        EXPECT_LE(std::abs(sample.RotationOffsetRadians.y), quadConfig.MaxRotationOffsetRadians.y + 1e-4f);
        EXPECT_LE(std::abs(sample.RotationOffsetRadians.z), quadConfig.MaxRotationOffsetRadians.z + 1e-4f);
    }

    // Trauma decays cleanly to zero with zero residual offset.
    quadShake.SetTrauma(0.6f);
    const CameraShakeOffset settled = quadShake.Update(1.0f);
    EXPECT_FLOAT_EQ(settled.Trauma, 0.0f);
    EXPECT_FLOAT_EQ(settled.Intensity, 0.0f);
    EXPECT_NEAR(settled.TranslationOffset.Length(), 0.0f, 1e-6f);
}

TEST(CameraShakeTests, DirectionalImpulseQueueAndOverflowReplacement)
{
    CameraShake shake;
    shake.AddDirectionalImpulse(Vector3{0.0f, 0.5f, -0.25f}, 0.2f, 8.0f, 0.0f);
    EXPECT_EQ(shake.GetActiveImpulseCount(), 1u);

    const CameraShakeOffset initial = shake.Evaluate();
    EXPECT_NEAR(initial.TranslationOffset.y, 0.5f, 1e-4f);
    EXPECT_NEAR(initial.TranslationOffset.z, -0.25f, 1e-4f);

    const CameraShakeOffset mid = shake.Update(0.05f);
    EXPECT_GT(mid.TranslationOffset.y, 0.0f);
    EXPECT_LT(mid.TranslationOffset.y, 0.5f);

    const CameraShakeOffset done = shake.Update(0.25f);
    EXPECT_EQ(shake.GetActiveImpulseCount(), 0u);
    EXPECT_NEAR(done.TranslationOffset.Length(), 0.0f, 1e-6f);

    // Fill queue beyond capacity and confirm weakest impulse is replaced.
    for (size_t i = 0u; i < CameraShake::kMaxActiveImpulses; ++i)
        shake.AddDirectionalImpulse(Vector3{0.01f, 0.0f, 0.0f}, 1.0f, 4.0f, 0.0f);
    EXPECT_EQ(shake.GetActiveImpulseCount(), CameraShake::kMaxActiveImpulses);

    shake.AddDirectionalImpulse(Vector3{1.0f, 0.0f, 0.0f}, 1.0f, 4.0f, 0.0f);
    EXPECT_EQ(shake.GetActiveImpulseCount(), CameraShake::kMaxActiveImpulses);
    EXPECT_GT(shake.Evaluate().TranslationOffset.x, 1.0f);

    CameraPose basePose{};
    basePose.Position = Vector3{1.0f, 2.0f, 3.0f};
    const CameraPose shakenPose = shake.Evaluate().ApplyToPose(basePose);
    EXPECT_GT(shakenPose.Position.x, basePose.Position.x + 1.0f);
}

// ============================================================================
// SubjectFraming tests
// ============================================================================

TEST(SubjectFramingTests, PerspectiveSolverFramesAnimatedSamplesInsideAsymmetricSafeWindow)
{
    std::vector<AABB> samples;
    samples.push_back(AABB{Vector3{-1.0f, 0.0f, -0.5f}, Vector3{1.0f, 2.0f, 0.5f}});
    samples.push_back(AABB{Vector3{2.5f, 0.5f, 1.0f}, Vector3{4.5f, 3.2f, 2.5f}});
    samples.push_back(AABB{Vector3{-3.0f, -0.5f, -2.0f}, Vector3{-0.5f, 1.8f, 0.2f}});
    samples.push_back(AABB::Empty());

    SubjectFramingConfig config{};
    config.Projection = SubjectFramingProjection::Perspective;
    config.ViewDirection = Vector3{0.5f, -0.25f, 1.0f};
    config.AspectRatio = 16.0f / 9.0f;
    config.FieldOfViewYRadians = 0.9f;
    config.SafeWindow = SubjectFramingSafeWindow{-0.8f, 0.6f, -0.7f, 0.85f};
    config.PaddingRatio = 0.08f;

    const SubjectFramingResult result = SolveSubjectFraming(samples, config);
    ASSERT_TRUE(result.Success);
    EXPECT_GT(result.CameraDistance, 0.0f);
    EXPECT_FALSE(result.Pose.IsOrthographic);
    EXPECT_TRUE(result.Verification.AllSamplesInsideSafeWindow);
    EXPECT_EQ(result.Verification.SampleCount, 3u);
    EXPECT_EQ(result.Verification.FailingSampleCount, 0u);
    EXPECT_GE(result.Verification.WorstClearanceMargin, 0.0f);
    EXPECT_GE(result.Verification.MinObservedNdcX, config.SafeWindow.MinX - 1e-4f);
    EXPECT_LE(result.Verification.MaxObservedNdcX, config.SafeWindow.MaxX + 1e-4f);
    EXPECT_GE(result.Verification.MinObservedNdcY, config.SafeWindow.MinY - 1e-4f);
    EXPECT_LE(result.Verification.MaxObservedNdcY, config.SafeWindow.MaxY + 1e-4f);
}

TEST(SubjectFramingTests, OrthographicSolverFramesSamplesAndDetectsBadFraming)
{
    const std::array<AABB, 3> samples{
        AABB{Vector3{-2.0f, 0.0f, -1.0f}, Vector3{2.0f, 3.0f, 1.0f}},
        AABB{Vector3{1.0f, 1.0f, -0.5f}, Vector3{5.0f, 4.5f, 1.5f}},
        AABB{Vector3{-4.0f, -1.0f, -2.0f}, Vector3{-1.0f, 2.5f, 0.5f}}};

    SubjectFramingConfig config{};
    config.Projection = SubjectFramingProjection::Orthographic;
    config.ViewDirection = Vector3{-0.4f, -0.3f, 1.0f};
    config.AspectRatio = 4.0f / 3.0f;
    config.SafeWindow = SubjectFramingSafeWindow{-0.85f, 0.85f, -0.8f, 0.8f};
    config.PaddingRatio = 0.05f;

    const SubjectFramingResult result = SolveSubjectFraming(samples, config);
    ASSERT_TRUE(result.Success);
    EXPECT_TRUE(result.Pose.IsOrthographic);
    EXPECT_GT(result.OrthographicHalfWidth, 0.0f);
    EXPECT_GT(result.OrthographicHalfHeight, 0.0f);
    EXPECT_TRUE(result.Verification.AllSamplesInsideSafeWindow);
    EXPECT_GE(result.Verification.WorstClearanceMargin, 0.0f);

    // Deliberately shrink the orthographic volume and verify the checker catches the violation.
    SubjectFramingResult broken = result;
    broken.Pose.OrthographicHalfHeight *= 0.25f;
    broken.ProjectionMatrix = BuildProjectionMatrix(broken.Pose, config.AspectRatio);
    const SubjectFramingVerification failedCheck = VerifySubjectFraming(samples, broken, config);
    EXPECT_FALSE(failedCheck.AllSamplesInsideSafeWindow);
    EXPECT_GT(failedCheck.FailingSampleCount, 0u);
    EXPECT_LT(failedCheck.WorstClearanceMargin, 0.0f);

    // Empty input list fails gracefully.
    const std::array<AABB, 1> emptyOnly{AABB::Empty()};
    EXPECT_FALSE(SolveSubjectFraming(emptyOnly, config).Success);
}
