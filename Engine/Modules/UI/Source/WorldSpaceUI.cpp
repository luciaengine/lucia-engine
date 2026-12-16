#include "UI/WorldSpaceUI.h"

#include <algorithm>
#include <cmath>

namespace GameEngine
{
namespace UI
{

WorldUIPanelDimensions ComputeWorldUIPanelDimensions(float32 widthMeters,
                                                     float32 heightMeters,
                                                     float32 pixelsPerMeter)
{
    const float32 safeW = std::max(widthMeters, 0.01f);
    const float32 safeH = std::max(heightMeters, 0.01f);
    const float32 safePpm = std::max(pixelsPerMeter, 1.0f);

    const uint32 pxW = static_cast<uint32>(std::clamp(std::lround(safeW * safePpm), 1l, 4096l));
    const uint32 pxH = static_cast<uint32>(std::clamp(std::lround(safeH * safePpm), 1l, 4096l));
    return WorldUIPanelDimensions{pxW, pxH};
}

WorldUIRaycastHit RaycastWorldUIPanel(const Mathematics::Vector3& rayOrigin,
                                      const Mathematics::Vector3& rayDir,
                                      const WorldUIPanelDesc& panel)
{
    WorldUIRaycastHit result{};
    const float32 dirLen = rayDir.Length();
    if (dirLen <= 1.0e-6f || panel.WidthMeters <= 0.0f || panel.HeightMeters <= 0.0f)
    {
        return result;
    }

    const Mathematics::Vector3 dir = rayDir * (1.0f / dirLen);
    // In Lucia LH (+Z forward), a camera looking along +Z faces the panel's front normal (-Z).
    const Mathematics::Vector3 frontNormal = panel.Rotation.Rotate(Mathematics::Vector3(0.0f, 0.0f, -1.0f)).Normalize();
    const Mathematics::Vector3 rightAxis = panel.Rotation.Rotate(Mathematics::Vector3(1.0f, 0.0f, 0.0f)).Normalize();
    const Mathematics::Vector3 upAxis = panel.Rotation.Rotate(Mathematics::Vector3(0.0f, 1.0f, 0.0f)).Normalize();

    const float32 denom = Mathematics::Vector3::Dot(dir, frontNormal);
    if (std::abs(denom) < 1.0e-6f)
    {
        return result;
    }

    // Ray moving along the front normal hits the back face.
    const bool backFacing = (denom > 0.0f);
    if (backFacing && !panel.DoubleSided)
    {
        return result;
    }

    const float32 t = Mathematics::Vector3::Dot(panel.Position - rayOrigin, frontNormal) / denom;
    if (t < 0.0f)
    {
        return result;
    }

    const Mathematics::Vector3 hitPoint = rayOrigin + dir * t;
    const Mathematics::Vector3 offset = hitPoint - panel.Position;
    const float32 localX = Mathematics::Vector3::Dot(offset, rightAxis);
    const float32 localY = Mathematics::Vector3::Dot(offset, upAxis);

    const float32 halfW = 0.5f * panel.WidthMeters;
    const float32 halfH = 0.5f * panel.HeightMeters;
    if (localX < -halfW || localX > halfW || localY < -halfH || localY > halfH)
    {
        return result;
    }

    const float32 u = (localX + halfW) / panel.WidthMeters;
    // UI coordinates have y=0 at top (+halfH) and y=1 at bottom (-halfH).
    const float32 v = (halfH - localY) / panel.HeightMeters;
    const WorldUIPanelDimensions dims = ComputeWorldUIPanelDimensions(
        panel.WidthMeters, panel.HeightMeters, panel.PixelsPerMeter);

    result.Hit = true;
    result.BackFacing = backFacing;
    result.Distance = t;
    result.WorldHitPoint = hitPoint;
    result.UV = Mathematics::Vector2(u, v);
    result.PixelX = u * static_cast<float32>(dims.PixelWidth);
    result.PixelY = v * static_cast<float32>(dims.PixelHeight);
    return result;
}

} // namespace UI
} // namespace GameEngine
