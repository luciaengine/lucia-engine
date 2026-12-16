#pragma once

#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"
#include "Types/Types.h"

namespace GameEngine
{
namespace UI
{

struct WorldUIPanelDimensions
{
    uint32 PixelWidth = 1;
    uint32 PixelHeight = 1;
};

struct WorldUIPanelDesc
{
    Mathematics::Vector3 Position{0.0f, 0.0f, 0.0f};
    Mathematics::Quaternion Rotation = Mathematics::Quaternion::Identity();
    float32 WidthMeters = 1.6f;
    float32 HeightMeters = 0.9f;
    float32 PixelsPerMeter = 600.0f;
    bool DoubleSided = true;
};

struct WorldUIRaycastHit
{
    bool Hit = false;
    bool BackFacing = false;
    float32 Distance = 0.0f;
    Mathematics::Vector3 WorldHitPoint{0.0f, 0.0f, 0.0f};
    // Normalized [0, 1]^2 UV coordinates: u = 0..1 left-to-right (+X), v = 0..1 top-to-bottom (-Y).
    Mathematics::Vector2 UV{0.0f, 0.0f};
    float32 PixelX = 0.0f;
    float32 PixelY = 0.0f;
};

/// Computes clamped render-target pixel dimensions for a world-space UI quad.
WorldUIPanelDimensions ComputeWorldUIPanelDimensions(float32 widthMeters,
                                                     float32 heightMeters,
                                                     float32 pixelsPerMeter);

/// Raycasts a world-space ray against an oriented XY quad centered at panel.Position (front normal = local -Z).
WorldUIRaycastHit RaycastWorldUIPanel(const Mathematics::Vector3& rayOrigin,
                                      const Mathematics::Vector3& rayDir,
                                      const WorldUIPanelDesc& panel);

} // namespace UI
} // namespace GameEngine
