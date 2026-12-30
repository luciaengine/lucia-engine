// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT
// Pixel-perfect snapping rule ported from spryte (MIT) and Arakuma-Studio/JasperEngine.

#pragma once

#include "Mathematics/Matrix4x4.h"
#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/Vector4.h"
#include "Types/Types.h"

#include <cmath>

namespace GameEngine::Sprite2D::PixelArt
{

/// Bias (2^-7 pixel) moving half-pixel lattice away from CPU/GPU rounding differences.
inline constexpr float32 kSnapBias = 0.0078125f;

/// Rounds `p` to the nearest base-pixel coordinate with consistent half-pixel tie bias.
inline float32 SnapPixel(float32 p)
{
    return std::floor(p + 0.5f + kSnapBias);
}

struct SnapGrid
{
    float32 Width = 0.0f;
    float32 Height = 0.0f;
    float32 FlipY = 1.0f; // -1 for Y-flipped viewport/projection (Vulkan negative viewport height)
    float32 OffsetX = 0.0f;
    float32 OffsetY = 0.0f;

    bool IsValid() const { return Width > 0.0f && Height > 0.0f; }
};

struct SnapTerms
{
    float32 HalfWidth = 0.0f;
    float32 HalfHeight = 0.0f;
    float32 CenterX = 0.0f;
    float32 CenterY = 0.0f;
};

inline SnapTerms ComputeSnapTerms(const SnapGrid& grid)
{
    SnapTerms terms{};
    terms.HalfWidth = grid.Width * 0.5f;
    terms.HalfHeight = grid.Height * 0.5f;
    terms.CenterX = terms.HalfWidth - grid.OffsetX;
    terms.CenterY = terms.HalfHeight - grid.OffsetY;
    return terms;
}

Mathematics::Vector2 ClipToPixels(const Mathematics::Vector4& clip, const SnapGrid& grid);
Mathematics::Vector4 PixelsToClip(const Mathematics::Vector2& pixels, const Mathematics::Vector4& clip, const SnapGrid& grid);
Mathematics::Vector4 SnapClip(const Mathematics::Vector4& clip, const SnapGrid& grid);
Mathematics::Vector4 SnapCenterDelta(const Mathematics::Vector4& clipCenter, const SnapGrid& grid);
bool IsGridAligned(const Mathematics::Matrix4x4& mvp, const SnapGrid& grid);
void SnapInstanceAxisZeros(Mathematics::Matrix4x4& instance);
float32 SnapWorldCoord(float32 world, int32 pixelsPerUnit);
Mathematics::Vector3 SnapWorldPosition(const Mathematics::Vector3& world, int32 pixelsPerUnit);

} // namespace GameEngine::Sprite2D::PixelArt
