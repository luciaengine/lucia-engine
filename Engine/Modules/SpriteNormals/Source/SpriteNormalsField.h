// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "SpriteNormals/SpriteNormals.h"

#include <cstdint>
#include <vector>

namespace GameEngine::SpriteNormals::Detail
{

enum class Border : uint8
{
    Zero = 0,
    Wrap,
    Clamp,
};

struct FloatGrid
{
    int32 Width = 0;
    int32 Height = 0;
    std::vector<float32> Data;

    bool Empty() const { return Width <= 0 || Height <= 0 || Data.empty(); }
    float32& At(int32 x, int32 y) { return Data[static_cast<size_t>(y) * static_cast<size_t>(Width) + static_cast<size_t>(x)]; }
    float32 At(int32 x, int32 y) const { return Data[static_cast<size_t>(y) * static_cast<size_t>(Width) + static_cast<size_t>(x)]; }
};

struct Oklab
{
    float32 L = 0.0f;
    float32 A = 0.0f;
    float32 B = 0.0f;
};

Border ToBorder(Edges edges);
int32 WrapCoord(int32 i, int32 n, Border border);

Oklab SrgbByteToOklab(uint8 r, uint8 g, uint8 b);
Oklab PackedRgbToOklab(uint32 rgb);
float32 OklabDistance(const Oklab& x, const Oklab& y);

/// Exact 2D Euclidean distance transform (Meijster algorithm) returning distance to nearest outside (0) pixel.
std::vector<float32> ComputeExactEdt(const std::vector<uint8>& inside, int32 width, int32 height, Border border);

/// Separable Gaussian blur with border mode Zero / Wrap / Clamp.
std::vector<float32> GaussianBlur(const std::vector<float32>& src,
                                  int32 width,
                                  int32 height,
                                  float32 sigma,
                                  Border border,
                                  const std::vector<uint8>* mask = nullptr);

/// Evaluates normalized Sobel slopes (gx, gy) on a scalar height field.
void ComputeSobel(const std::vector<float32>& heightField,
                  int32 width,
                  int32 height,
                  Border border,
                  std::vector<float32>& outGx,
                  std::vector<float32>& outGy);

/// Detects dark gap pixels inside `inside` mask using blurred Oklab lightness quantile thresholding.
/// Returns false (no gaps applied) if contrast between the gap quantile and lighter median is below kGapContrastMin.
bool DetectDarkGaps(const RgbaImage& color,
                    const std::vector<uint8>& inside,
                    float32 share,
                    float32 sigmaScale,
                    Border border,
                    std::vector<uint8>& outIsGap);

/// Solves -Laplacian(u) = 1 on `inside` with u = 0 outside using geometric multigrid-preconditioned CG.
bool SolveInflatePoisson(const std::vector<uint8>& inside,
                         int32 width,
                         int32 height,
                         Border border,
                         std::vector<float32>& outHeight,
                         int32 maxIterations = 80);

} // namespace GameEngine::SpriteNormals::Detail
