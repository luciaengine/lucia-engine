#pragma once

#include "Core/EngineAPI.h"
#include "Engine/Camera/VirtualCameraRig.h"
#include "Mathematics/Rect.h"
#include "Mathematics/Vector2.h"

namespace GameEngine::Camera
{

struct FollowCamera2DConfig
{
    // Asymmetric dead zone distances from the camera anchor.
    float DeadZoneLeft = 1.0f;
    float DeadZoneRight = 1.5f;
    float DeadZoneBottom = 0.75f;
    float DeadZoneTop = 1.75f;

    Mathematics::Vector2 BaseOffset{0.0f, 0.5f};

    // Velocity-based look-ahead parameters.
    Mathematics::Vector2 LookAheadDistance{2.5f, 0.75f};
    float LookAheadSpeedThreshold = 0.5f;
    float LookAheadReferenceSpeed = 6.0f;
    float LookAheadSmoothing = 6.0f;

    // Separate horizontal and vertical exponential damping rates (0 snaps immediately).
    float HorizontalDamping = 10.0f;
    float VerticalDamping = 5.0f;
    float VerticalFallingDamping = 12.0f;
    float FallSpeedThreshold = 4.0f;

    // World-space bounds clamping (Rect::X/Y = min corner, Width/Height = world size).
    bool ClampToBounds = false;
    Mathematics::Rect LevelBounds{};
    Mathematics::Vector2 ViewportHalfExtents{8.0f, 4.5f};

    float NearClip = 0.1f;
    float FarClip = 100.0f;
};

/// 2D side-scroller/platformer follow camera with asymmetric dead zone, velocity look-ahead,
/// independent horizontal/vertical damping, and level-bounds clamping.
class FollowCamera2D
{
  public:
    GE_API explicit FollowCamera2D(const FollowCamera2DConfig& config = {});

    GE_API void SetConfig(const FollowCamera2DConfig& config);
    GE_API const FollowCamera2DConfig& GetConfig() const { return m_Config; }

    GE_API void SetViewportHalfExtents(const Mathematics::Vector2& halfExtents);
    GE_API void SetLevelBounds(const Mathematics::Rect& bounds, bool enabled = true);
    GE_API void ClearLevelBounds();

    GE_API void Reset(const Mathematics::Vector2& targetPosition);

    /// Updates camera position from target position and velocity, returning the clamped camera center.
    GE_API Mathematics::Vector2 Update(float deltaSeconds,
                                       const Mathematics::Vector2& targetPosition,
                                       const Mathematics::Vector2& targetVelocity = Mathematics::Vector2{0.0f, 0.0f});

    /// Converts the current 2D state into an orthographic CameraPose looking along +Z.
    GE_API CameraPose BuildCameraPose(float cameraZ = -10.0f) const;

    GE_API const Mathematics::Vector2& GetPosition() const { return m_Position; }
    GE_API const Mathematics::Vector2& GetAnchorPosition() const { return m_AnchorPosition; }
    GE_API const Mathematics::Vector2& GetLookAheadOffset() const { return m_CurrentLookAhead; }

  private:
    Mathematics::Vector2 ClampToLevelBounds(const Mathematics::Vector2& position) const;

    FollowCamera2DConfig m_Config{};
    Mathematics::Vector2 m_AnchorPosition{0.0f, 0.0f};
    Mathematics::Vector2 m_CurrentLookAhead{0.0f, 0.0f};
    Mathematics::Vector2 m_Position{0.0f, 0.0f};
    bool m_HasInitialized = false;
};

} // namespace GameEngine::Camera
