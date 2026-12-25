#pragma once

#include "Core/EngineAPI.h"
#include "Mathematics/Matrix4x4.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace GameEngine::Camera
{

using VirtualCameraId = uint32_t;
inline constexpr VirtualCameraId kInvalidVirtualCameraId = 0u;

enum class CameraBlendCurve : uint8_t
{
    Cut = 0,
    Linear,
    SmoothStep,
    EaseInCubic,
    EaseOutCubic,
    EaseInOutCubic,
    Exponential
};

struct CameraPose
{
    Mathematics::Vector3 Position{0.0f, 0.0f, 0.0f};
    Mathematics::Quaternion Rotation = Mathematics::Quaternion::Identity();
    float FieldOfViewYRadians = 1.04719755f;
    float NearClip = 0.1f;
    float FarClip = 1000.0f;
    float OrthographicHalfHeight = 5.0f;
    bool IsOrthographic = false;
};

struct CameraBlendSettings
{
    CameraBlendCurve Curve = CameraBlendCurve::SmoothStep;
    float DurationSeconds = 0.5f;
    float ExponentialSharpness = 6.0f;
};

struct VirtualCamera
{
    VirtualCameraId Id = kInvalidVirtualCameraId;
    int32_t Priority = 0;
    bool Enabled = true;
    float Weight = 1.0f;
    CameraPose Pose{};
    CameraBlendSettings BlendIn{};
    uint64_t ActivationOrder = 0u;
};

struct VirtualCameraTransitionRule
{
    VirtualCameraId FromId = kInvalidVirtualCameraId;
    VirtualCameraId ToId = kInvalidVirtualCameraId;
    CameraBlendSettings Blend{};
};

/// Evaluates a normalized blend curve in [0, 1].
GE_API float EvaluateBlendCurve(CameraBlendCurve curve, float normalizedTime, float exponentialSharpness = 6.0f);

/// Blends two camera poses using linear interpolation for scalars/position and shortest-path slerp for rotation.
GE_API CameraPose BlendCameraPoses(const CameraPose& fromPose, const CameraPose& toPose, float weight);

/// Builds a left-handed orthonormal quaternion whose +Z axis aligns with @p forward and +Y leans toward @p upHint.
GE_API Mathematics::Quaternion BuildCameraRotation(const Mathematics::Vector3& forward,
                                                   const Mathematics::Vector3& upHint = Mathematics::Vector3{0.0f, 1.0f, 0.0f});

/// Builds a left-handed view matrix matching the engine's camera convention.
GE_API Mathematics::Matrix4x4 BuildViewMatrix(const CameraPose& pose);

/// Builds a reverse-Z projection matrix matching the engine's camera convention.
GE_API Mathematics::Matrix4x4 BuildProjectionMatrix(const CameraPose& pose, float aspectRatio);

/// Priority-based virtual camera stack with smooth blend transitions and zero steady-state allocations.
class VirtualCameraRig
{
  public:
    GE_API explicit VirtualCameraRig(size_t initialCameraCapacity = 32u, size_t initialRuleCapacity = 16u);

    /// Pre-allocates internal storage so runtime updates and registrations stay allocation-free.
    GE_API void Reserve(size_t cameraCapacity, size_t ruleCapacity = 16u);

    /// Inserts or updates a virtual camera entry. Returns false if @p camera has kInvalidVirtualCameraId.
    GE_API bool RegisterOrUpdateCamera(const VirtualCamera& camera);

    /// Removes a virtual camera by id. Returns true if an entry was removed.
    GE_API bool RemoveCamera(VirtualCameraId id);

    /// Removes all cameras, transition rules, and override state.
    GE_API void Clear();

    GE_API bool SetCameraPriority(VirtualCameraId id, int32_t priority);
    GE_API bool SetCameraEnabled(VirtualCameraId id, bool enabled);
    GE_API bool SetCameraPose(VirtualCameraId id, const CameraPose& pose);
    GE_API bool SetCameraBlendIn(VirtualCameraId id, const CameraBlendSettings& blendIn);
    GE_API bool SetCameraWeight(VirtualCameraId id, float weight);

    /// Forces a specific camera active regardless of priority while enabled.
    GE_API void SetActiveOverride(VirtualCameraId id);
    GE_API void ClearActiveOverride();

    /// Registers an explicit transition rule for (fromId -> toId). Either id may be kInvalidVirtualCameraId as a wildcard.
    GE_API void SetTransitionRule(const VirtualCameraTransitionRule& rule);
    GE_API void ClearTransitionRules();

    /// Advances the active transition and returns the blended camera pose. Allocates no heap memory.
    GE_API const CameraPose& Update(float deltaSeconds);

    /// Immediately completes any active transition and snaps to the highest-priority enabled camera.
    GE_API void SnapToActive();

    GE_API const VirtualCamera* FindCamera(VirtualCameraId id) const;
    GE_API size_t GetCameraCount() const { return m_Cameras.size(); }
    GE_API VirtualCameraId GetActiveCameraId() const { return m_ActiveCameraId; }
    GE_API VirtualCameraId GetPreviousCameraId() const { return m_PreviousCameraId; }
    GE_API const CameraPose& GetCurrentPose() const { return m_CurrentPose; }
    GE_API bool IsBlending() const { return m_IsBlending; }
    GE_API float GetBlendProgress() const { return m_BlendProgress; }

  private:
    const VirtualCamera* SelectWinningCamera() const;
    CameraBlendSettings ResolveTransitionSettings(VirtualCameraId fromId, const VirtualCamera& toCamera) const;

    std::vector<VirtualCamera> m_Cameras;
    std::vector<VirtualCameraTransitionRule> m_TransitionRules;
    uint64_t m_NextActivationOrder = 1u;

    VirtualCameraId m_ActiveOverrideId = kInvalidVirtualCameraId;
    VirtualCameraId m_ActiveCameraId = kInvalidVirtualCameraId;
    VirtualCameraId m_PreviousCameraId = kInvalidVirtualCameraId;

    CameraPose m_BlendStartPose{};
    CameraPose m_CurrentPose{};
    CameraBlendSettings m_ActiveBlend{};
    float m_BlendElapsedSeconds = 0.0f;
    float m_BlendProgress = 1.0f;
    bool m_IsBlending = false;
    bool m_HasInitializedPose = false;
};

} // namespace GameEngine::Camera
