// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT
// Adapted from Hugo Duprez's spritefusion-sprite-normals (MIT) and Arakuma-Studio/JasperEngine.

#include "SpriteNormalsField.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace GameEngine::SpriteNormals::Detail
{
namespace
{

float32 SrgbToLinear(float32 c)
{
    return (c <= 0.04045f) ? (c / 12.92f) : std::pow((c + 0.055f) / 1.055f, 2.4f);
}

void EdtPass1D(const float32* f, int32 n, std::vector<float32>& d, std::vector<int32>& v, std::vector<float32>& z)
{
    int32 k = 0;
    v[0] = 0;
    z[0] = -std::numeric_limits<float32>::infinity();
    z[1] = std::numeric_limits<float32>::infinity();

    for (int32 q = 1; q < n; ++q)
    {
        float32 s = 0.0f;
        while (true)
        {
            const int32 r = v[static_cast<size_t>(k)];
            s = ((f[q] + static_cast<float32>(q * q)) - (f[r] + static_cast<float32>(r * r))) /
                static_cast<float32>(2 * q - 2 * r);
            if (s > z[static_cast<size_t>(k)] || k == 0)
                break;
            --k;
        }
        ++k;
        v[static_cast<size_t>(k)] = q;
        z[static_cast<size_t>(k)] = s;
        z[static_cast<size_t>(k + 1)] = std::numeric_limits<float32>::infinity();
    }

    k = 0;
    for (int32 q = 0; q < n; ++q)
    {
        while (z[static_cast<size_t>(k + 1)] < static_cast<float32>(q))
            ++k;
        const int32 r = v[static_cast<size_t>(k)];
        const float32 diff = static_cast<float32>(q - r);
        d[static_cast<size_t>(q)] = diff * diff + f[r];
    }
}

std::vector<float32> BuildGaussianKernel(float32 sigma)
{
    const int32 radius = std::max(1, static_cast<int32>(std::ceil(sigma * 3.0f)));
    std::vector<float32> kernel(static_cast<size_t>(radius * 2 + 1), 0.0f);
    const float32 invTwoSigmaSq = 1.0f / (2.0f * sigma * sigma);
    float32 sum = 0.0f;
    for (int32 i = -radius; i <= radius; ++i)
    {
        const float32 w = std::exp(-static_cast<float32>(i * i) * invTwoSigmaSq);
        kernel[static_cast<size_t>(i + radius)] = w;
        sum += w;
    }
    const float32 invSum = (sum > 0.0f) ? (1.0f / sum) : 1.0f;
    for (float32& w : kernel)
        w *= invSum;
    return kernel;
}

} // namespace

Border ToBorder(Edges edges)
{
    switch (edges)
    {
        case Edges::Transparent:
            return Border::Zero;
        case Edges::Wrap:
            return Border::Wrap;
        case Edges::Extend:
            return Border::Clamp;
    }
    return Border::Zero;
}

int32 WrapCoord(int32 i, int32 n, Border border)
{
    if (i >= 0 && i < n)
        return i;
    switch (border)
    {
        case Border::Zero:
            return -1;
        case Border::Wrap:
        {
            const int32 m = i % n;
            return (m < 0) ? (m + n) : m;
        }
        case Border::Clamp:
            return (i < 0) ? 0 : (n - 1);
    }
    return -1;
}

Oklab SrgbByteToOklab(uint8 r, uint8 g, uint8 b)
{
    const float32 lr = SrgbToLinear(static_cast<float32>(r) / 255.0f);
    const float32 lg = SrgbToLinear(static_cast<float32>(g) / 255.0f);
    const float32 lb = SrgbToLinear(static_cast<float32>(b) / 255.0f);

    const float32 l = 0.4122214708f * lr + 0.5363325363f * lg + 0.0514459929f * lb;
    const float32 m = 0.2119034982f * lr + 0.6806995451f * lg + 0.1073969566f * lb;
    const float32 s = 0.0883024619f * lr + 0.2817188376f * lg + 0.6299787005f * lb;

    const float32 l_ = std::cbrt(l);
    const float32 m_ = std::cbrt(m);
    const float32 s_ = std::cbrt(s);

    return Oklab{
        0.2104542553f * l_ + 0.7936177850f * m_ - 0.0040720468f * s_,
        1.9779984951f * l_ - 2.4285922050f * m_ + 0.4505937099f * s_,
        0.0259040371f * l_ + 0.7827717662f * m_ - 0.8086757660f * s_,
    };
}

Oklab PackedRgbToOklab(uint32 rgb)
{
    const uint8 r = static_cast<uint8>((rgb >> 16) & 0xFFu);
    const uint8 g = static_cast<uint8>((rgb >> 8) & 0xFFu);
    const uint8 b = static_cast<uint8>(rgb & 0xFFu);
    return SrgbByteToOklab(r, g, b);
}

float32 OklabDistance(const Oklab& x, const Oklab& y)
{
    const float32 dl = x.L - y.L;
    const float32 da = x.A - y.A;
    const float32 db = x.B - y.B;
    return std::sqrt(dl * dl + da * da + db * db);
}

std::vector<float32> ComputeExactEdt(const std::vector<uint8>& inside, int32 width, int32 height, Border border)
{
    const size_t total = static_cast<size_t>(width) * static_cast<size_t>(height);
    const float32 inf = static_cast<float32>(width + height) * static_cast<float32>(width + height) + 1.0f;

    // For Wrap mode, tile 3x3 logically via padding of width/height so borders wrap seamlessly.
    const bool wrap = (border == Border::Wrap);
    const int32 padX = wrap ? width : 0;
    const int32 padY = wrap ? height : 0;
    const int32 pw = width + 2 * padX;
    const int32 ph = height + 2 * padY;
    const size_t pTotal = static_cast<size_t>(pw) * static_cast<size_t>(ph);

    std::vector<float32> sq(pTotal, inf);
    for (int32 y = 0; y < ph; ++y)
    {
        const int32 sy = wrap ? ((y - padY + height * 2) % height) : y;
        for (int32 x = 0; x < pw; ++x)
        {
            const int32 sx = wrap ? ((x - padX + width * 2) % width) : x;
            const bool isOut = (inside[static_cast<size_t>(sy) * width + sx] == 0);
            sq[static_cast<size_t>(y) * pw + x] = isOut ? 0.0f : inf;
        }
    }

    // Also treat Zero border pixels outside the image edge as distance 1 from outside.
    if (border == Border::Zero)
    {
        for (int32 y = 0; y < ph; ++y)
        {
            for (int32 x = 0; x < pw; ++x)
            {
                if (sq[static_cast<size_t>(y) * pw + x] > 0.0f)
                {
                    if (x == 0 || y == 0 || x == pw - 1 || y == ph - 1)
                        sq[static_cast<size_t>(y) * pw + x] = 1.0f;
                }
            }
        }
    }

    const int32 maxDim = std::max(pw, ph);
    std::vector<float32> f(static_cast<size_t>(maxDim));
    std::vector<float32> d(static_cast<size_t>(maxDim));
    std::vector<int32> v(static_cast<size_t>(maxDim));
    std::vector<float32> z(static_cast<size_t>(maxDim + 1));

    // Pass 1: columns.
    for (int32 x = 0; x < pw; ++x)
    {
        for (int32 y = 0; y < ph; ++y)
            f[static_cast<size_t>(y)] = sq[static_cast<size_t>(y) * pw + x];
        EdtPass1D(f.data(), ph, d, v, z);
        for (int32 y = 0; y < ph; ++y)
            sq[static_cast<size_t>(y) * pw + x] = d[static_cast<size_t>(y)];
    }

    // Pass 2: rows.
    for (int32 y = 0; y < ph; ++y)
    {
        for (int32 x = 0; x < pw; ++x)
            f[static_cast<size_t>(x)] = sq[static_cast<size_t>(y) * pw + x];
        EdtPass1D(f.data(), pw, d, v, z);
        for (int32 x = 0; x < pw; ++x)
            sq[static_cast<size_t>(y) * pw + x] = d[static_cast<size_t>(x)];
    }

    std::vector<float32> out(total, 0.0f);
    for (int32 y = 0; y < height; ++y)
    {
        for (int32 x = 0; x < width; ++x)
        {
            const float32 distSq = sq[static_cast<size_t>(y + padY) * pw + (x + padX)];
            out[static_cast<size_t>(y) * width + x] = std::sqrt(std::max(0.0f, distSq));
        }
    }
    return out;
}

std::vector<float32> GaussianBlur(const std::vector<float32>& src,
                                  int32 width,
                                  int32 height,
                                  float32 sigma,
                                  Border border,
                                  const std::vector<uint8>* mask)
{
    if (sigma <= 0.05f || width <= 0 || height <= 0)
        return src;

    const std::vector<float32> kernel = BuildGaussianKernel(sigma);
    const int32 radius = static_cast<int32>(kernel.size() / 2);
    const size_t total = static_cast<size_t>(width) * static_cast<size_t>(height);
    std::vector<float32> tmp(total, 0.0f);
    std::vector<float32> dst(total, 0.0f);

    // Horizontal pass.
    for (int32 y = 0; y < height; ++y)
    {
        for (int32 x = 0; x < width; ++x)
        {
            if (mask && (*mask)[static_cast<size_t>(y) * width + x] == 0)
                continue;
            float32 sum = 0.0f;
            float32 wSum = 0.0f;
            for (int32 k = -radius; k <= radius; ++k)
            {
                const int32 sx = WrapCoord(x + k, width, border);
                const float32 w = kernel[static_cast<size_t>(k + radius)];
                if (sx < 0)
                {
                    if (!mask)
                        wSum += w;
                    continue;
                }
                const size_t sIdx = static_cast<size_t>(y) * width + sx;
                if (mask && (*mask)[sIdx] == 0)
                    continue;
                sum += src[sIdx] * w;
                wSum += w;
            }
            tmp[static_cast<size_t>(y) * width + x] = (wSum > 0.0f) ? (sum / wSum) : 0.0f;
        }
    }

    // Vertical pass.
    for (int32 y = 0; y < height; ++y)
    {
        for (int32 x = 0; x < width; ++x)
        {
            if (mask && (*mask)[static_cast<size_t>(y) * width + x] == 0)
                continue;
            float32 sum = 0.0f;
            float32 wSum = 0.0f;
            for (int32 k = -radius; k <= radius; ++k)
            {
                const int32 sy = WrapCoord(y + k, height, border);
                const float32 w = kernel[static_cast<size_t>(k + radius)];
                if (sy < 0)
                {
                    if (!mask)
                        wSum += w;
                    continue;
                }
                const size_t sIdx = static_cast<size_t>(sy) * width + x;
                if (mask && (*mask)[sIdx] == 0)
                    continue;
                sum += tmp[sIdx] * w;
                wSum += w;
            }
            dst[static_cast<size_t>(y) * width + x] = (wSum > 0.0f) ? (sum / wSum) : 0.0f;
        }
    }
    return dst;
}

void ComputeSobel(const std::vector<float32>& heightField,
                  int32 width,
                  int32 height,
                  Border border,
                  std::vector<float32>& outGx,
                  std::vector<float32>& outGy)
{
    const size_t total = static_cast<size_t>(width) * static_cast<size_t>(height);
    outGx.assign(total, 0.0f);
    outGy.assign(total, 0.0f);

    auto sample = [&](int32 x, int32 y) -> float32 {
        const int32 sx = WrapCoord(x, width, border);
        const int32 sy = WrapCoord(y, height, border);
        if (sx < 0 || sy < 0)
            return 0.0f;
        return heightField[static_cast<size_t>(sy) * width + sx];
    };

    for (int32 y = 0; y < height; ++y)
    {
        for (int32 x = 0; x < width; ++x)
        {
            const float32 tl = sample(x - 1, y - 1);
            const float32 t = sample(x, y - 1);
            const float32 tr = sample(x + 1, y - 1);
            const float32 l = sample(x - 1, y);
            const float32 r = sample(x + 1, y);
            const float32 bl = sample(x - 1, y + 1);
            const float32 b = sample(x, y + 1);
            const float32 br = sample(x + 1, y + 1);

            const size_t idx = static_cast<size_t>(y) * width + x;
            outGx[idx] = ((tr + 2.0f * r + br) - (tl + 2.0f * l + bl)) * 0.125f;
            outGy[idx] = ((bl + 2.0f * b + br) - (tl + 2.0f * t + tr)) * 0.125f;
        }
    }
}

bool DetectDarkGaps(const RgbaImage& color,
                    const std::vector<uint8>& inside,
                    float32 share,
                    float32 sigmaScale,
                    Border border,
                    std::vector<uint8>& outIsGap)
{
    const size_t total = color.PixelCount();
    outIsGap.assign(total, 0);
    if (share <= 0.0f || total == 0)
        return false;

    std::vector<float32> luma(total, 0.0f);
    for (size_t i = 0; i < total; ++i)
    {
        const uint8* px = &color.Pixels[i * 4];
        luma[i] = SrgbByteToOklab(px[0], px[1], px[2]).L;
    }

    const float32 sigma = 0.8f * std::max(1.0f, sigmaScale);
    const std::vector<float32> blurred = GaussianBlur(luma, color.Width, color.Height, sigma, border, &inside);

    std::vector<float32> values;
    values.reserve(total);
    for (size_t i = 0; i < total; ++i)
    {
        if (inside[i] != 0)
            values.push_back(blurred[i]);
    }
    if (values.size() < 4)
        return false;

    std::sort(values.begin(), values.end());
    const float32 clampedShare = std::clamp(share, 0.01f, 0.9f);
    const size_t qIdx = std::min(values.size() - 1, static_cast<size_t>(std::floor(clampedShare * static_cast<float32>(values.size()))));
    const float32 threshold = values[qIdx];

    size_t lighterStart = qIdx + 1;
    while (lighterStart < values.size() && values[lighterStart] <= threshold)
        ++lighterStart;
    if (lighterStart >= values.size())
        return false;

    const float32 lighterMedian = values[lighterStart + (values.size() - lighterStart) / 2];
    if (lighterMedian - threshold < kGapContrastMin)
        return false;

    for (size_t i = 0; i < total; ++i)
    {
        if (inside[i] != 0 && blurred[i] <= threshold)
            outIsGap[i] = 1;
    }
    return true;
}

} // namespace GameEngine::SpriteNormals::Detail
