#include "StylizedRendering.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>

namespace GameEngine::StylizedRendering
{
namespace
{

constexpr float kEpsilon = 1e-6f;

constexpr std::array<std::array<float, 4>, 4> kBayer4x4 = {{
    {{0.0f / 16.0f, 8.0f / 16.0f, 2.0f / 16.0f, 10.0f / 16.0f}},
    {{12.0f / 16.0f, 4.0f / 16.0f, 14.0f / 16.0f, 6.0f / 16.0f}},
    {{3.0f / 16.0f, 11.0f / 16.0f, 1.0f / 16.0f, 9.0f / 16.0f}},
    {{15.0f / 16.0f, 7.0f / 16.0f, 13.0f / 16.0f, 5.0f / 16.0f}},
}};

float ClampFinite(float value, float minValue, float maxValue, float fallback)
{
    const float safe = SanitizeFloat(value, fallback);
    return std::clamp(safe, minValue, maxValue);
}

float SmoothStep(float edge0, float edge1, float value)
{
    const float width = edge1 - edge0;
    if (std::abs(width) < kEpsilon)
        return value >= edge1 ? 1.0f : 0.0f;
    const float t = std::clamp((value - edge0) / width, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

ColorLinear LerpColor(const ColorLinear& a, const ColorLinear& b, float t)
{
    const float clamped = std::clamp(SanitizeFloat(t, 0.0f), 0.0f, 1.0f);
    return ColorLinear(
        a.r + (b.r - a.r) * clamped,
        a.g + (b.g - a.g) * clamped,
        a.b + (b.b - a.b) * clamped,
        a.a + (b.a - a.a) * clamped);
}

ColorLinear MinColor(const ColorLinear& a, const ColorLinear& b)
{
    return ColorLinear(
        std::min(a.r, b.r),
        std::min(a.g, b.g),
        std::min(a.b, b.b),
        std::min(a.a, b.a));
}

ColorLinear MaxColor(const ColorLinear& a, const ColorLinear& b)
{
    return ColorLinear(
        std::max(a.r, b.r),
        std::max(a.g, b.g),
        std::max(a.b, b.b),
        std::max(a.a, b.a));
}

ColorLinear ClampColor(const ColorLinear& value, const ColorLinear& low, const ColorLinear& high)
{
    return ColorLinear(
        std::clamp(value.r, low.r, high.r),
        std::clamp(value.g, low.g, high.g),
        std::clamp(value.b, low.b, high.b),
        std::clamp(value.a, low.a, high.a));
}

std::uint32_t ScaledDimension(std::uint32_t extent, float scale)
{
    const float raw = static_cast<float>(extent) * std::max(scale, 1e-3f);
    const long long rounded = std::llround(static_cast<double>(raw));
    return static_cast<std::uint32_t>(std::max<long long>(1, rounded));
}

// Evaluates a single corner of the contour-preserving pixel-art classifier.
// Coordinates (dirX, dirY) orient the 5x5 stencil so (+1, +1) always points toward the corner.
ColorLinear EvaluateContourCorner(
    const ImageBuffer& source,
    int cx,
    int cy,
    int dirX,
    int dirY,
    float localX,
    float localY,
    const ContourScaleParams& params)
{
    const auto sample = [&](int dx, int dy) -> ColorLinear {
        return SanitizeColor(source.SampleClamped(cx + dx * dirX, cy + dy * dirY));
    };

    const ColorLinear e = sample(0, 0);
    const ColorLinear f = sample(1, 0);
    const ColorLinear h = sample(0, 1);
    const ColorLinear i = sample(1, 1);
    const ColorLinear c = sample(1, -1);
    const ColorLinear g = sample(-1, 1);
    const ColorLinear b = sample(0, -1);
    const ColorLinear d = sample(-1, 0);
    const ColorLinear f1 = sample(2, 0);
    const ColorLinear h1 = sample(0, 2);
    const ColorLinear i0 = sample(2, 1);
    const ColorLinear i1 = sample(1, 2);

    const float threshold = params.ColorThreshold;
    const float distEF = PerceptualColorDistance(e, f);
    const float distEH = PerceptualColorDistance(e, h);

    // Preserve horizontal and vertical straight edges without blurring.
    if (distEF <= threshold || distEH <= threshold)
        return e;

    const float distFH = PerceptualColorDistance(f, h);
    if (distFH > std::max(threshold * 2.5f, 0.25f))
        return e;

    const float distEC = PerceptualColorDistance(e, c);
    const float distEG = PerceptualColorDistance(e, g);
    // Require genuine diagonal continuation along the corner tangent to avoid rounding box corners.
    if (distEC > threshold && distEG > threshold)
        return e;

    const float distEI = PerceptualColorDistance(e, i);
    const float diagContourWeight = distEC + distEG + PerceptualColorDistance(i, h1) +
                                    PerceptualColorDistance(i, f1) + 4.0f * distFH;
    const float diagCrossWeight = PerceptualColorDistance(h, d) + PerceptualColorDistance(h, i1) +
                                  PerceptualColorDistance(f, b) + PerceptualColorDistance(f, i0) +
                                  4.0f * distEI;

    if (diagContourWeight >= diagCrossWeight * params.DominanceRatio)
        return e;

    // Choose the perceptually closer neighboring tone to avoid dark/bright fringing.
    const ColorLinear blendColor = (distEF <= distEH) ? f : h;

    // Classify slope: 45-degree bevel vs shallow (2:1) vs steep (1:2).
    const float distFG = PerceptualColorDistance(f, g);
    const float distHC = PerceptualColorDistance(h, c);
    const bool shallowSlope = (distFG * 2.0f <= distHC) && (distEG <= threshold);
    const bool steepSlope = (distHC * 2.0f <= distFG) && (distEC <= threshold);

    float signedDist = 0.0f;
    if (shallowSlope && !steepSlope)
    {
        // Corner line through (1.0, 0.25) -> (0.0, 0.75) in normalized corner space.
        signedDist = (localX + 2.0f * localY) - 1.5f;
    }
    else if (steepSlope && !shallowSlope)
    {
        // Corner line through (0.75, 0.0) -> (0.25, 1.0) in normalized corner space.
        signedDist = (2.0f * localX + localY) - 1.5f;
    }
    else
    {
        // 45-degree bevel passing through the corner sub-texel midpoint (0.5, 0.5).
        signedDist = (localX + localY) - 1.0f;
    }

    const float blendFactor = (params.EdgeBlendWidth <= kEpsilon)
        ? (signedDist >= 0.0f ? 1.0f : 0.0f)
        : SmoothStep(-params.EdgeBlendWidth, params.EdgeBlendWidth, signedDist);

    return LerpColor(e, blendColor, blendFactor);
}

// Mitchell-Netravali cubic filter weight (B = 1/3, C = 1/3) for sharp low-ringing downsampling.
float MitchellWeight(float distance)
{
    constexpr float kB = 1.0f / 3.0f;
    constexpr float kC = 1.0f / 3.0f;
    const float x = std::abs(distance);
    if (x < 1.0f)
    {
        const float x2 = x * x;
        const float x3 = x2 * x;
        return ((12.0f - 9.0f * kB - 6.0f * kC) * x3 +
                (-18.0f + 12.0f * kB + 6.0f * kC) * x2 +
                (6.0f - 2.0f * kB)) / 6.0f;
    }
    if (x < 2.0f)
    {
        const float x2 = x * x;
        const float x3 = x2 * x;
        return ((-kB - 6.0f * kC) * x3 +
                (6.0f * kB + 30.0f * kC) * x2 +
                (-12.0f * kB - 48.0f * kC) * x +
                (8.0f * kB + 24.0f * kC)) / 6.0f;
    }
    return 0.0f;
}

// Fast polynomial windowed radial kernel (non-negative inside core, gentle negative lobe for sharpness).
float DirectionalRadialWeight(float distSq)
{
    if (distSq >= 4.0f)
        return 0.0f;
    const float inner = std::max(0.0f, 1.0f - 0.25f * distSq);
    const float sincApprox = 1.0f - 1.15f * distSq + 0.22f * distSq * distSq;
    return sincApprox * inner * inner;
}

ColorLinear SrgbByteColor(std::uint8_t r, std::uint8_t g, std::uint8_t b)
{
    return ColorSRGB::FromSRGB255(r, g, b).ToLinear();
}

} // namespace

ImageBuffer::ImageBuffer(std::uint32_t width, std::uint32_t height, ColorLinear fill)
    : Width(width), Height(height)
{
    if (width > 0 && height > 0)
        Pixels.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height), fill);
}

bool ImageBuffer::IsValid() const
{
    return Width > 0 && Height > 0 &&
           Pixels.size() == static_cast<std::size_t>(Width) * static_cast<std::size_t>(Height);
}

ColorLinear& ImageBuffer::At(std::uint32_t x, std::uint32_t y)
{
    return Pixels[static_cast<std::size_t>(y) * static_cast<std::size_t>(Width) + x];
}

const ColorLinear& ImageBuffer::At(std::uint32_t x, std::uint32_t y) const
{
    return Pixels[static_cast<std::size_t>(y) * static_cast<std::size_t>(Width) + x];
}

ColorLinear ImageBuffer::SampleClamped(int x, int y) const
{
    if (!IsValid())
        return ColorLinear(0.0f, 0.0f, 0.0f, 1.0f);
    const int cx = std::clamp(x, 0, static_cast<int>(Width) - 1);
    const int cy = std::clamp(y, 0, static_cast<int>(Height) - 1);
    return At(static_cast<std::uint32_t>(cx), static_cast<std::uint32_t>(cy));
}

ColorLinear ImageBuffer::SampleBilinear(float u, float v) const
{
    if (!IsValid())
        return ColorLinear(0.0f, 0.0f, 0.0f, 1.0f);

    const float safeU = ClampFinite(u, 0.0f, 1.0f, 0.0f);
    const float safeV = ClampFinite(v, 0.0f, 1.0f, 0.0f);

    const float x = safeU * static_cast<float>(Width) - 0.5f;
    const float y = safeV * static_cast<float>(Height) - 0.5f;
    const int x0 = static_cast<int>(std::floor(x));
    const int y0 = static_cast<int>(std::floor(y));
    const float fx = x - static_cast<float>(x0);
    const float fy = y - static_cast<float>(y0);

    const ColorLinear c00 = SanitizeColor(SampleClamped(x0, y0));
    const ColorLinear c10 = SanitizeColor(SampleClamped(x0 + 1, y0));
    const ColorLinear c01 = SanitizeColor(SampleClamped(x0, y0 + 1));
    const ColorLinear c11 = SanitizeColor(SampleClamped(x0 + 1, y0 + 1));

    const ColorLinear top = LerpColor(c00, c10, fx);
    const ColorLinear bottom = LerpColor(c01, c11, fx);
    return LerpColor(top, bottom, fy);
}

void ImageBuffer::Sanitize()
{
    for (ColorLinear& pixel : Pixels)
        pixel = SanitizeColor(pixel);
}

void ContourScaleParams::Sanitize()
{
    ScaleFactor = ClampFinite(ScaleFactor, 1.0f, 8.0f, 3.0f);
    ColorThreshold = ClampFinite(ColorThreshold, 0.0f, 1.0f, 0.08f);
    DominanceRatio = ClampFinite(DominanceRatio, 0.25f, 1.5f, 0.98f);
    EdgeBlendWidth = ClampFinite(EdgeBlendWidth, 0.0f, 1.0f, 0.25f);
}

void PerceptualDownsampleParams::Sanitize()
{
    ScaleFactor = ClampFinite(ScaleFactor, 0.0625f, 1.0f, 0.5f);
    ContrastStrength = ClampFinite(ContrastStrength, 0.0f, 2.0f, 1.0f);
    MaxGain = ClampFinite(MaxGain, 1.0f, 6.0f, 2.5f);
    NoiseFloor = ClampFinite(NoiseFloor, 0.0f, 0.5f, 0.015f);
}

void GradientUpscaleParams::Sanitize()
{
    ScaleFactor = ClampFinite(ScaleFactor, 1.0f, 6.0f, 2.0f);
    EdgeSensitivity = ClampFinite(EdgeSensitivity, 0.0f, 16.0f, 4.0f);
    DirectionalStretch = ClampFinite(DirectionalStretch, 1.0f, 3.0f, 1.5f);
    Sharpness = ClampFinite(Sharpness, 0.0f, 1.0f, 0.65f);
}

void ToonRampParams::Sanitize()
{
    Bands = std::clamp(Bands, 1, 16);
    Softness = ClampFinite(Softness, 0.0f, 1.0f, 0.08f);
    ShadowTint = SanitizeColor(ShadowTint);
    HighlightTint = SanitizeColor(HighlightTint);
    RimThreshold = ClampFinite(RimThreshold, 0.0f, 1.0f, 0.65f);
    RimStrength = ClampFinite(RimStrength, 0.0f, 2.0f, 0.0f);
}

void PaletteQuantizeParams::Sanitize()
{
    DitherStrength = ClampFinite(DitherStrength, 0.0f, 1.0f, 0.25f);
}

void StylizedSettings::Sanitize()
{
    Contour.Sanitize();
    Downsample.Sanitize();
    Upscale.Sanitize();
    Toon.Sanitize();
    Palette.Sanitize();
}

float SanitizeFloat(float value, float fallback)
{
    return std::isfinite(value) ? value : fallback;
}

ColorLinear SanitizeColor(const ColorLinear& color)
{
    return ColorLinear(
        std::max(0.0f, SanitizeFloat(color.r, 0.0f)),
        std::max(0.0f, SanitizeFloat(color.g, 0.0f)),
        std::max(0.0f, SanitizeFloat(color.b, 0.0f)),
        std::clamp(SanitizeFloat(color.a, 1.0f), 0.0f, 1.0f));
}

float RelativeLuminance(const ColorLinear& color)
{
    const ColorLinear safe = SanitizeColor(color);
    return 0.2126f * safe.r + 0.7152f * safe.g + 0.0722f * safe.b;
}

Mathematics::Vector3 ToVector3(const ColorLinear& color)
{
    const ColorLinear safe = SanitizeColor(color);
    return Mathematics::Vector3(safe.r, safe.g, safe.b);
}

ColorLinear FromVector3(const Mathematics::Vector3& rgb, float alpha)
{
    return SanitizeColor(ColorLinear(rgb.x, rgb.y, rgb.z, alpha));
}

float PerceptualColorDistance(const ColorLinear& first, const ColorLinear& second)
{
    const ColorLinear a = SanitizeColor(first);
    const ColorLinear b = SanitizeColor(second);
    const float dr = a.r - b.r;
    const float dg = a.g - b.g;
    const float db = a.b - b.b;

    const float dy = 0.299f * dr + 0.587f * dg + 0.114f * db;
    const float dcb = -0.168736f * dr - 0.331264f * dg + 0.5f * db;
    const float dcr = 0.5f * dr - 0.418688f * dg - 0.081312f * db;

    // Emphasize luminance differences strongly for crisp contour detection while keeping chroma separation.
    const float weighted = (dy * dy) * 2.0f + (dcb * dcb) * 0.45f + (dcr * dcr) * 0.55f;
    return std::sqrt(std::max(0.0f, weighted));
}

float ComputeMeanLocalContrast(const ImageBuffer& image)
{
    if (!image.IsValid())
        return 0.0f;

    double totalStdDev = 0.0;
    const std::size_t pixelCount = static_cast<std::size_t>(image.Width) * static_cast<std::size_t>(image.Height);
    for (std::uint32_t y = 0; y < image.Height; ++y)
    {
        for (std::uint32_t x = 0; x < image.Width; ++x)
        {
            float sum = 0.0f;
            float sumSq = 0.0f;
            for (int dy = -1; dy <= 1; ++dy)
            {
                for (int dx = -1; dx <= 1; ++dx)
                {
                    const float luma = RelativeLuminance(
                        image.SampleClamped(static_cast<int>(x) + dx, static_cast<int>(y) + dy));
                    sum += luma;
                    sumSq += luma * luma;
                }
            }
            const float mean = sum / 9.0f;
            const float variance = std::max(0.0f, sumSq / 9.0f - mean * mean);
            totalStdDev += std::sqrt(variance);
        }
    }
    return static_cast<float>(totalStdDev / static_cast<double>(pixelCount));
}

ImageBuffer ScalePixelArtContour(const ImageBuffer& source, const ContourScaleParams& inputParams)
{
    if (!source.IsValid())
        return {};

    ContourScaleParams params = inputParams;
    params.Sanitize();

    const std::uint32_t outWidth = ScaledDimension(source.Width, params.ScaleFactor);
    const std::uint32_t outHeight = ScaledDimension(source.Height, params.ScaleFactor);
    ImageBuffer output(outWidth, outHeight);

    const float invScaleX = static_cast<float>(source.Width) / static_cast<float>(outWidth);
    const float invScaleY = static_cast<float>(source.Height) / static_cast<float>(outHeight);

    for (std::uint32_t oy = 0; oy < outHeight; ++oy)
    {
        const float srcY = (static_cast<float>(oy) + 0.5f) * invScaleY;
        const int cy = std::clamp(static_cast<int>(std::floor(srcY)), 0, static_cast<int>(source.Height) - 1);
        const float fy = srcY - static_cast<float>(cy);
        const int dirY = (fy >= 0.5f) ? 1 : -1;
        const float localY = std::abs(fy - 0.5f) * 2.0f;

        for (std::uint32_t ox = 0; ox < outWidth; ++ox)
        {
            const float srcX = (static_cast<float>(ox) + 0.5f) * invScaleX;
            const int cx = std::clamp(static_cast<int>(std::floor(srcX)), 0, static_cast<int>(source.Width) - 1);
            const float fx = srcX - static_cast<float>(cx);
            const int dirX = (fx >= 0.5f) ? 1 : -1;
            const float localX = std::abs(fx - 0.5f) * 2.0f;

            // Flat-region fast path: identical cardinal neighbors return exact unmodified center texel.
            const ColorLinear center = SanitizeColor(source.At(static_cast<std::uint32_t>(cx), static_cast<std::uint32_t>(cy)));
            const ColorLinear n = SanitizeColor(source.SampleClamped(cx, cy - 1));
            const ColorLinear s = SanitizeColor(source.SampleClamped(cx, cy + 1));
            const ColorLinear w = SanitizeColor(source.SampleClamped(cx - 1, cy));
            const ColorLinear e = SanitizeColor(source.SampleClamped(cx + 1, cy));

            if (PerceptualColorDistance(center, n) <= kEpsilon &&
                PerceptualColorDistance(center, s) <= kEpsilon &&
                PerceptualColorDistance(center, w) <= kEpsilon &&
                PerceptualColorDistance(center, e) <= kEpsilon)
            {
                output.At(ox, oy) = center;
                continue;
            }

            output.At(ox, oy) = EvaluateContourCorner(source, cx, cy, dirX, dirY, localX, localY, params);
        }
    }

    return output;
}

ImageBuffer DownsamplePerceptual(const ImageBuffer& source, const PerceptualDownsampleParams& inputParams)
{
    if (!source.IsValid())
        return {};

    PerceptualDownsampleParams params = inputParams;
    params.Sanitize();

    const std::uint32_t outWidth = ScaledDimension(source.Width, params.ScaleFactor);
    const std::uint32_t outHeight = ScaledDimension(source.Height, params.ScaleFactor);
    const std::size_t outCount = static_cast<std::size_t>(outWidth) * static_cast<std::size_t>(outHeight);

    const float ratioX = static_cast<float>(source.Width) / static_cast<float>(outWidth);
    const float ratioY = static_cast<float>(source.Height) / static_cast<float>(outHeight);

    // Stage 1: Sharp Mitchell-Netravali baseline P and exact area-weighted luminance second moment M2.
    ImageBuffer baseline(outWidth, outHeight);
    std::vector<float> secondMoment(outCount, 0.0f);

    for (std::uint32_t oy = 0; oy < outHeight; ++oy)
    {
        const float centerY = (static_cast<float>(oy) + 0.5f) * ratioY - 0.5f;
        const float supportY = std::max(1.0f, ratioY);
        const int yStart = static_cast<int>(std::floor(centerY - 2.0f * supportY));
        const int yEnd = static_cast<int>(std::ceil(centerY + 2.0f * supportY));

        const float boxY0 = static_cast<float>(oy) * ratioY;
        const float boxY1 = static_cast<float>(oy + 1) * ratioY;
        const int myStart = std::max(0, static_cast<int>(std::floor(boxY0)));
        const int myEnd = std::min(static_cast<int>(source.Height) - 1, static_cast<int>(std::ceil(boxY1) - 1.0f));

        for (std::uint32_t ox = 0; ox < outWidth; ++ox)
        {
            const float centerX = (static_cast<float>(ox) + 0.5f) * ratioX - 0.5f;
            const float supportX = std::max(1.0f, ratioX);
            const int xStart = static_cast<int>(std::floor(centerX - 2.0f * supportX));
            const int xEnd = static_cast<int>(std::ceil(centerX + 2.0f * supportX));

            ColorLinear sumColor(0.0f, 0.0f, 0.0f, 0.0f);
            float sumWeight = 0.0f;
            ColorLinear localMin(std::numeric_limits<float>::max(),
                                 std::numeric_limits<float>::max(),
                                 std::numeric_limits<float>::max(),
                                 std::numeric_limits<float>::max());
            ColorLinear localMax(0.0f, 0.0f, 0.0f, 0.0f);

            for (int sy = yStart; sy <= yEnd; ++sy)
            {
                const float wy = MitchellWeight((static_cast<float>(sy) - centerY) / supportY);
                if (std::abs(wy) <= kEpsilon)
                    continue;
                for (int sx = xStart; sx <= xEnd; ++sx)
                {
                    const float wx = MitchellWeight((static_cast<float>(sx) - centerX) / supportX);
                    const float w = wx * wy;
                    if (std::abs(w) <= kEpsilon)
                        continue;
                    const ColorLinear sample = SanitizeColor(source.SampleClamped(sx, sy));
                    sumColor.r += sample.r * w;
                    sumColor.g += sample.g * w;
                    sumColor.b += sample.b * w;
                    sumColor.a += sample.a * w;
                    sumWeight += w;
                    if (w > 0.0f)
                    {
                        localMin = MinColor(localMin, sample);
                        localMax = MaxColor(localMax, sample);
                    }
                }
            }

            ColorLinear basePixel(0.0f, 0.0f, 0.0f, 1.0f);
            if (std::abs(sumWeight) > kEpsilon)
            {
                const float invW = 1.0f / sumWeight;
                basePixel = ColorLinear(sumColor.r * invW, sumColor.g * invW, sumColor.b * invW, sumColor.a * invW);
                if (localMin.r <= localMax.r)
                    basePixel = ClampColor(basePixel, localMin, localMax);
            }
            baseline.At(ox, oy) = SanitizeColor(basePixel);

            // Area-weighted luminance second moment Q from the high-resolution source footprint.
            const float boxX0 = static_cast<float>(ox) * ratioX;
            const float boxX1 = static_cast<float>(ox + 1) * ratioX;
            const int mxStart = std::max(0, static_cast<int>(std::floor(boxX0)));
            const int mxEnd = std::min(static_cast<int>(source.Width) - 1, static_cast<int>(std::ceil(boxX1) - 1.0f));

            float m2Sum = 0.0f;
            float areaSum = 0.0f;
            for (int sy = myStart; sy <= myEnd; ++sy)
            {
                const float overlapY = std::max(0.0f, std::min(boxY1, static_cast<float>(sy + 1)) -
                                                          std::max(boxY0, static_cast<float>(sy)));
                if (overlapY <= 0.0f)
                    continue;
                for (int sx = mxStart; sx <= mxEnd; ++sx)
                {
                    const float overlapX = std::max(0.0f, std::min(boxX1, static_cast<float>(sx + 1)) -
                                                              std::max(boxX0, static_cast<float>(sx)));
                    const float area = overlapX * overlapY;
                    if (area <= 0.0f)
                        continue;
                    const float luma = RelativeLuminance(source.At(static_cast<std::uint32_t>(sx), static_cast<std::uint32_t>(sy)));
                    m2Sum += area * luma * luma;
                    areaSum += area;
                }
            }
            const std::size_t idx = static_cast<std::size_t>(oy) * static_cast<std::size_t>(outWidth) + ox;
            if (areaSum > kEpsilon)
            {
                secondMoment[idx] = m2Sum / areaSum;
            }
            else
            {
                const float fallbackLuma = RelativeLuminance(baseline.At(ox, oy));
                secondMoment[idx] = fallbackLuma * fallbackLuma;
            }
        }
    }

    // Stage 2 & 3: Local variance estimate and smooth bounded contrast-restoration gain.
    ImageBuffer output(outWidth, outHeight);
    constexpr std::array<float, 3> kGauss1D = {0.25f, 0.5f, 0.25f};
    const float noiseFloorSq = params.NoiseFloor * params.NoiseFloor;

    for (std::uint32_t oy = 0; oy < outHeight; ++oy)
    {
        for (std::uint32_t ox = 0; ox < outWidth; ++ox)
        {
            float meanL = 0.0f;
            float meanLSq = 0.0f;
            float meanHighM2 = 0.0f;

            for (int dy = -1; dy <= 1; ++dy)
            {
                const int ny = std::clamp(static_cast<int>(oy) + dy, 0, static_cast<int>(outHeight) - 1);
                const float wy = kGauss1D[static_cast<std::size_t>(dy + 1)];
                for (int dx = -1; dx <= 1; ++dx)
                {
                    const int nx = std::clamp(static_cast<int>(ox) + dx, 0, static_cast<int>(outWidth) - 1);
                    const float w = wy * kGauss1D[static_cast<std::size_t>(dx + 1)];
                    const float luma = RelativeLuminance(baseline.At(static_cast<std::uint32_t>(nx), static_cast<std::uint32_t>(ny)));
                    const std::size_t nIdx = static_cast<std::size_t>(ny) * static_cast<std::size_t>(outWidth) +
                                             static_cast<std::size_t>(nx);
                    meanL += w * luma;
                    meanLSq += w * luma * luma;
                    meanHighM2 += w * secondMoment[nIdx];
                }
            }

            const ColorLinear base = baseline.At(ox, oy);
            const float baseLuma = RelativeLuminance(base);
            const float detailLuma = baseLuma - meanL;

            const float baselineVar = std::max(0.0f, meanLSq - meanL * meanL);
            const float highResVar = std::max(0.0f, meanHighM2 - meanL * meanL);

            float gain = 1.0f;
            if (highResVar > kEpsilon && std::abs(detailLuma) > kEpsilon)
            {
                const float activity = highResVar / (highResVar + noiseFloorSq);
                const float ratio = (highResVar + noiseFloorSq) / (baselineVar + noiseFloorSq);
                const float rawGain = std::sqrt(std::max(1.0f, ratio));
                gain = std::clamp(1.0f + params.ContrastStrength * activity * (rawGain - 1.0f),
                                  1.0f, params.MaxGain);
            }

            const float targetLuma = std::max(0.0f, meanL + gain * detailLuma);
            const float deltaLuma = targetLuma - baseLuma;

            ColorLinear restored(
                base.r + deltaLuma,
                base.g + deltaLuma,
                base.b + deltaLuma,
                base.a);
            restored = SanitizeColor(restored);
            if (params.ClampToUnit)
            {
                restored.r = std::min(restored.r, 1.0f);
                restored.g = std::min(restored.g, 1.0f);
                restored.b = std::min(restored.b, 1.0f);
            }
            output.At(ox, oy) = restored;
        }
    }

    return output;
}

ImageBuffer UpscaleGradientSteered(const ImageBuffer& source, const GradientUpscaleParams& inputParams)
{
    if (!source.IsValid())
        return {};

    GradientUpscaleParams params = inputParams;
    params.Sanitize();

    const std::uint32_t outWidth = ScaledDimension(source.Width, params.ScaleFactor);
    const std::uint32_t outHeight = ScaledDimension(source.Height, params.ScaleFactor);
    ImageBuffer filtered(outWidth, outHeight);

    const float invScaleX = static_cast<float>(source.Width) / static_cast<float>(outWidth);
    const float invScaleY = static_cast<float>(source.Height) / static_cast<float>(outHeight);

    // 12-tap stencil offsets around the inner 2x2 texel quad.
    constexpr std::array<std::array<int, 2>, 12> kTaps = {{
        {{0, 0}}, {{1, 0}}, {{0, 1}}, {{1, 1}},       // Inner 2x2
        {{0, -1}}, {{1, -1}},                         // Top outer
        {{0, 2}}, {{1, 2}},                           // Bottom outer
        {{-1, 0}}, {{-1, 1}},                         // Left outer
        {{2, 0}}, {{2, 1}},                           // Right outer
    }};

    // Stage A: Edge-adaptive 12-tap directional reconstruction with 2x2 anti-ringing clamp.
    for (std::uint32_t oy = 0; oy < outHeight; ++oy)
    {
        const float srcY = (static_cast<float>(oy) + 0.5f) * invScaleY - 0.5f;
        const int iy = static_cast<int>(std::floor(srcY));
        const float fy = srcY - static_cast<float>(iy);

        for (std::uint32_t ox = 0; ox < outWidth; ++ox)
        {
            const float srcX = (static_cast<float>(ox) + 0.5f) * invScaleX - 0.5f;
            const int ix = static_cast<int>(std::floor(srcX));
            const float fx = srcX - static_cast<float>(ix);

            std::array<ColorLinear, 12> colors{};
            std::array<float, 12> lumas{};
            for (std::size_t t = 0; t < kTaps.size(); ++t)
            {
                colors[t] = SanitizeColor(source.SampleClamped(ix + kTaps[t][0], iy + kTaps[t][1]));
                lumas[t] = RelativeLuminance(colors[t]);
            }

            // Inner 2x2 bounds guarantee zero overshoot in Stage A.
            ColorLinear innerMin = MinColor(MinColor(colors[0], colors[1]), MinColor(colors[2], colors[3]));
            ColorLinear innerMax = MaxColor(MaxColor(colors[0], colors[1]), MaxColor(colors[2], colors[3]));

            // Estimate edge orientation from the 2x2 inner luminance gradient.
            const float gx = ((lumas[1] - lumas[0]) + (lumas[3] - lumas[2])) * 0.5f;
            const float gy = ((lumas[2] - lumas[0]) + (lumas[3] - lumas[1])) * 0.5f;
            const float gradLen = std::sqrt(gx * gx + gy * gy);

            float dirX = 1.0f;
            float dirY = 0.0f;
            float edgeFactor = 0.0f;
            if (gradLen > kEpsilon)
            {
                dirX = gx / gradLen;
                dirY = gy / gradLen;
                edgeFactor = std::clamp(gradLen * params.EdgeSensitivity, 0.0f, 1.0f);
            }

            // Compress footprint across edge normal and stretch along edge tangent.
            const float stretch = 1.0f + edgeFactor * (params.DirectionalStretch - 1.0f);
            const float normalScale = stretch;
            const float tangentScale = 1.0f / stretch;

            ColorLinear sumColor(0.0f, 0.0f, 0.0f, 0.0f);
            float sumWeight = 0.0f;
            for (std::size_t t = 0; t < kTaps.size(); ++t)
            {
                const float dx = static_cast<float>(kTaps[t][0]) - fx;
                const float dy = static_cast<float>(kTaps[t][1]) - fy;

                const float projNormal = (dx * dirX + dy * dirY) * normalScale;
                const float projTangent = (-dx * dirY + dy * dirX) * tangentScale;
                const float distSq = projNormal * projNormal + projTangent * projTangent;
                const float weight = DirectionalRadialWeight(distSq);

                sumColor.r += colors[t].r * weight;
                sumColor.g += colors[t].g * weight;
                sumColor.b += colors[t].b * weight;
                sumColor.a += colors[t].a * weight;
                sumWeight += weight;
            }

            ColorLinear result = colors[0];
            if (std::abs(sumWeight) > kEpsilon)
            {
                const float invW = 1.0f / sumWeight;
                result = ColorLinear(sumColor.r * invW, sumColor.g * invW, sumColor.b * invW, sumColor.a * invW);
            }
            filtered.At(ox, oy) = SanitizeColor(ClampColor(result, innerMin, innerMax));
        }
    }

    if (!params.EnableSharpening || params.Sharpness <= kEpsilon)
        return filtered;

    // Stage B: Contrast-limited 5-sample sharpening cross strictly clamped to local [min, max].
    ImageBuffer output(outWidth, outHeight);
    const float peakWeight = 0.125f + 0.075f * params.Sharpness;

    for (std::uint32_t oy = 0; oy < outHeight; ++oy)
    {
        for (std::uint32_t ox = 0; ox < outWidth; ++ox)
        {
            const ColorLinear c = filtered.At(ox, oy);
            const ColorLinear n = filtered.SampleClamped(static_cast<int>(ox), static_cast<int>(oy) - 1);
            const ColorLinear s = filtered.SampleClamped(static_cast<int>(ox), static_cast<int>(oy) + 1);
            const ColorLinear w = filtered.SampleClamped(static_cast<int>(ox) - 1, static_cast<int>(oy));
            const ColorLinear e = filtered.SampleClamped(static_cast<int>(ox) + 1, static_cast<int>(oy));

            const ColorLinear minCross = MinColor(c, MinColor(MinColor(n, s), MinColor(w, e)));
            const ColorLinear maxCross = MaxColor(c, MaxColor(MaxColor(n, s), MaxColor(w, e)));

            const auto sharpenChannel = [peakWeight](float vc, float vn, float vs, float vw, float ve,
                                                     float lo, float hi) -> float {
                const float denom = std::max(hi, kEpsilon);
                const float headroom = std::clamp(std::min(lo, std::max(0.0f, 1.0f - hi)) / denom, 0.0f, 1.0f);
                const float adaptiveNegWeight = -std::sqrt(headroom) * peakWeight;
                const float weightSum = 1.0f + 4.0f * adaptiveNegWeight;
                if (weightSum <= kEpsilon)
                    return vc;
                const float sharpened = (adaptiveNegWeight * (vn + vs + vw + ve) + vc) / weightSum;
                return std::clamp(sharpened, lo, hi);
            };

            output.At(ox, oy) = ColorLinear(
                sharpenChannel(c.r, n.r, s.r, w.r, e.r, minCross.r, maxCross.r),
                sharpenChannel(c.g, n.g, s.g, w.g, e.g, minCross.g, maxCross.g),
                sharpenChannel(c.b, n.b, s.b, w.b, e.b, minCross.b, maxCross.b),
                c.a);
        }
    }

    return output;
}

float EvaluateToonRamp(float intensity, const ToonRampParams& inputParams)
{
    ToonRampParams params = inputParams;
    params.Sanitize();

    const float clamped = ClampFinite(intensity, 0.0f, 1.0f, 0.0f);
    if (params.Bands <= 1)
        return clamped;

    const float steps = static_cast<float>(params.Bands);
    const float scaled = clamped * (steps - 1.0f);
    const float baseIndex = std::floor(scaled);
    const float frac = scaled - baseIndex;

    if (params.Softness <= kEpsilon)
        return std::clamp(std::round(scaled) / (steps - 1.0f), 0.0f, 1.0f);

    const float halfWidth = std::clamp(params.Softness * 0.5f, 0.0f, 0.5f);
    const float blend = SmoothStep(0.5f - halfWidth, 0.5f + halfWidth, frac);
    return std::clamp((baseIndex + blend) / (steps - 1.0f), 0.0f, 1.0f);
}

ImageBuffer ApplyToonQuantize(const ImageBuffer& source, const ToonRampParams& inputParams)
{
    if (!source.IsValid())
        return {};

    ToonRampParams params = inputParams;
    params.Sanitize();

    ImageBuffer output(source.Width, source.Height);
    for (std::uint32_t y = 0; y < source.Height; ++y)
    {
        for (std::uint32_t x = 0; x < source.Width; ++x)
        {
            const ColorLinear src = SanitizeColor(source.At(x, y));
            const float luma = RelativeLuminance(src);
            const float unitLuma = std::clamp(luma, 0.0f, 1.0f);
            const float quantized = EvaluateToonRamp(unitLuma, params);

            // Preserve original chromaticity while tinting shadow vs highlight bands cleanly.
            const float scale = (luma > kEpsilon) ? (quantized / luma) : 0.0f;
            const ColorLinear bandTint = LerpColor(params.ShadowTint, params.HighlightTint, quantized);
            const float rim = (params.RimStrength > 0.0f && unitLuma >= params.RimThreshold)
                ? params.RimStrength * SmoothStep(params.RimThreshold, 1.0f, unitLuma)
                : 0.0f;

            const ColorLinear result(
                std::max(0.0f, src.r * scale * 0.65f + bandTint.r * quantized * 0.35f + rim),
                std::max(0.0f, src.g * scale * 0.65f + bandTint.g * quantized * 0.35f + rim),
                std::max(0.0f, src.b * scale * 0.65f + bandTint.b * quantized * 0.35f + rim),
                src.a);
            output.At(x, y) = SanitizeColor(result);
        }
    }

    return output;
}

std::vector<ColorLinear> BuildBuiltInPalette(RetroPalettePreset preset)
{
    switch (preset)
    {
    case RetroPalettePreset::AmberMonochrome:
        return {
            SrgbByteColor(28, 18, 10),
            SrgbByteColor(102, 56, 18),
            SrgbByteColor(186, 114, 30),
            SrgbByteColor(250, 206, 112),
        };
    case RetroPalettePreset::PhosphorGreen:
        return {
            SrgbByteColor(12, 24, 16),
            SrgbByteColor(34, 86, 52),
            SrgbByteColor(96, 170, 96),
            SrgbByteColor(196, 232, 164),
        };
    case RetroPalettePreset::WarmSunset:
        return {
            SrgbByteColor(28, 22, 46),
            SrgbByteColor(74, 38, 84),
            SrgbByteColor(138, 56, 98),
            SrgbByteColor(204, 88, 92),
            SrgbByteColor(238, 146, 84),
            SrgbByteColor(252, 214, 128),
            SrgbByteColor(252, 244, 214),
            SrgbByteColor(96, 68, 112),
        };
    case RetroPalettePreset::CoolNordic:
        return {
            SrgbByteColor(24, 30, 42),
            SrgbByteColor(46, 58, 78),
            SrgbByteColor(78, 98, 128),
            SrgbByteColor(118, 152, 176),
            SrgbByteColor(168, 204, 212),
            SrgbByteColor(224, 236, 240),
            SrgbByteColor(132, 176, 158),
            SrgbByteColor(196, 146, 118),
        };
    case RetroPalettePreset::PastelStudio:
        return {
            SrgbByteColor(46, 40, 58),
            SrgbByteColor(106, 94, 128),
            SrgbByteColor(172, 142, 198),
            SrgbByteColor(234, 184, 204),
            SrgbByteColor(248, 218, 186),
            SrgbByteColor(190, 232, 206),
            SrgbByteColor(166, 212, 238),
            SrgbByteColor(246, 242, 236),
        };
    case RetroPalettePreset::SixteenColorClassic:
    default:
        return {
            SrgbByteColor(20, 18, 28),
            SrgbByteColor(58, 42, 72),
            SrgbByteColor(118, 48, 66),
            SrgbByteColor(194, 72, 72),
            SrgbByteColor(228, 134, 78),
            SrgbByteColor(244, 210, 112),
            SrgbByteColor(168, 214, 108),
            SrgbByteColor(74, 152, 104),
            SrgbByteColor(42, 92, 108),
            SrgbByteColor(62, 146, 196),
            SrgbByteColor(126, 198, 234),
            SrgbByteColor(238, 242, 246),
            SrgbByteColor(156, 162, 176),
            SrgbByteColor(96, 102, 120),
            SrgbByteColor(142, 94, 68),
            SrgbByteColor(220, 168, 136),
        };
    }
}

std::string_view PalettePresetLabel(RetroPalettePreset preset)
{
    switch (preset)
    {
    case RetroPalettePreset::AmberMonochrome:
        return "Amber Monochrome";
    case RetroPalettePreset::PhosphorGreen:
        return "Phosphor Green";
    case RetroPalettePreset::SixteenColorClassic:
        return "Sixteen-Color Classic";
    case RetroPalettePreset::WarmSunset:
        return "Warm Sunset";
    case RetroPalettePreset::CoolNordic:
        return "Cool Nordic";
    case RetroPalettePreset::PastelStudio:
        return "Pastel Studio";
    default:
        return "Sixteen-Color Classic";
    }
}

std::string_view StylizedModeLabel(StylizedMode mode)
{
    switch (mode)
    {
    case StylizedMode::ContourPixelArt:
        return "Contour Pixel-Art";
    case StylizedMode::PerceptualDownsample:
        return "Perceptual Downsample";
    case StylizedMode::GradientUpscale:
        return "Gradient Upscale";
    case StylizedMode::ToonQuantize:
        return "Toon / Cel Ramp";
    case StylizedMode::RetroPalette:
        return "Retro Palette";
    default:
        return "Contour Pixel-Art";
    }
}

ImageBuffer QuantizeToPalette(const ImageBuffer& source,
                              std::span<const ColorLinear> palette,
                              float ditherStrength,
                              bool preserveAlpha)
{
    if (!source.IsValid())
        return {};
    if (palette.empty())
    {
        ImageBuffer copy = source;
        copy.Sanitize();
        return copy;
    }

    const float safeDither = ClampFinite(ditherStrength, 0.0f, 1.0f, 0.0f);
    ImageBuffer output(source.Width, source.Height);

    for (std::uint32_t y = 0; y < source.Height; ++y)
    {
        for (std::uint32_t x = 0; x < source.Width; ++x)
        {
            const ColorLinear src = SanitizeColor(source.At(x, y));
            const float bayerOffset = (kBayer4x4[y & 3u][x & 3u] - 0.5f) * safeDither * 0.35f;
            const ColorLinear candidate(
                std::clamp(src.r + bayerOffset, 0.0f, 1.0f),
                std::clamp(src.g + bayerOffset, 0.0f, 1.0f),
                std::clamp(src.b + bayerOffset, 0.0f, 1.0f),
                src.a);

            std::size_t bestIndex = 0;
            float bestDistance = std::numeric_limits<float>::max();
            for (std::size_t p = 0; p < palette.size(); ++p)
            {
                const float dist = PerceptualColorDistance(candidate, palette[p]);
                if (dist < bestDistance)
                {
                    bestDistance = dist;
                    bestIndex = p;
                }
            }

            ColorLinear chosen = SanitizeColor(palette[bestIndex]);
            if (preserveAlpha)
                chosen.a = src.a;
            output.At(x, y) = chosen;
        }
    }

    return output;
}

ImageBuffer ProcessImage(const ImageBuffer& source, const StylizedSettings& inputSettings)
{
    if (!source.IsValid())
        return {};

    StylizedSettings settings = inputSettings;
    settings.Sanitize();

    switch (settings.Mode)
    {
    case StylizedMode::ContourPixelArt:
        return ScalePixelArtContour(source, settings.Contour);
    case StylizedMode::PerceptualDownsample:
        return DownsamplePerceptual(source, settings.Downsample);
    case StylizedMode::GradientUpscale:
        return UpscaleGradientSteered(source, settings.Upscale);
    case StylizedMode::ToonQuantize:
        return ApplyToonQuantize(source, settings.Toon);
    case StylizedMode::RetroPalette:
    {
        const std::vector<ColorLinear> palette = BuildBuiltInPalette(settings.Palette.Preset);
        return QuantizeToPalette(source, palette, settings.Palette.DitherStrength, settings.Palette.PreserveAlpha);
    }
    default:
        return ScalePixelArtContour(source, settings.Contour);
    }
}

ProcessingMetrics ComputeMetrics(const ImageBuffer& input,
                                 const ImageBuffer& output,
                                 const StylizedSettings& settings)
{
    ProcessingMetrics metrics;
    metrics.InputWidth = input.Width;
    metrics.InputHeight = input.Height;
    metrics.OutputWidth = output.Width;
    metrics.OutputHeight = output.Height;
    metrics.InputLocalContrast = ComputeMeanLocalContrast(input);
    metrics.OutputLocalContrast = ComputeMeanLocalContrast(output);
    metrics.PaletteEntries = (settings.Mode == StylizedMode::RetroPalette)
        ? BuildBuiltInPalette(settings.Palette.Preset).size()
        : 0;
    return metrics;
}

ImageBuffer MakePreviewSwatch(std::uint32_t width, std::uint32_t height)
{
    if (width == 0 || height == 0)
        return {};

    ImageBuffer image(width, height);
    const ColorLinear skyTop(0.08f, 0.11f, 0.22f, 1.0f);
    const ColorLinear skyBottom(0.24f, 0.16f, 0.34f, 1.0f);
    const ColorLinear accent(0.32f, 0.86f, 0.88f, 1.0f);
    const ColorLinear warm(0.95f, 0.56f, 0.34f, 1.0f);

    for (std::uint32_t y = 0; y < height; ++y)
    {
        const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(height);
        for (std::uint32_t x = 0; x < width; ++x)
        {
            const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(width);
            ColorLinear pixel = LerpColor(skyTop, skyBottom, v);

            // Diagonal contour band for pixel-art/upscale evaluation.
            if (std::abs((u - v)) < 0.09f)
                pixel = accent;

            // Lit sphere silhouette in upper-right for toon ramp evaluation.
            const float dx = (u - 0.72f) * 2.4f;
            const float dy = (v - 0.30f) * 2.4f;
            const float distSq = dx * dx + dy * dy;
            if (distSq < 0.32f)
            {
                const float nz = std::sqrt(std::max(0.0f, 0.32f - distSq));
                const Mathematics::Vector3 normal = Mathematics::Vector3(dx, -dy, nz).NormalizeOrZero();
                const Mathematics::Vector3 lightDir = Mathematics::Vector3(-0.45f, 0.65f, 0.60f).NormalizeOrZero();
                const float nDotL = std::clamp(Mathematics::Vector3::Dot(normal, lightDir), 0.0f, 1.0f);
                pixel = ColorLinear(warm.r * nDotL + 0.08f, warm.g * nDotL + 0.06f, warm.b * nDotL + 0.10f, 1.0f);
            }

            image.At(x, y) = SanitizeColor(pixel);
        }
    }

    return image;
}

} // namespace GameEngine::StylizedRendering
