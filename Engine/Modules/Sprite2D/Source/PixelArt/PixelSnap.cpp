// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT
// Pixel-perfect snapping rule ported from spryte (MIT) and Arakuma-Studio/JasperEngine.

#include "Sprite2D/PixelArt/PixelSnap.h"

#include <cmath>

namespace GameEngine::Sprite2D::PixelArt
{

Mathematics::Vector2 ClipToPixels(const Mathematics::Vector4& clip, const SnapGrid& grid)
{
    const SnapTerms terms = ComputeSnapTerms(grid);
    const float32 ndcX = clip.x / clip.w;
    const float32 ndcY = (clip.y / clip.w) * grid.FlipY;
    return Mathematics::Vector2(ndcX * terms.HalfWidth + terms.CenterX, ndcY * terms.HalfHeight + terms.CenterY);
}

Mathematics::Vector4 PixelsToClip(const Mathematics::Vector2& pixels, const Mathematics::Vector4& clip, const SnapGrid& grid)
{
    const SnapTerms terms = ComputeSnapTerms(grid);
    const float32 ndcX = (pixels.x - terms.CenterX) / terms.HalfWidth;
    const float32 ndcY = ((pixels.y - terms.CenterY) / terms.HalfHeight) * grid.FlipY;
    return Mathematics::Vector4(ndcX * clip.w, ndcY * clip.w, clip.z, clip.w);
}

Mathematics::Vector4 SnapClip(const Mathematics::Vector4& clip, const SnapGrid& grid)
{
    const Mathematics::Vector2 p = ClipToPixels(clip, grid);
    return PixelsToClip(Mathematics::Vector2(SnapPixel(p.x), SnapPixel(p.y)), clip, grid);
}

Mathematics::Vector4 SnapCenterDelta(const Mathematics::Vector4& clipCenter, const SnapGrid& grid)
{
    const Mathematics::Vector2 p = ClipToPixels(clipCenter, grid);
    const Mathematics::Vector4 snapped = PixelsToClip(Mathematics::Vector2(SnapPixel(p.x), SnapPixel(p.y)), clipCenter, grid);
    return snapped - clipCenter;
}

bool IsGridAligned(const Mathematics::Matrix4x4& mvp, const SnapGrid& grid)
{
    const auto& m = mvp.GetGLM();
    if (m[0][3] != 0.0f || m[1][3] != 0.0f || m[3][3] == 0.0f)
        return false;
    const float32 sx = 0.5f * grid.Width / m[3][3];
    const float32 sy = 0.5f * grid.Height * grid.FlipY / m[3][3];
    const float32 a00 = std::fabs(m[0][0] * sx);
    const float32 a01 = std::fabs(m[1][0] * sx);
    const float32 a10 = std::fabs(m[0][1] * sy);
    const float32 a11 = std::fabs(m[1][1] * sy);
    const float32 diagonal = a00 + a11;
    const float32 cross = a01 + a10;
    constexpr float32 kTolerance = 1e-4f;
    if (diagonal > 0.0f && a00 > 0.0f && a11 > 0.0f && cross <= kTolerance * diagonal)
        return true;
    return cross > 0.0f && a01 > 0.0f && a10 > 0.0f && diagonal <= kTolerance * cross;
}

void SnapInstanceAxisZeros(Mathematics::Matrix4x4& instance)
{
    auto& m = instance.GetGLM();
    const float32 a00 = std::fabs(m[0][0]);
    const float32 a01 = std::fabs(m[1][0]);
    const float32 a10 = std::fabs(m[0][1]);
    const float32 a11 = std::fabs(m[1][1]);
    constexpr float32 kTolerance = 1e-6f;
    if (a00 > 0.0f && a11 > 0.0f && a01 + a10 <= kTolerance * (a00 + a11))
    {
        m[1][0] = 0.0f;
        m[0][1] = 0.0f;
    }
    else if (a01 > 0.0f && a10 > 0.0f && a00 + a11 <= kTolerance * (a01 + a10))
    {
        m[0][0] = 0.0f;
        m[1][1] = 0.0f;
    }
}

float32 SnapWorldCoord(float32 world, int32 pixelsPerUnit)
{
    const float32 ppu = static_cast<float32>(pixelsPerUnit > 0 ? pixelsPerUnit : 1);
    return SnapPixel(world * ppu) / ppu;
}

Mathematics::Vector3 SnapWorldPosition(const Mathematics::Vector3& world, int32 pixelsPerUnit)
{
    return Mathematics::Vector3(SnapWorldCoord(world.x, pixelsPerUnit), SnapWorldCoord(world.y, pixelsPerUnit), world.z);
}

} // namespace GameEngine::Sprite2D::PixelArt
