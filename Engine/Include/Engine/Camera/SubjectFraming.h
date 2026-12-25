#pragma once

#include "Core/EngineAPI.h"
#include "Engine/Camera/VirtualCameraRig.h"
#include "Mathematics/Geometry.h"
#include "Mathematics/Matrix4x4.h"
#include "Mathematics/Vector3.h"

#include <cstddef>
#include <cstdint>
#include <span>

namespace GameEngine::Camera
{

enum class SubjectFramingProjection : uint8_t
{
    Perspective = 0,
    Orthographic
};

/// Normalized device coordinate safe window in [-1, 1] for X and Y.
struct SubjectFramingSafeWindow
{
    float MinX = -0.85f;
    float MaxX = 0.85f;
    float MinY = -0.85f;
    float MaxY = 0.85f;
};

struct SubjectFramingConfig
{
    SubjectFramingProjection Projection = SubjectFramingProjection::Perspective;
    Mathematics::Vector3 ViewDirection{0.0f, 0.0f, 1.0f};
    Mathematics::Vector3 UpHint{0.0f, 1.0f, 0.0f};
    float AspectRatio = 16.0f / 9.0f;
    float FieldOfViewYRadians = 1.04719755f;
    SubjectFramingSafeWindow SafeWindow{};
    float PaddingRatio = 0.05f;
    float NearMargin = 0.1f;
    float FarMargin = 1.0f;
    float MinNearClip = 0.05f;
    float MinDistance = 0.25f;
};

struct SubjectFramingVerification
{
    bool AllSamplesInsideSafeWindow = false;
    size_t SampleCount = 0u;
    size_t FailingSampleCount = 0u;
    size_t FirstFailingSampleIndex = 0u;
    float MinObservedNdcX = 0.0f;
    float MaxObservedNdcX = 0.0f;
    float MinObservedNdcY = 0.0f;
    float MaxObservedNdcY = 0.0f;
    float MinObservedViewZ = 0.0f;
    float MaxObservedViewZ = 0.0f;
    /// Minimum distance from any projected corner to its safe-window border; >= 0 means strictly inside.
    float WorstClearanceMargin = 0.0f;
};

struct SubjectFramingResult
{
    bool Success = false;
    CameraPose Pose{};
    Mathematics::Vector3 FocusCenter{0.0f, 0.0f, 0.0f};
    float CameraDistance = 0.0f;
    float OrthographicHalfWidth = 0.0f;
    float OrthographicHalfHeight = 0.0f;
    Mathematics::Matrix4x4 ViewMatrix = Mathematics::Matrix4x4::Identity();
    Mathematics::Matrix4x4 ProjectionMatrix = Mathematics::Matrix4x4::Identity();
    SubjectFramingVerification Verification{};
};

/// Verifies that every corner of every non-empty sample box projects inside @p config's safe window and clip range.
GE_API SubjectFramingVerification VerifySubjectFraming(std::span<const Mathematics::AABB> samples,
                                                       const SubjectFramingResult& framing,
                                                       const SubjectFramingConfig& config);

/// Analytically solves a static perspective or orthographic camera that frames every bounding box sample
/// across frames inside the configured safe window, then verifies safe-window NDC clearance on every sample.
GE_API SubjectFramingResult SolveSubjectFraming(std::span<const Mathematics::AABB> samples,
                                                const SubjectFramingConfig& config = {});

} // namespace GameEngine::Camera
