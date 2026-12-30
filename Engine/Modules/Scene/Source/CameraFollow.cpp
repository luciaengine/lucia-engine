#include "Scene/CameraFollow.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Scene
{
namespace
{

float32 SmoothDampScalar(float32 current, float32 target, float32& velocity, float32 smoothTime, float32 dt)
{
    const float32 st = std::max(0.0001f, smoothTime);
    const float32 omega = 2.0f / st;
    const float32 x = omega * dt;
    const float32 exp = 1.0f / (1.0f + x + 0.48f * x * x + 0.235f * x * x * x);
    const float32 change = current - target;
    const float32 temp = (velocity + omega * change) * dt;
    velocity = (velocity - omega * temp) * exp;
    return target + (change + temp) * exp;
}

} // namespace

void CameraFollow::Reset(const Mathematics::Vector3& position)
{
    m_CurrentPosition = position;
    m_Velocity = Mathematics::Vector3{};
    m_CurrentDistance = 0.0f;
    m_Initialized = true;
}

Mathematics::Vector3 CameraFollow::Update(const Mathematics::Vector3& targetPosition,
                                          const CameraFollowSettings& settings,
                                          float32 deltaSeconds,
                                          const ObstacleRayFn& obstacleRay)
{
    Mathematics::Vector3 desired = targetPosition + settings.Offset;
    if (!m_Initialized)
    {
        m_CurrentPosition = desired;
        m_CurrentDistance = settings.Offset.Length();
        m_Initialized = true;
        return m_CurrentPosition;
    }

    // Apply 2D dead zone around current position on X/Y axes.
    const float32 dx = desired.x - m_CurrentPosition.x;
    const float32 dy = desired.y - m_CurrentPosition.y;
    if (std::fabs(dx) <= settings.DeadZoneHalfExtents.x)
        desired.x = m_CurrentPosition.x;
    if (std::fabs(dy) <= settings.DeadZoneHalfExtents.y)
        desired.y = m_CurrentPosition.y;

    const float32 dt = std::max(0.0f, deltaSeconds);
    if (dt > 0.0f)
    {
        m_CurrentPosition.x = SmoothDampScalar(m_CurrentPosition.x, desired.x, m_Velocity.x, settings.SmoothTime, dt);
        m_CurrentPosition.y = SmoothDampScalar(m_CurrentPosition.y, desired.y, m_Velocity.y, settings.SmoothTime, dt);
        m_CurrentPosition.z = SmoothDampScalar(m_CurrentPosition.z, desired.z, m_Velocity.z, settings.SmoothTime, dt);
    }

    // Obstacle avoidance pulls in immediately on hit and eases back out when clear.
    const Mathematics::Vector3 toCam = m_CurrentPosition - targetPosition;
    const float32 fullDist = toCam.Length();
    if (settings.EnableObstacleAvoidance && obstacleRay && fullDist > 1e-4f)
    {
        const Mathematics::Vector3 dir = toCam * (1.0f / fullDist);
        const float32 hitDist = obstacleRay(targetPosition, dir, fullDist);
        const float32 targetDist = (hitDist >= 0.0f)
                                       ? std::max(0.1f, hitDist - settings.ObstaclePullInPadding)
                                       : fullDist;
        if (targetDist < m_CurrentDistance || m_CurrentDistance <= 0.0f)
            m_CurrentDistance = targetDist;
        else
            m_CurrentDistance = std::min(targetDist, m_CurrentDistance + settings.ObstacleEaseOutSpeed * dt);
        m_CurrentPosition = targetPosition + dir * m_CurrentDistance;
    }
    else
    {
        m_CurrentDistance = fullDist;
    }

    if (settings.EnableBounds)
    {
        m_CurrentPosition.x = std::clamp(m_CurrentPosition.x, settings.BoundsMin.x, settings.BoundsMax.x);
        m_CurrentPosition.y = std::clamp(m_CurrentPosition.y, settings.BoundsMin.y, settings.BoundsMax.y);
        m_CurrentPosition.z = std::clamp(m_CurrentPosition.z, settings.BoundsMin.z, settings.BoundsMax.z);
    }

    return m_CurrentPosition;
}

} // namespace GameEngine::Scene
