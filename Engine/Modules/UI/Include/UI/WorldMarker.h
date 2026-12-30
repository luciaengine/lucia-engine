#pragma once

#include "Mathematics/Matrix4x4.h"
#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"
#include "Types/Types.h"

namespace GameEngine::UI
{

enum class MarkerClampShape : uint8
{
    Rectangle = 0,
    Ellipse,
};

struct WorldMarkerResult;

struct WorldMarkerConfig
{
    MarkerClampShape ClampShape = MarkerClampShape::Rectangle;
    float32 ViewportWidth = 1280.0f;
    float32 ViewportHeight = 720.0f;
    float32 SafeMarginLeft = 32.0f;
    float32 SafeMarginRight = 32.0f;
    float32 SafeMarginTop = 32.0f;
    float32 SafeMarginBottom = 32.0f;
    float32 FadeStartDistance = 50.0f;
    float32 FadeEndDistance = 120.0f;

    WorldMarkerResult Project(const Mathematics::Vector3& worldPos,
                              const Mathematics::Vector3& cameraPos,
                              const Mathematics::Matrix4x4& viewProj) const;
};

struct WorldMarkerResult
{
    Mathematics::Vector2 ScreenPosition{};
    float32 ArrowAngleRadians = 0.0f; // 0 = +X (right), pi/2 = +Y (down in UI space)
    float32 DistanceMeters = 0.0f;
    float32 Opacity = 1.0f;
    bool OffScreen = false;
    bool BehindCamera = false;
    bool Visible = true;
};

/// Projects a world-space point into UI screen space, clamping off-screen markers to a safe rectangle or ellipse.
WorldMarkerResult ProjectWorldMarker(const Mathematics::Vector3& worldPos,
                                     const Mathematics::Vector3& cameraPos,
                                     const Mathematics::Matrix4x4& viewProj,
                                     const WorldMarkerConfig& config);

} // namespace GameEngine::UI
