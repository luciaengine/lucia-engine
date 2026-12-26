// SPDX-License-Identifier: MIT
// Clean-room C++20 reference implementations of:
//   1. Half-res 4x4/8x8 shading change detection with flicker history discounting
//      (design reference: /shading-change-detection).
//   2. Two-pass depth/motion dilation, minimum-depth atomic backward scatter, and
//      gather-based temporal disocclusion detection
//      (design reference: /temporal-disocclusion-detection).
// No external code, shaders, or assets were copied.

#include "Rendering/Temporal/TemporalChangeMasks.h"

#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <limits>
#include <memory>

namespace GameEngine::Rendering
{
namespace
{

constexpr uint32 kPositiveInfBits = 0x7F800000u;
constexpr uint32 kMaxFlickerHistory = 16u;
constexpr float32 kMinPositiveDepth = 1.0e-6f;
constexpr float32 kEpsilon = 1.0e-6f;

float32 SanitizeNonNegative(float32 value, float32 fallback = 0.0f)
{
    if (!std::isfinite(value))
        return fallback;
    return std::max(0.0f, value);
}

float32 SanitizeDepth(float32 value)
{
    if (!std::isfinite(value) || value <= 0.0f)
        return std::numeric_limits<float32>::infinity();
    return std::max(kMinPositiveDepth, value);
}

Mathematics::Vector2 SanitizeMotion(const Mathematics::Vector2& motion)
{
    if (!std::isfinite(motion.x) || !std::isfinite(motion.y))
        return Mathematics::Vector2(0.0f, 0.0f);
    return motion;
}

uint32 CountSetBits16(uint16 value)
{
    uint32 count = 0u;
    while (value != 0u)
    {
        count += (value & 1u);
        value = static_cast<uint16>(value >> 1u);
    }
    return count;
}

uint32 HistoryMask(uint32 length)
{
    const uint32 clamped = std::clamp(length, 1u, kMaxFlickerHistory);
    return (clamped == 16u) ? 0xFFFFu : ((1u << clamped) - 1u);
}

ShadingChangeConfig SanitizeShadingConfig(const ShadingChangeConfig& raw)
{
    ShadingChangeConfig cfg = raw;
    cfg.LuminanceFloor = std::max(kEpsilon, SanitizeNonNegative(cfg.LuminanceFloor, 0.02f));
    cfg.ChangeThresholdLow = SanitizeNonNegative(cfg.ChangeThresholdLow, 0.05f);
    cfg.ChangeThresholdHigh = std::max(cfg.ChangeThresholdLow + kEpsilon,
                                       SanitizeNonNegative(cfg.ChangeThresholdHigh, 0.25f));
    cfg.CoarseBlockWeight = Math::Clamp01(std::isfinite(cfg.CoarseBlockWeight) ? cfg.CoarseBlockWeight : 0.85f);
    cfg.FlickerHistoryLength = std::clamp(cfg.FlickerHistoryLength, 1u, kMaxFlickerHistory);
    cfg.FlickerTriggerThreshold = Math::Clamp01(std::isfinite(cfg.FlickerTriggerThreshold) ? cfg.FlickerTriggerThreshold : 0.25f);
    cfg.MaxFlickerDiscount = Math::Clamp01(std::isfinite(cfg.MaxFlickerDiscount) ? cfg.MaxFlickerDiscount : 0.85f);
    cfg.FlickerFlipThreshold = std::max(1u, cfg.FlickerFlipThreshold);
    return cfg;
}

TemporalDisocclusionConfig SanitizeDisocclusionConfig(const TemporalDisocclusionConfig& raw)
{
    TemporalDisocclusionConfig cfg = raw;
    cfg.DilationRadiusPass1 = std::min(cfg.DilationRadiusPass1, 4u);
    cfg.DilationRadiusPass2 = std::min(cfg.DilationRadiusPass2, 4u);
    cfg.AbsoluteDepthThreshold = SanitizeNonNegative(cfg.AbsoluteDepthThreshold, 0.05f);
    cfg.RelativeDepthThreshold = SanitizeNonNegative(cfg.RelativeDepthThreshold, 0.05f);
    cfg.SoftTransitionBand = SanitizeNonNegative(cfg.SoftTransitionBand, 0.0f);
    return cfg;
}

float32 ComputeBlockMeanLuminance(uint32 width,
                                  uint32 height,
                                  std::span<const float32> currentHalfLum,
                                  std::span<const float32> previousHalfLum,
                                  std::span<const Mathematics::Vector2> halfMotion,
                                  uint32 startX,
                                  uint32 startY,
                                  uint32 blockSize,
                                  float32& outPrevMean)
{
    const uint32 endX = std::min(startX + blockSize, width);
    const uint32 endY = std::min(startY + blockSize, height);
    const bool hasMotion = halfMotion.size() == static_cast<size_t>(width) * static_cast<size_t>(height);

    float64 sumCurr = 0.0;
    float64 sumPrev = 0.0;
    uint32 count = 0u;

    for (uint32 y = startY; y < endY; ++y)
    {
        for (uint32 x = startX; x < endX; ++x)
        {
            const size_t idx = static_cast<size_t>(y) * width + x;
            sumCurr += static_cast<float64>(SanitizeNonNegative(currentHalfLum[idx]));

            float32 prevX = static_cast<float32>(x);
            float32 prevY = static_cast<float32>(y);
            if (hasMotion)
            {
                const Mathematics::Vector2 m = SanitizeMotion(halfMotion[idx]);
                prevX += m.x;
                prevY += m.y;
            }

            const int32 clampedX = std::clamp(static_cast<int32>(std::lround(prevX)), 0, static_cast<int32>(width) - 1);
            const int32 clampedY = std::clamp(static_cast<int32>(std::lround(prevY)), 0, static_cast<int32>(height) - 1);
            const size_t prevIdx = static_cast<size_t>(clampedY) * width + static_cast<size_t>(clampedX);
            sumPrev += static_cast<float64>(SanitizeNonNegative(previousHalfLum[prevIdx]));
            ++count;
        }
    }

    if (count == 0u)
    {
        outPrevMean = 0.0f;
        return 0.0f;
    }

    const float64 invCount = 1.0 / static_cast<float64>(count);
    outPrevMean = static_cast<float32>(sumPrev * invCount);
    return static_cast<float32>(sumCurr * invCount);
}

void DilateDepthAndMotionPass(uint32 width,
                              uint32 height,
                              uint32 radius,
                              std::span<const float32> srcDepth,
                              std::span<const Mathematics::Vector2> srcMotion,
                              std::vector<float32>& dstDepth,
                              std::vector<Mathematics::Vector2>& dstMotion)
{
    const size_t total = static_cast<size_t>(width) * static_cast<size_t>(height);
    dstDepth.resize(total);
    dstMotion.resize(total);

    const int32 rad = static_cast<int32>(radius);
    const int32 maxX = static_cast<int32>(width) - 1;
    const int32 maxY = static_cast<int32>(height) - 1;

    for (uint32 y = 0u; y < height; ++y)
    {
        for (uint32 x = 0u; x < width; ++x)
        {
            const size_t centerIdx = static_cast<size_t>(y) * width + x;
            float32 bestDepth = srcDepth[centerIdx];
            Mathematics::Vector2 bestMotion = srcMotion[centerIdx];

            if (rad > 0)
            {
                const int32 minNy = std::max(0, static_cast<int32>(y) - rad);
                const int32 maxNy = std::min(maxY, static_cast<int32>(y) + rad);
                const int32 minNx = std::max(0, static_cast<int32>(x) - rad);
                const int32 maxNx = std::min(maxX, static_cast<int32>(x) + rad);

                for (int32 ny = minNy; ny <= maxNy; ++ny)
                {
                    const size_t rowBase = static_cast<size_t>(ny) * width;
                    for (int32 nx = minNx; nx <= maxNx; ++nx)
                    {
                        const size_t nIdx = rowBase + static_cast<size_t>(nx);
                        const float32 d = srcDepth[nIdx];
                        if (d < bestDepth)
                        {
                            bestDepth = d;
                            bestMotion = srcMotion[nIdx];
                        }
                    }
                }
            }

            dstDepth[centerIdx] = bestDepth;
            dstMotion[centerIdx] = bestMotion;
        }
    }
}

float32 EvaluateDepthMismatch(float32 difference,
                              float32 referenceDepth,
                              float32 absThreshold,
                              float32 relThreshold,
                              float32 softBand)
{
    if (!std::isfinite(difference))
        return 1.0f;

    const float32 ref = std::isfinite(referenceDepth) ? std::max(0.0f, referenceDepth) : 0.0f;
    const float32 tolerance = std::max(absThreshold, relThreshold * ref);
    if (difference <= tolerance)
        return 0.0f;
    if (softBand <= kEpsilon)
        return 1.0f;

    const float32 upper = tolerance * (1.0f + softBand);
    return Math::SmoothStep(tolerance, std::max(tolerance + kEpsilon, upper), difference);
}

} // namespace

float32 ComputeRec709Luminance(const ColorLinear& color)
{
    const float32 r = SanitizeNonNegative(color.r);
    const float32 g = SanitizeNonNegative(color.g);
    const float32 b = SanitizeNonNegative(color.b);
    return 0.2126f * r + 0.7152f * g + 0.0722f * b;
}

uint32 EncodeOrderedPositiveDepth(float32 linearDepth)
{
    if (!std::isfinite(linearDepth) || linearDepth <= 0.0f)
        return kPositiveInfBits;
    // IEEE-754 positive float bit representations preserve numerical order under uint32 comparison.
    return std::bit_cast<uint32>(linearDepth);
}

float32 DecodeOrderedPositiveDepth(uint32 orderedKey)
{
    if (orderedKey >= kPositiveInfBits)
        return std::numeric_limits<float32>::infinity();
    return std::bit_cast<float32>(orderedKey);
}

ShadingChangeDetector::ShadingChangeDetector(const ShadingChangeConfig& config)
    : m_Config(SanitizeShadingConfig(config))
{
}

void ShadingChangeDetector::SetConfig(const ShadingChangeConfig& config)
{
    m_Config = SanitizeShadingConfig(config);
}

void ShadingChangeDetector::ResetHistory()
{
    std::fill(m_History4x4.begin(), m_History4x4.end(), BlockHistory{});
    std::fill(m_History8x8.begin(), m_History8x8.end(), BlockHistory{});
}

void ShadingChangeDetector::EnsureHistoryBuffers(uint32 blocks4X,
                                                 uint32 blocks4Y,
                                                 uint32 blocks8X,
                                                 uint32 blocks8Y)
{
    if (m_Blocks4X != blocks4X || m_Blocks4Y != blocks4Y || m_Blocks8X != blocks8X || m_Blocks8Y != blocks8Y)
    {
        m_Blocks4X = blocks4X;
        m_Blocks4Y = blocks4Y;
        m_Blocks8X = blocks8X;
        m_Blocks8Y = blocks8Y;
        m_History4x4.assign(static_cast<size_t>(blocks4X) * static_cast<size_t>(blocks4Y), BlockHistory{});
        m_History8x8.assign(static_cast<size_t>(blocks8X) * static_cast<size_t>(blocks8Y), BlockHistory{});
    }
}

float32 ShadingChangeDetector::EvaluateAndUpdateBlock(BlockHistory& history,
                                                      float32 meanCurr,
                                                      float32 meanPrev) const
{
    const float32 delta = meanCurr - meanPrev;
    const float32 absDelta = std::abs(delta);
    const float32 denom = std::max(std::max(meanCurr, meanPrev), m_Config.LuminanceFloor);
    const float32 relDiff = absDelta / denom;

    const float32 rawChange = Math::SmoothStep(m_Config.ChangeThresholdLow,
                                               m_Config.ChangeThresholdHigh,
                                               relDiff);
    const bool triggered = rawChange >= m_Config.FlickerTriggerThreshold;
    const int8 currentSign = (relDiff > m_Config.ChangeThresholdLow) ? ((delta >= 0.0f) ? 1 : -1) : 0;
    const bool flipped = triggered && history.LastSign != 0 && currentSign != 0 && currentSign != history.LastSign;

    const uint32 mask = HistoryMask(m_Config.FlickerHistoryLength);
    const uint32 prevTriggerCount = CountSetBits16(static_cast<uint16>(history.TriggerBits & mask));
    const uint32 prevFlipCount = CountSetBits16(static_cast<uint16>(history.SignFlipBits & mask));

    // Discount recurring alternating alias flicker aggressively while allowing isolated real
    // lighting changes (zero prior flips and zero prior triggers) to pass unattenuated.
    const float32 flipRatio = Math::Clamp01(
        static_cast<float32>(prevFlipCount + (flipped ? 1u : 0u)) /
        static_cast<float32>(m_Config.FlickerFlipThreshold));
    const float32 repeatRatio = Math::Clamp01(
        static_cast<float32>(prevTriggerCount) /
        static_cast<float32>(std::max(1u, m_Config.FlickerHistoryLength)));

    const float32 flickerScore = Math::Clamp01(std::max(flipRatio, repeatRatio * 0.5f));
    const float32 discount = (triggered ? flickerScore : 0.0f) * m_Config.MaxFlickerDiscount;
    const float32 effectiveChange = Math::Clamp01(rawChange * (1.0f - discount));

    history.TriggerBits = static_cast<uint16>(((history.TriggerBits << 1u) | (triggered ? 1u : 0u)) & mask);
    history.SignFlipBits = static_cast<uint16>(((history.SignFlipBits << 1u) | (flipped ? 1u : 0u)) & mask);
    if (currentSign != 0)
        history.LastSign = currentSign;

    return effectiveChange;
}

ShadingChangeResult ShadingChangeDetector::Evaluate(uint32 fullWidth,
                                                    uint32 fullHeight,
                                                    std::span<const float32> currentLuminance,
                                                    std::span<const float32> previousLuminance,
                                                    std::span<const Mathematics::Vector2> motionVectors)
{
    ShadingChangeResult empty{};
    const size_t expectedFull = static_cast<size_t>(fullWidth) * static_cast<size_t>(fullHeight);
    if (fullWidth == 0u || fullHeight == 0u ||
        currentLuminance.size() != expectedFull ||
        previousLuminance.size() != expectedFull)
    {
        return empty;
    }

    const uint32 halfW = (fullWidth + 1u) / 2u;
    const uint32 halfH = (fullHeight + 1u) / 2u;
    const size_t halfCount = static_cast<size_t>(halfW) * static_cast<size_t>(halfH);
    const bool hasMotion = motionVectors.size() == expectedFull;

    std::vector<float32> currHalf(halfCount, 0.0f);
    std::vector<float32> prevHalf(halfCount, 0.0f);
    std::vector<Mathematics::Vector2> motionHalf;
    if (hasMotion)
        motionHalf.resize(halfCount);

    for (uint32 hy = 0u; hy < halfH; ++hy)
    {
        const uint32 fy0 = hy * 2u;
        const uint32 fy1 = std::min(fy0 + 1u, fullHeight - 1u);
        for (uint32 hx = 0u; hx < halfW; ++hx)
        {
            const uint32 fx0 = hx * 2u;
            const uint32 fx1 = std::min(fx0 + 1u, fullWidth - 1u);

            const size_t i00 = static_cast<size_t>(fy0) * fullWidth + fx0;
            const size_t i10 = static_cast<size_t>(fy0) * fullWidth + fx1;
            const size_t i01 = static_cast<size_t>(fy1) * fullWidth + fx0;
            const size_t i11 = static_cast<size_t>(fy1) * fullWidth + fx1;

            const size_t hIdx = static_cast<size_t>(hy) * halfW + hx;
            currHalf[hIdx] = 0.25f * (SanitizeNonNegative(currentLuminance[i00]) +
                                      SanitizeNonNegative(currentLuminance[i10]) +
                                      SanitizeNonNegative(currentLuminance[i01]) +
                                      SanitizeNonNegative(currentLuminance[i11]));
            prevHalf[hIdx] = 0.25f * (SanitizeNonNegative(previousLuminance[i00]) +
                                      SanitizeNonNegative(previousLuminance[i10]) +
                                      SanitizeNonNegative(previousLuminance[i01]) +
                                      SanitizeNonNegative(previousLuminance[i11]));
            if (hasMotion)
            {
                const Mathematics::Vector2 m =
                    (SanitizeMotion(motionVectors[i00]) +
                     SanitizeMotion(motionVectors[i10]) +
                     SanitizeMotion(motionVectors[i01]) +
                     SanitizeMotion(motionVectors[i11])) * 0.25f;
                // Convert pixel motion vector from full-res pixels into half-res pixels.
                motionHalf[hIdx] = m * 0.5f;
            }
        }
    }

    return EvaluateHalfRes(halfW, halfH, currHalf, prevHalf, motionHalf);
}

ShadingChangeResult ShadingChangeDetector::EvaluateHalfRes(uint32 halfWidth,
                                                           uint32 halfHeight,
                                                           std::span<const float32> currentHalfLuminance,
                                                           std::span<const float32> previousHalfLuminance,
                                                           std::span<const Mathematics::Vector2> halfResMotionVectors)
{
    ShadingChangeResult result{};
    const size_t halfCount = static_cast<size_t>(halfWidth) * static_cast<size_t>(halfHeight);
    if (halfWidth == 0u || halfHeight == 0u ||
        currentHalfLuminance.size() != halfCount ||
        previousHalfLuminance.size() != halfCount)
    {
        return result;
    }

    if (m_LastHalfWidth != halfWidth || m_LastHalfHeight != halfHeight)
    {
        m_LastHalfWidth = halfWidth;
        m_LastHalfHeight = halfHeight;
        ResetHistory();
    }

    const uint32 blocks4X = (halfWidth + 3u) / 4u;
    const uint32 blocks4Y = (halfHeight + 3u) / 4u;
    const uint32 blocks8X = (halfWidth + 7u) / 8u;
    const uint32 blocks8Y = (halfHeight + 7u) / 8u;
    EnsureHistoryBuffers(blocks4X, blocks4Y, blocks8X, blocks8Y);

    result.HalfWidth = halfWidth;
    result.HalfHeight = halfHeight;
    result.Blocks4x4X = blocks4X;
    result.Blocks4x4Y = blocks4Y;
    result.Blocks8x8X = blocks8X;
    result.Blocks8x8Y = blocks8Y;
    result.Block4x4Scores.resize(static_cast<size_t>(blocks4X) * static_cast<size_t>(blocks4Y));
    result.Block8x8Scores.resize(static_cast<size_t>(blocks8X) * static_cast<size_t>(blocks8Y));
    result.Mask.resize(halfCount);

    for (uint32 by = 0u; by < blocks4Y; ++by)
    {
        for (uint32 bx = 0u; bx < blocks4X; ++bx)
        {
            float32 prevMean = 0.0f;
            const float32 currMean = ComputeBlockMeanLuminance(halfWidth,
                                                               halfHeight,
                                                               currentHalfLuminance,
                                                               previousHalfLuminance,
                                                               halfResMotionVectors,
                                                               bx * 4u,
                                                               by * 4u,
                                                               4u,
                                                               prevMean);
            const size_t bIdx = static_cast<size_t>(by) * blocks4X + bx;
            result.Block4x4Scores[bIdx] = EvaluateAndUpdateBlock(m_History4x4[bIdx], currMean, prevMean);
        }
    }

    for (uint32 by = 0u; by < blocks8Y; ++by)
    {
        for (uint32 bx = 0u; bx < blocks8X; ++bx)
        {
            float32 prevMean = 0.0f;
            const float32 currMean = ComputeBlockMeanLuminance(halfWidth,
                                                               halfHeight,
                                                               currentHalfLuminance,
                                                               previousHalfLuminance,
                                                               halfResMotionVectors,
                                                               bx * 8u,
                                                               by * 8u,
                                                               8u,
                                                               prevMean);
            const size_t bIdx = static_cast<size_t>(by) * blocks8X + bx;
            result.Block8x8Scores[bIdx] = EvaluateAndUpdateBlock(m_History8x8[bIdx], currMean, prevMean);
        }
    }

    uint64 changedCount = 0u;
    for (uint32 y = 0u; y < halfHeight; ++y)
    {
        const uint32 b4Y = y / 4u;
        const uint32 b8Y = y / 8u;
        for (uint32 x = 0u; x < halfWidth; ++x)
        {
            const uint32 b4X = x / 4u;
            const uint32 b8X = x / 8u;
            const float32 s4 = result.Block4x4Scores[static_cast<size_t>(b4Y) * blocks4X + b4X];
            const float32 s8 = result.Block8x8Scores[static_cast<size_t>(b8Y) * blocks8X + b8X];
            const float32 combined = Math::Clamp01(std::max(s4, s8 * m_Config.CoarseBlockWeight));
            result.Mask[static_cast<size_t>(y) * halfWidth + x] = combined;
            if (combined > 0.5f)
                ++changedCount;
        }
    }

    result.ChangedPixelRatio = halfCount > 0u
        ? static_cast<float32>(static_cast<float64>(changedCount) / static_cast<float64>(halfCount))
        : 0.0f;
    return result;
}

float32 ShadingChangeDetector::SampleMaskForFullResPixel(const ShadingChangeResult& result,
                                                         uint32 fullX,
                                                         uint32 fullY,
                                                         uint32 fullWidth,
                                                         uint32 fullHeight)
{
    if (result.HalfWidth == 0u || result.HalfHeight == 0u || fullWidth == 0u || fullHeight == 0u ||
        result.Mask.size() != static_cast<size_t>(result.HalfWidth) * static_cast<size_t>(result.HalfHeight))
    {
        return 0.0f;
    }

    const float32 u = (static_cast<float32>(std::min(fullX, fullWidth - 1u)) + 0.5f) /
                      static_cast<float32>(fullWidth);
    const float32 v = (static_cast<float32>(std::min(fullY, fullHeight - 1u)) + 0.5f) /
                      static_cast<float32>(fullHeight);

    const float32 hx = std::clamp(u * static_cast<float32>(result.HalfWidth) - 0.5f,
                                  0.0f,
                                  static_cast<float32>(result.HalfWidth - 1u));
    const float32 hy = std::clamp(v * static_cast<float32>(result.HalfHeight) - 0.5f,
                                  0.0f,
                                  static_cast<float32>(result.HalfHeight - 1u));

    const uint32 x0 = static_cast<uint32>(hx);
    const uint32 y0 = static_cast<uint32>(hy);
    const uint32 x1 = std::min(x0 + 1u, result.HalfWidth - 1u);
    const uint32 y1 = std::min(y0 + 1u, result.HalfHeight - 1u);
    const float32 fx = hx - static_cast<float32>(x0);
    const float32 fy = hy - static_cast<float32>(y0);

    const float32 m00 = result.Mask[static_cast<size_t>(y0) * result.HalfWidth + x0];
    const float32 m10 = result.Mask[static_cast<size_t>(y0) * result.HalfWidth + x1];
    const float32 m01 = result.Mask[static_cast<size_t>(y1) * result.HalfWidth + x0];
    const float32 m11 = result.Mask[static_cast<size_t>(y1) * result.HalfWidth + x1];

    return Math::Clamp01(Math::Lerp(Math::Lerp(m00, m10, fx), Math::Lerp(m01, m11, fx), fy));
}

TemporalDisocclusionDetector::TemporalDisocclusionDetector(const TemporalDisocclusionConfig& config)
    : m_Config(SanitizeDisocclusionConfig(config))
{
}

void TemporalDisocclusionDetector::SetConfig(const TemporalDisocclusionConfig& config)
{
    m_Config = SanitizeDisocclusionConfig(config);
}

TemporalDisocclusionResult TemporalDisocclusionDetector::Evaluate(uint32 width,
                                                                  uint32 height,
                                                                  std::span<const float32> currentDepth,
                                                                  std::span<const float32> previousDepth,
                                                                  std::span<const Mathematics::Vector2> motionVectors) const
{
    TemporalDisocclusionResult result{};
    const size_t total = static_cast<size_t>(width) * static_cast<size_t>(height);
    if (width == 0u || height == 0u ||
        currentDepth.size() != total ||
        previousDepth.size() != total ||
        motionVectors.size() != total)
    {
        return result;
    }

    std::vector<float32> sanitizedCurr(total);
    std::vector<float32> sanitizedPrev(total);
    std::vector<Mathematics::Vector2> sanitizedMotion(total);
    for (size_t i = 0; i < total; ++i)
    {
        sanitizedCurr[i] = SanitizeDepth(currentDepth[i]);
        sanitizedPrev[i] = SanitizeDepth(previousDepth[i]);
        sanitizedMotion[i] = SanitizeMotion(motionVectors[i]);
    }

    // 2-pass minimum-depth dilation propagating foreground depth and motion across silhouettes.
    std::vector<float32> dilatedDepth1;
    std::vector<Mathematics::Vector2> dilatedMotion1;
    DilateDepthAndMotionPass(width, height, m_Config.DilationRadiusPass1,
                             sanitizedCurr, sanitizedMotion,
                             dilatedDepth1, dilatedMotion1);

    std::vector<float32> dilatedDepth2;
    std::vector<Mathematics::Vector2> dilatedMotion2;
    DilateDepthAndMotionPass(width, height, m_Config.DilationRadiusPass2,
                             dilatedDepth1, dilatedMotion1,
                             dilatedDepth2, dilatedMotion2);

    // Backward scatter of current depth to previous-frame positions using minimum-depth atomic ordering.
    std::unique_ptr<std::atomic<uint32>[]> scatterOrdered = std::make_unique<std::atomic<uint32>[]>(total);
    for (size_t i = 0; i < total; ++i)
        scatterOrdered[i].store(kPositiveInfBits, std::memory_order_relaxed);

    auto atomicMinDepth = [&scatterOrdered](size_t targetIdx, float32 depth) {
        const uint32 key = EncodeOrderedPositiveDepth(depth);
        uint32 expected = scatterOrdered[targetIdx].load(std::memory_order_relaxed);
        while (key < expected &&
               !scatterOrdered[targetIdx].compare_exchange_weak(expected, key, std::memory_order_relaxed))
        {
        }
    };

    const int32 wInt = static_cast<int32>(width);
    const int32 hInt = static_cast<int32>(height);

    for (uint32 y = 0u; y < height; ++y)
    {
        for (uint32 x = 0u; x < width; ++x)
        {
            const size_t idx = static_cast<size_t>(y) * width + x;
            const float32 depth = sanitizedCurr[idx];
            if (!std::isfinite(depth))
                continue;

            // Scatter exact depth along the pixel's own motion vector.
            const Mathematics::Vector2 rawM = sanitizedMotion[idx];
            const int32 rawPx = static_cast<int32>(std::lround(static_cast<float32>(x) + rawM.x));
            const int32 rawPy = static_cast<int32>(std::lround(static_cast<float32>(y) + rawM.y));
            if (rawPx >= 0 && rawPx < wInt && rawPy >= 0 && rawPy < hInt)
                atomicMinDepth(static_cast<size_t>(rawPy) * width + static_cast<size_t>(rawPx), depth);

            // Also scatter along the 2-pass dilated motion vector so moving silhouettes claim
            // their vacated previous-frame neighborhood cleanly.
            const Mathematics::Vector2 dilM = dilatedMotion2[idx];
            const int32 dilPx = static_cast<int32>(std::lround(static_cast<float32>(x) + dilM.x));
            const int32 dilPy = static_cast<int32>(std::lround(static_cast<float32>(y) + dilM.y));
            if ((dilPx != rawPx || dilPy != rawPy) && dilPx >= 0 && dilPx < wInt && dilPy >= 0 && dilPy < hInt)
                atomicMinDepth(static_cast<size_t>(dilPy) * width + static_cast<size_t>(dilPx), depth);
        }
    }

    std::vector<float32> scatteredMinDepth(total);
    for (size_t i = 0; i < total; ++i)
        scatteredMinDepth[i] = DecodeOrderedPositiveDepth(scatterOrdered[i].load(std::memory_order_relaxed));

    // Gather comparison producing the per-pixel disocclusion mask.
    result.Width = width;
    result.Height = height;
    result.Mask.assign(total, 0.0f);

    uint64 disoccludedCount = 0u;
    for (uint32 y = 0u; y < height; ++y)
    {
        for (uint32 x = 0u; x < width; ++x)
        {
            const size_t idx = static_cast<size_t>(y) * width + x;
            const float32 currD = sanitizedCurr[idx];
            const Mathematics::Vector2 m = sanitizedMotion[idx];
            const int32 prevX = static_cast<int32>(std::lround(static_cast<float32>(x) + m.x));
            const int32 prevY = static_cast<int32>(std::lround(static_cast<float32>(y) + m.y));

            if (prevX < 0 || prevX >= wInt || prevY < 0 || prevY >= hInt || !std::isfinite(currD))
            {
                result.Mask[idx] = 1.0f;
                ++disoccludedCount;
                continue;
            }

            const size_t prevIdx = static_cast<size_t>(prevY) * width + static_cast<size_t>(prevX);
            const float32 prevD = sanitizedPrev[prevIdx];
            if (!std::isfinite(prevD))
            {
                result.Mask[idx] = 1.0f;
                ++disoccludedCount;
                continue;
            }

            const float32 prevDiff = std::abs(currD - prevD);
            const float32 prevScore = EvaluateDepthMismatch(prevDiff,
                                                            std::min(currD, prevD),
                                                            m_Config.AbsoluteDepthThreshold,
                                                            m_Config.RelativeDepthThreshold,
                                                            m_Config.SoftTransitionBand);

            float32 scatterScore = 0.0f;
            if (m_Config.EnableScatterCheck)
            {
                const float32 scatD = scatteredMinDepth[prevIdx];
                if (!std::isfinite(scatD))
                {
                    scatterScore = 1.0f;
                }
                else if (currD > scatD)
                {
                    scatterScore = EvaluateDepthMismatch(currD - scatD,
                                                         scatD,
                                                         m_Config.AbsoluteDepthThreshold,
                                                         m_Config.RelativeDepthThreshold,
                                                         m_Config.SoftTransitionBand);
                }
            }

            const float32 finalMask = Math::Clamp01(std::max(prevScore, scatterScore));
            result.Mask[idx] = finalMask;
            if (finalMask > 0.5f)
                ++disoccludedCount;
        }
    }

    result.DisoccludedPixelCount = disoccludedCount;
    if (m_Config.CaptureIntermediateBuffers)
    {
        result.DilatedDepth = std::move(dilatedDepth2);
        result.DilatedMotion = std::move(dilatedMotion2);
        result.ScatteredMinDepth = std::move(scatteredMinDepth);
    }

    return result;
}

} // namespace GameEngine::Rendering
