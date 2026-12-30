#pragma once

#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"
#include "Types/Types.h"

#include <functional>

namespace GameEngine::Scene
{

struct CameraFollowSettings
{
    Mathematics::Vector3 Offset{0.0f, 3.0f, -8.0f}; // LH +Z forward: default sits behind target
    float32 SmoothTime = 0.2f;
    Mathematics::Vector2 DeadZoneHalfExtents{};
    bool EnableBounds = false;
    Mathematics::Vector3 BoundsMin{-1000.0f, -1000.0f, -1000.0f};
    Mathematics::Vector3 BoundsMax{1000.0f, 1000.0f, 1000.0f};
    bool EnableObstacleAvoidance = true;
    float32 ObstaclePullInPadding = 0.35f;
    float32 ObstacleEaseOutSpeed = 8.0f;
};

/// SmoothDamp camera follower with 2D dead zone, world bounds clamping, and raycast obstacle pull-in.
class CameraFollow
{
  public:
    /// Returns hit distance along ray `[origin -> origin + dir * maxDist]`, or `< 0` when unobstructed.
    using ObstacleRayFn = std::function<float32(const Mathematics::Vector3& origin,
                                                const Mathematics::Vector3& dir,
                                                float32 maxDist)>;

    void Reset(const Mathematics::Vector3& position);
    Mathematics::Vector3 Update(const Mathematics::Vector3& targetPosition,
                                const CameraFollowSettings& settings,
                                float32 deltaSeconds,
                                const ObstacleRayFn& obstacleRay = nullptr);

    const Mathematics::Vector3& Position() const { return m_CurrentPosition; }
    float32 CurrentDistance() const { return m_CurrentDistance; }

  private:
    Mathematics::Vector3 m_CurrentPosition{};
    Mathematics::Vector3 m_Velocity{};
    float32 m_CurrentDistance = 0.0f;
    bool m_Initialized = false;
};

} // namespace GameEngine::Scene
