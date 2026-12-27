#include "Engine/Camera/ThirdPersonCamera.h"

#include "Mathematics/Geometry.h"
#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Camera
{

namespace
{

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 2.0f * kPi;
constexpr float kMinEpsilon = 1e-4f;

float WrapAngleRadians(float radians)
{
    if (!std::isfinite(radians))
        return 0.0f;
    float wrapped = std::fmod(radians + kPi, kTwoPi);
    if (wrapped < 0.0f)
        wrapped += kTwoPi;
    return wrapped - kPi;
}

float ExponentialSmoothingFactor(float speed, float deltaSeconds)
{
    if (speed <= 0.0f || deltaSeconds <= 0.0f)
        return 1.0f;
    return 1.0f - std::exp(-speed * deltaSeconds);
}

float SmoothAngleRadians(float current, float target, float speed, float deltaSeconds)
{
    const float alpha = ExponentialSmoothingFactor(speed, deltaSeconds);
    const float delta = WrapAngleRadians(target - current);
    return WrapAngleRadians(current + delta * alpha);
}

Mathematics::Vector3 ComputeLookForward(float yawRadians, float pitchRadians)
{
    const float cosPitch = std::cos(pitchRadians);
    return Mathematics::Vector3{
        std::sin(yawRadians) * cosPitch,
        std::sin(pitchRadians),
        std::cos(yawRadians) * cosPitch}.NormalizeOr(Mathematics::Vector3{0.0f, 0.0f, 1.0f});
}

} // namespace

ThirdPersonCamera::ThirdPersonCamera(const ThirdPersonCameraConfig& config)
{
    SetConfig(config);
}

void ThirdPersonCamera::SetConfig(const ThirdPersonCameraConfig& config)
{
    m_Config = config;
    m_Config.MinDistance = std::max(m_Config.MinDistance, kMinEpsilon);
    m_Config.MaxDistance = std::max(m_Config.MaxDistance, m_Config.MinDistance);
    m_Config.DefaultDistance = std::clamp(m_Config.DefaultDistance, m_Config.MinDistance, m_Config.MaxDistance);
    if (m_Config.MaxPitchRadians < m_Config.MinPitchRadians)
        std::swap(m_Config.MinPitchRadians, m_Config.MaxPitchRadians);
    m_Config.ProbeRadius = std::max(m_Config.ProbeRadius, 0.0f);
    m_Config.WallPadding = std::max(m_Config.WallPadding, 0.0f);

    m_TargetDistance = std::clamp(m_TargetDistance, m_Config.MinDistance, m_Config.MaxDistance);
    m_SmoothedDesiredDistance = std::clamp(m_SmoothedDesiredDistance, m_Config.MinDistance, m_Config.MaxDistance);
    m_TargetPitchRadians = std::clamp(m_TargetPitchRadians, m_Config.MinPitchRadians, m_Config.MaxPitchRadians);
    m_CurrentPitchRadians = std::clamp(m_CurrentPitchRadians, m_Config.MinPitchRadians, m_Config.MaxPitchRadians);

    if (!m_HasInitialized)
    {
        m_TargetDistance = m_Config.DefaultDistance;
        m_SmoothedDesiredDistance = m_Config.DefaultDistance;
        m_CurrentArmLength = m_Config.DefaultDistance;
    }
}

void ThirdPersonCamera::Reset(const Mathematics::Vector3& targetPosition,
                              float yawRadians,
                              float pitchRadians)
{
    m_SmoothedPivot = targetPosition + m_Config.PivotOffset;
    m_TargetYawRadians = WrapAngleRadians(yawRadians);
    m_CurrentYawRadians = m_TargetYawRadians;
    m_TargetPitchRadians = std::clamp(pitchRadians, m_Config.MinPitchRadians, m_Config.MaxPitchRadians);
    m_CurrentPitchRadians = m_TargetPitchRadians;
    m_TargetDistance = m_Config.DefaultDistance;
    m_SmoothedDesiredDistance = m_Config.DefaultDistance;
    m_CurrentArmLength = m_Config.DefaultDistance;
    m_HasInitialized = true;

    const Mathematics::Vector3 forward = ComputeLookForward(m_CurrentYawRadians, m_CurrentPitchRadians);
    const Mathematics::Quaternion rotation = BuildCameraRotation(forward);
    const Mathematics::Vector3 right = rotation.Rotate(Mathematics::Vector3{1.0f, 0.0f, 0.0f});
    const Mathematics::Vector3 up = rotation.Rotate(Mathematics::Vector3{0.0f, 1.0f, 0.0f});
    const Mathematics::Vector3 shoulderPivot = m_SmoothedPivot +
                                               right * m_Config.ShoulderOffset.x +
                                               up * m_Config.ShoulderOffset.y +
                                               forward * m_Config.ShoulderOffset.z;

    m_Output.PivotWorld = shoulderPivot;
    m_Output.EffectiveDistance = m_CurrentArmLength;
    m_Output.DesiredDistance = m_TargetDistance;
    m_Output.IsOccluded = false;
    m_Output.Pose.Position = shoulderPivot - forward * m_CurrentArmLength;
    m_Output.Pose.Rotation = rotation;
    m_Output.Pose.FieldOfViewYRadians = m_Config.FieldOfViewYRadians;
    m_Output.Pose.NearClip = m_Config.NearClip;
    m_Output.Pose.FarClip = m_Config.FarClip;
    m_Output.Pose.IsOrthographic = false;
    m_Output.LookTargetWorld = shoulderPivot + forward * std::max(m_CurrentArmLength, 1.0f);
}

void ThirdPersonCamera::ApplyLookInput(float deltaYawRadians, float deltaPitchRadians)
{
    m_TargetYawRadians = WrapAngleRadians(m_TargetYawRadians + deltaYawRadians);
    m_TargetPitchRadians = std::clamp(m_TargetPitchRadians + deltaPitchRadians,
                                      m_Config.MinPitchRadians,
                                      m_Config.MaxPitchRadians);
}

void ThirdPersonCamera::SetOrbitAngles(float yawRadians, float pitchRadians)
{
    m_TargetYawRadians = WrapAngleRadians(yawRadians);
    m_TargetPitchRadians = std::clamp(pitchRadians, m_Config.MinPitchRadians, m_Config.MaxPitchRadians);
}

void ThirdPersonCamera::SetDesiredDistance(float distance)
{
    if (!std::isfinite(distance))
        return;
    m_TargetDistance = std::clamp(distance, m_Config.MinDistance, m_Config.MaxDistance);
}

void ThirdPersonCamera::AddZoomInput(float deltaDistance)
{
    if (!std::isfinite(deltaDistance))
        return;
    SetDesiredDistance(m_TargetDistance + deltaDistance);
}

const ThirdPersonCameraOutput& ThirdPersonCamera::Update(float deltaSeconds,
                                                         const Mathematics::Vector3& targetPosition,
                                                         const SphereCastCallback& sphereCast)
{
    if (!m_HasInitialized)
        Reset(targetPosition, m_TargetYawRadians, m_TargetPitchRadians);

    const float safeDt = (std::isfinite(deltaSeconds) && deltaSeconds > 0.0f) ? deltaSeconds : 0.0f;

    const Mathematics::Vector3 desiredPivot = targetPosition + m_Config.PivotOffset;
    const float followAlpha = ExponentialSmoothingFactor(m_Config.FollowDamping, safeDt);
    m_SmoothedPivot = Mathematics::Lerp(m_SmoothedPivot, desiredPivot, followAlpha);

    m_CurrentYawRadians = SmoothAngleRadians(m_CurrentYawRadians, m_TargetYawRadians, m_Config.RotationDamping, safeDt);
    if (m_Config.RotationDamping <= 0.0f || safeDt <= 0.0f)
    {
        m_CurrentPitchRadians = m_TargetPitchRadians;
    }
    else
    {
        const float rotAlpha = ExponentialSmoothingFactor(m_Config.RotationDamping, safeDt);
        m_CurrentPitchRadians = Math::Lerp(m_CurrentPitchRadians, m_TargetPitchRadians, rotAlpha);
    }
    m_CurrentPitchRadians = std::clamp(m_CurrentPitchRadians, m_Config.MinPitchRadians, m_Config.MaxPitchRadians);

    const float distAlpha = ExponentialSmoothingFactor(m_Config.DistanceDamping, safeDt);
    m_SmoothedDesiredDistance = Math::Lerp(m_SmoothedDesiredDistance, m_TargetDistance, distAlpha);

    const Mathematics::Vector3 forward = ComputeLookForward(m_CurrentYawRadians, m_CurrentPitchRadians);
    const Mathematics::Quaternion rotation = BuildCameraRotation(forward);
    const Mathematics::Vector3 right = rotation.Rotate(Mathematics::Vector3{1.0f, 0.0f, 0.0f});
    const Mathematics::Vector3 up = rotation.Rotate(Mathematics::Vector3{0.0f, 1.0f, 0.0f});

    // Apply over-shoulder offset safely by sphere-casting from the center pivot to the offset pivot.
    const Mathematics::Vector3 shoulderDelta = right * m_Config.ShoulderOffset.x +
                                               up * m_Config.ShoulderOffset.y +
                                               forward * m_Config.ShoulderOffset.z;
    Mathematics::Vector3 shoulderPivot = m_SmoothedPivot + shoulderDelta;
    const float shoulderLength = shoulderDelta.Length();
    if (sphereCast && shoulderLength > kMinEpsilon)
    {
        const Mathematics::Vector3 shoulderDir = shoulderDelta / shoulderLength;
        const CameraCollisionHit shoulderHit =
            sphereCast(m_SmoothedPivot, shoulderDir, shoulderLength, m_Config.ProbeRadius);
        if (shoulderHit.Hit)
        {
            const float safeShoulderDist = std::max(0.0f, shoulderHit.Distance - m_Config.WallPadding);
            shoulderPivot = m_SmoothedPivot + shoulderDir * std::min(safeShoulderDist, shoulderLength);
        }
    }

    const Mathematics::Vector3 armDirection = forward * -1.0f;
    float targetArmLength = m_SmoothedDesiredDistance;
    bool occluded = false;

    if (sphereCast && m_SmoothedDesiredDistance > kMinEpsilon)
    {
        const CameraCollisionHit armHit =
            sphereCast(shoulderPivot, armDirection, m_SmoothedDesiredDistance, m_Config.ProbeRadius);
        if (armHit.Hit && std::isfinite(armHit.Distance))
        {
            const float rawClearance = std::max(0.0f, armHit.Distance - m_Config.WallPadding);
            targetArmLength = std::min(m_SmoothedDesiredDistance, rawClearance);
            occluded = targetArmLength < m_SmoothedDesiredDistance - kMinEpsilon;
        }
    }

    // Pull in fast when obstructed; spring out smoothly when sightline clears.
    const float speed = (targetArmLength < m_CurrentArmLength)
                            ? m_Config.CollisionPullInSpeed
                            : m_Config.CollisionRecoverSpeed;
    const float armAlpha = ExponentialSmoothingFactor(speed, safeDt);
    m_CurrentArmLength = Math::Lerp(m_CurrentArmLength, targetArmLength, armAlpha);
    m_CurrentArmLength = std::clamp(m_CurrentArmLength, 0.0f, m_Config.MaxDistance);

    m_Output.PivotWorld = shoulderPivot;
    m_Output.EffectiveDistance = m_CurrentArmLength;
    m_Output.DesiredDistance = m_SmoothedDesiredDistance;
    m_Output.IsOccluded = occluded;
    m_Output.Pose.Position = shoulderPivot + armDirection * m_CurrentArmLength;
    m_Output.Pose.Rotation = rotation;
    m_Output.Pose.FieldOfViewYRadians = m_Config.FieldOfViewYRadians;
    m_Output.Pose.NearClip = m_Config.NearClip;
    m_Output.Pose.FarClip = m_Config.FarClip;
    m_Output.Pose.IsOrthographic = false;
    m_Output.LookTargetWorld = shoulderPivot + forward * std::max(m_CurrentArmLength, 1.0f);

    return m_Output;
}

} // namespace GameEngine::Camera
