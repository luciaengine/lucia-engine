#pragma once

#include "Core/EngineAPI.h"
#include "Engine/Camera/VirtualCameraRig.h"
#include "Mathematics/Vector3.h"

#include <functional>

namespace GameEngine::Camera
{

struct CameraCollisionHit
{
    bool Hit = false;
    float Distance = 0.0f;
    Mathematics::Vector3 Point{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 Normal{0.0f, 1.0f, 0.0f};
};

using SphereCastCallback = std::function<CameraCollisionHit(
    const Mathematics::Vector3& origin,
    const Mathematics::Vector3& direction,
    float maxDistance,
    float radius)>;

struct ThirdPersonCameraConfig
{
    float DefaultDistance = 4.5f;
    float MinDistance = 0.75f;
    float MaxDistance = 12.0f;
    float MinPitchRadians = -1.22173048f;
    float MaxPitchRadians = 1.30899694f;
    Mathematics::Vector3 PivotOffset{0.0f, 1.6f, 0.0f};
    Mathematics::Vector3 ShoulderOffset{0.65f, 0.15f, 0.0f};
    float ProbeRadius = 0.25f;
    float WallPadding = 0.1f;
    float CollisionPullInSpeed = 30.0f;
    float CollisionRecoverSpeed = 4.0f;
    float FollowDamping = 14.0f;
    float RotationDamping = 0.0f;
    float DistanceDamping = 10.0f;
    float FieldOfViewYRadians = 1.04719755f;
    float NearClip = 0.1f;
    float FarClip = 1000.0f;
};

struct ThirdPersonCameraOutput
{
    CameraPose Pose{};
    Mathematics::Vector3 PivotWorld{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 LookTargetWorld{0.0f, 0.0f, 0.0f};
    float EffectiveDistance = 0.0f;
    float DesiredDistance = 0.0f;
    bool IsOccluded = false;
};

/// Spring-arm third-person orbit camera with pitch/yaw clamping, over-shoulder offset, and sphere-cast occlusion handling.
/// Positive yaw turns toward +X around +Y; positive pitch tilts the look direction upward toward +Y.
class ThirdPersonCamera
{
  public:
    GE_API explicit ThirdPersonCamera(const ThirdPersonCameraConfig& config = {});

    GE_API void SetConfig(const ThirdPersonCameraConfig& config);
    GE_API const ThirdPersonCameraConfig& GetConfig() const { return m_Config; }

    GE_API void Reset(const Mathematics::Vector3& targetPosition,
                      float yawRadians = 0.0f,
                      float pitchRadians = 0.0f);

    GE_API void ApplyLookInput(float deltaYawRadians, float deltaPitchRadians);
    GE_API void SetOrbitAngles(float yawRadians, float pitchRadians);
    GE_API void SetDesiredDistance(float distance);
    GE_API void AddZoomInput(float deltaDistance);

    /// Advances the follow pivot, orbit smoothing, and spring-arm collision state.
    GE_API const ThirdPersonCameraOutput& Update(float deltaSeconds,
                                                 const Mathematics::Vector3& targetPosition,
                                                 const SphereCastCallback& sphereCast = nullptr);

    GE_API const ThirdPersonCameraOutput& GetOutput() const { return m_Output; }
    GE_API float GetYawRadians() const { return m_CurrentYawRadians; }
    GE_API float GetPitchRadians() const { return m_CurrentPitchRadians; }
    GE_API float GetTargetYawRadians() const { return m_TargetYawRadians; }
    GE_API float GetTargetPitchRadians() const { return m_TargetPitchRadians; }
    GE_API float GetDesiredDistance() const { return m_TargetDistance; }
    GE_API float GetCurrentArmLength() const { return m_CurrentArmLength; }

  private:
    ThirdPersonCameraConfig m_Config{};
    Mathematics::Vector3 m_SmoothedPivot{0.0f, 0.0f, 0.0f};
    float m_TargetYawRadians = 0.0f;
    float m_TargetPitchRadians = 0.0f;
    float m_CurrentYawRadians = 0.0f;
    float m_CurrentPitchRadians = 0.0f;
    float m_TargetDistance = 4.5f;
    float m_SmoothedDesiredDistance = 4.5f;
    float m_CurrentArmLength = 4.5f;
    bool m_HasInitialized = false;
    ThirdPersonCameraOutput m_Output{};
};

} // namespace GameEngine::Camera
