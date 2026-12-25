#include "Engine/Camera/FollowCamera2D.h"

#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Camera
{

namespace
{

constexpr float kMinEpsilon = 1e-4f;

float ExponentialSmoothingFactor(float damping, float deltaSeconds)
{
    if (damping <= 0.0f || deltaSeconds <= 0.0f)
        return 1.0f;
    return 1.0f - std::exp(-damping * deltaSeconds);
}

float ComputeLookAheadAxis(float velocity, float maxDistance, float threshold, float referenceSpeed)
{
    const float speed = std::abs(velocity);
    if (speed <= threshold || maxDistance <= 0.0f)
        return 0.0f;

    const float span = std::max(referenceSpeed - threshold, kMinEpsilon);
    const float ratio = Math::Clamp01((speed - threshold) / span);
    const float sign = (velocity >= 0.0f) ? 1.0f : -1.0f;
    return sign * ratio * maxDistance;
}

} // namespace

FollowCamera2D::FollowCamera2D(const FollowCamera2DConfig& config)
{
    SetConfig(config);
}

void FollowCamera2D::SetConfig(const FollowCamera2DConfig& config)
{
    m_Config = config;
    m_Config.DeadZoneLeft = std::max(m_Config.DeadZoneLeft, 0.0f);
    m_Config.DeadZoneRight = std::max(m_Config.DeadZoneRight, 0.0f);
    m_Config.DeadZoneBottom = std::max(m_Config.DeadZoneBottom, 0.0f);
    m_Config.DeadZoneTop = std::max(m_Config.DeadZoneTop, 0.0f);
    m_Config.LookAheadDistance.x = std::max(m_Config.LookAheadDistance.x, 0.0f);
    m_Config.LookAheadDistance.y = std::max(m_Config.LookAheadDistance.y, 0.0f);
    m_Config.LookAheadSpeedThreshold = std::max(m_Config.LookAheadSpeedThreshold, 0.0f);
    m_Config.LookAheadReferenceSpeed =
        std::max(m_Config.LookAheadReferenceSpeed, m_Config.LookAheadSpeedThreshold + kMinEpsilon);
    m_Config.ViewportHalfExtents.x = std::max(m_Config.ViewportHalfExtents.x, 0.0f);
    m_Config.ViewportHalfExtents.y = std::max(m_Config.ViewportHalfExtents.y, 0.0f);
}

void FollowCamera2D::SetViewportHalfExtents(const Mathematics::Vector2& halfExtents)
{
    m_Config.ViewportHalfExtents.x = std::max(halfExtents.x, 0.0f);
    m_Config.ViewportHalfExtents.y = std::max(halfExtents.y, 0.0f);
    m_Position = ClampToLevelBounds(m_Position);
}

void FollowCamera2D::SetLevelBounds(const Mathematics::Rect& bounds, bool enabled)
{
    m_Config.LevelBounds = bounds;
    m_Config.ClampToBounds = enabled;
    if (m_HasInitialized)
        m_Position = ClampToLevelBounds(m_Position);
}

void FollowCamera2D::ClearLevelBounds()
{
    m_Config.ClampToBounds = false;
}

void FollowCamera2D::Reset(const Mathematics::Vector2& targetPosition)
{
    m_AnchorPosition = targetPosition + m_Config.BaseOffset;
    m_CurrentLookAhead = Mathematics::Vector2{0.0f, 0.0f};
    m_Position = ClampToLevelBounds(m_AnchorPosition);
    m_HasInitialized = true;
}

Mathematics::Vector2 FollowCamera2D::ClampToLevelBounds(const Mathematics::Vector2& position) const
{
    if (!m_Config.ClampToBounds || m_Config.LevelBounds.IsEmpty())
        return position;

    const float minX = m_Config.LevelBounds.X;
    const float maxX = m_Config.LevelBounds.Right();
    const float minY = m_Config.LevelBounds.Y;
    const float maxY = m_Config.LevelBounds.Bottom();

    const float halfW = m_Config.ViewportHalfExtents.x;
    const float halfH = m_Config.ViewportHalfExtents.y;

    Mathematics::Vector2 clamped = position;

    // If the level is smaller than the viewport along an axis, center the camera on that axis.
    if (maxX - minX <= 2.0f * halfW)
        clamped.x = (minX + maxX) * 0.5f;
    else
        clamped.x = std::clamp(clamped.x, minX + halfW, maxX - halfW);

    if (maxY - minY <= 2.0f * halfH)
        clamped.y = (minY + maxY) * 0.5f;
    else
        clamped.y = std::clamp(clamped.y, minY + halfH, maxY - halfH);

    return clamped;
}

Mathematics::Vector2 FollowCamera2D::Update(float deltaSeconds,
                                            const Mathematics::Vector2& targetPosition,
                                            const Mathematics::Vector2& targetVelocity)
{
    if (!m_HasInitialized)
        Reset(targetPosition);

    const float safeDt = (std::isfinite(deltaSeconds) && deltaSeconds > 0.0f) ? deltaSeconds : 0.0f;
    const Mathematics::Vector2 anchorTarget = targetPosition + m_Config.BaseOffset;

    // Asymmetric dead zone: the anchor only chases when the target exits its left/right/bottom/top margins.
    Mathematics::Vector2 desiredAnchor = m_AnchorPosition;
    if (anchorTarget.x < m_AnchorPosition.x - m_Config.DeadZoneLeft)
        desiredAnchor.x = anchorTarget.x + m_Config.DeadZoneLeft;
    else if (anchorTarget.x > m_AnchorPosition.x + m_Config.DeadZoneRight)
        desiredAnchor.x = anchorTarget.x - m_Config.DeadZoneRight;

    if (anchorTarget.y < m_AnchorPosition.y - m_Config.DeadZoneBottom)
        desiredAnchor.y = anchorTarget.y + m_Config.DeadZoneBottom;
    else if (anchorTarget.y > m_AnchorPosition.y + m_Config.DeadZoneTop)
        desiredAnchor.y = anchorTarget.y - m_Config.DeadZoneTop;

    const float alphaX = ExponentialSmoothingFactor(m_Config.HorizontalDamping, safeDt);
    const float verticalRate = (targetVelocity.y < -m_Config.FallSpeedThreshold)
                                   ? m_Config.VerticalFallingDamping
                                   : m_Config.VerticalDamping;
    const float alphaY = ExponentialSmoothingFactor(verticalRate, safeDt);

    m_AnchorPosition.x = Math::Lerp(m_AnchorPosition.x, desiredAnchor.x, alphaX);
    m_AnchorPosition.y = Math::Lerp(m_AnchorPosition.y, desiredAnchor.y, alphaY);

    const Mathematics::Vector2 desiredLookAhead{
        ComputeLookAheadAxis(targetVelocity.x,
                             m_Config.LookAheadDistance.x,
                             m_Config.LookAheadSpeedThreshold,
                             m_Config.LookAheadReferenceSpeed),
        ComputeLookAheadAxis(targetVelocity.y,
                             m_Config.LookAheadDistance.y,
                             m_Config.LookAheadSpeedThreshold,
                             m_Config.LookAheadReferenceSpeed)};

    const float lookAheadAlpha = ExponentialSmoothingFactor(m_Config.LookAheadSmoothing, safeDt);
    m_CurrentLookAhead.x = Math::Lerp(m_CurrentLookAhead.x, desiredLookAhead.x, lookAheadAlpha);
    m_CurrentLookAhead.y = Math::Lerp(m_CurrentLookAhead.y, desiredLookAhead.y, lookAheadAlpha);

    m_Position = ClampToLevelBounds(m_AnchorPosition + m_CurrentLookAhead);
    return m_Position;
}

CameraPose FollowCamera2D::BuildCameraPose(float cameraZ) const
{
    CameraPose pose{};
    pose.Position = Mathematics::Vector3{m_Position.x, m_Position.y, cameraZ};
    pose.Rotation = Mathematics::Quaternion::Identity();
    pose.IsOrthographic = true;
    pose.OrthographicHalfHeight = std::max(m_Config.ViewportHalfExtents.y, kMinEpsilon);
    pose.NearClip = m_Config.NearClip;
    pose.FarClip = m_Config.FarClip;
    return pose;
}

} // namespace GameEngine::Camera
