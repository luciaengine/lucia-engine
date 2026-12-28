#include "Sequencer/ShutterBlurAccumulator.h"

#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <numbers>

namespace GameEngine::Sequencer
{
namespace
{

constexpr double kMinShutterAngleDegrees = 0.0;
constexpr double kMaxShutterAngleDegrees = 360.0;
constexpr double kPqMaxNits = 10000.0;
constexpr double kPqM1 = 2610.0 / 16384.0;
constexpr double kPqM2 = (2523.0 / 4096.0) * 128.0;
constexpr double kPqC1 = 3424.0 / 4096.0;
constexpr double kPqC2 = (2413.0 / 4096.0) * 32.0;
constexpr double kPqC3 = (2392.0 / 4096.0) * 32.0;

static_assert(sizeof(ColorLinear) == 4u * sizeof(float));

void SetError(std::string* outError, const std::string& message)
{
    if (outError != nullptr)
    {
        *outError = message;
    }
}

uint32_t MixHash(uint32_t state)
{
    state += 0x9E3779B9u;
    state = (state ^ (state >> 16u)) * 0x85EBCA6Bu;
    state = (state ^ (state >> 13u)) * 0xC2B2AE35u;
    return state ^ (state >> 16u);
}

float HashToUnitFloat(uint32_t hashValue)
{
    // Retain the top 24 bits for exact IEEE-754 float32 spacing in [0.0, 1.0).
    constexpr float kInvTwoPow24 = 1.0f / 16777216.0f;
    return static_cast<float>(hashValue >> 8u) * kInvTwoPow24;
}

float SanitizeFinite(float value)
{
    return std::isfinite(value) ? value : 0.0f;
}

float ComputeMotionMask(const ShutterDitherSettings& dither,
                        std::span<const Mathematics::Vector2> motionPixels,
                        std::size_t pixelIndex)
{
    if (!dither.Enabled || dither.AmplitudeLsb <= 0.0f)
    {
        return 0.0f;
    }
    if (!dither.MotionMasked)
    {
        return 1.0f;
    }
    if (motionPixels.empty())
    {
        return 0.0f;
    }

    const Mathematics::Vector2 velocity = motionPixels[pixelIndex];
    const float speed = std::isfinite(velocity.x) && std::isfinite(velocity.y) ? velocity.Length() : 0.0f;
    if (speed <= dither.MotionThreshold)
    {
        return 0.0f;
    }
    if (dither.MotionFullScale <= dither.MotionThreshold)
    {
        return 1.0f;
    }
    return Math::SmoothStep(dither.MotionThreshold, dither.MotionFullScale, speed);
}

uint8_t QuantizeToByte(float normalizedValue)
{
    const float clamped = Math::Clamp01(SanitizeFinite(normalizedValue));
    return static_cast<uint8_t>(std::lround(clamped * 255.0f));
}

uint32_t QuantizeTo10Bit(float normalizedValue)
{
    const float clamped = Math::Clamp01(SanitizeFinite(normalizedValue));
    return static_cast<uint32_t>(std::lround(clamped * 1023.0f));
}

uint32_t QuantizeTo2Bit(float normalizedValue)
{
    const float clamped = Math::Clamp01(SanitizeFinite(normalizedValue));
    return static_cast<uint32_t>(std::lround(clamped * 3.0f));
}

bool ValidateDitherAndMotion(const ShutterBlurConfig& config,
                             const ShutterDitherSettings& dither,
                             std::span<const Mathematics::Vector2> motionPixels,
                             std::string* outError)
{
    if (!std::isfinite(dither.AmplitudeLsb) || dither.AmplitudeLsb < 0.0f)
    {
        SetError(outError, "Dither AmplitudeLsb must be finite and non-negative");
        return false;
    }
    if (!std::isfinite(dither.MotionThreshold) || dither.MotionThreshold < 0.0f)
    {
        SetError(outError, "Dither MotionThreshold must be finite and non-negative");
        return false;
    }
    if (!std::isfinite(dither.MotionFullScale) || dither.MotionFullScale < 0.0f)
    {
        SetError(outError, "Dither MotionFullScale must be finite and non-negative");
        return false;
    }
    const std::size_t expectedPixels = static_cast<std::size_t>(config.Width) * static_cast<std::size_t>(config.Height);
    if (!motionPixels.empty() && motionPixels.size() != expectedPixels)
    {
        SetError(outError, "Motion buffer element count does not match accumulator pixel count");
        return false;
    }
    return true;
}

ColorLinear LinearRec709ToRec2020(const ColorLinear& source)
{
    // ITU-R BT.2087 linear Rec.709 (D65) -> Rec.2020 (D65) gamut conversion matrix.
    const double red = static_cast<double>(std::max(0.0f, SanitizeFinite(source.r)));
    const double green = static_cast<double>(std::max(0.0f, SanitizeFinite(source.g)));
    const double blue = static_cast<double>(std::max(0.0f, SanitizeFinite(source.b)));
    return ColorLinear(
        static_cast<float>(0.6274039 * red + 0.3292830 * green + 0.0433131 * blue),
        static_cast<float>(0.0690973 * red + 0.9195404 * green + 0.0113623 * blue),
        static_cast<float>(0.0163914 * red + 0.0880133 * green + 0.8955953 * blue),
        SanitizeFinite(source.a));
}

} // namespace

std::vector<float> ComputeNormalizedHannWeights(uint32_t tapCount)
{
    std::vector<float> weights;
    if (tapCount == 0u || tapCount > kMaxShutterTapCount)
    {
        return weights;
    }
    if (tapCount == 1u)
    {
        weights.push_back(1.0f);
        return weights;
    }

    // Midpoint-sampled Hann window keeps every tap strictly positive, even for tapCount == 2.
    std::vector<double> doubleWeights;
    doubleWeights.reserve(tapCount);
    double weightSum = 0.0;
    const double twoPi = 2.0 * std::numbers::pi_v<double>;
    const double invTapCount = 1.0 / static_cast<double>(tapCount);
    for (uint32_t tapIndex = 0u; tapIndex < tapCount; ++tapIndex)
    {
        const double unitPosition = (static_cast<double>(tapIndex) + 0.5) * invTapCount;
        const double weight = 0.5 * (1.0 - std::cos(twoPi * unitPosition));
        doubleWeights.push_back(weight);
        weightSum += weight;
    }

    weights.reserve(tapCount);
    const double invSum = 1.0 / weightSum;
    for (const double weight : doubleWeights)
    {
        weights.push_back(static_cast<float>(weight * invSum));
    }
    return weights;
}

std::vector<float> ComputeShutterTimeOffsets(float shutterAngleDegrees, uint32_t tapCount)
{
    std::vector<float> offsets;
    if (tapCount == 0u || tapCount > kMaxShutterTapCount || !std::isfinite(shutterAngleDegrees))
    {
        return offsets;
    }
    const double angle = static_cast<double>(shutterAngleDegrees);
    if (angle < kMinShutterAngleDegrees || angle > kMaxShutterAngleDegrees)
    {
        return offsets;
    }

    offsets.reserve(tapCount);
    if (tapCount == 1u || angle == 0.0)
    {
        offsets.assign(tapCount, 0.0f);
        return offsets;
    }

    const double shutterFraction = angle / kMaxShutterAngleDegrees;
    const double invTapCount = 1.0 / static_cast<double>(tapCount);
    for (uint32_t tapIndex = 0u; tapIndex < tapCount; ++tapIndex)
    {
        const double centeredUnit = (static_cast<double>(tapIndex) + 0.5) * invTapCount - 0.5;
        offsets.push_back(static_cast<float>(centeredUnit * shutterFraction));
    }
    return offsets;
}

float EncodePqFromNits(double luminanceNits)
{
    if (!std::isfinite(luminanceNits) || luminanceNits <= 0.0)
    {
        return 0.0f;
    }
    const double normalizedLuminance = std::clamp(luminanceNits / kPqMaxNits, 0.0, 1.0);
    const double luminancePow = std::pow(normalizedLuminance, kPqM1);
    const double numerator = kPqC1 + kPqC2 * luminancePow;
    const double denominator = 1.0 + kPqC3 * luminancePow;
    return static_cast<float>(std::clamp(std::pow(numerator / denominator, kPqM2), 0.0, 1.0));
}

float SampleTpdfNoise(uint32_t pixelX, uint32_t pixelY, uint32_t channelIndex, uint32_t frameSeed)
{
    const uint32_t coordHash = MixHash(pixelX ^ MixHash(pixelY + 0x27D4EB2Fu));
    const uint32_t baseState = MixHash(coordHash ^ MixHash(channelIndex + 0x165667B1u) ^ MixHash(frameSeed));
    const uint32_t firstSample = MixHash(baseState ^ 0x68E31DA4u);
    const uint32_t secondSample = MixHash(baseState ^ 0xB5297A4Du);
    return HashToUnitFloat(firstSample) - HashToUnitFloat(secondSample);
}

bool ShutterBlurAccumulator::Configure(const ShutterBlurConfig& config, std::string* outError)
{
    m_Configured = false;
    if (config.Width == 0u || config.Height == 0u)
    {
        SetError(outError, "ShutterBlurAccumulator dimensions must both be non-zero");
        return false;
    }
    const uint64_t pixelCount64 = static_cast<uint64_t>(config.Width) * static_cast<uint64_t>(config.Height);
    if (pixelCount64 > static_cast<uint64_t>(std::numeric_limits<std::size_t>::max() / sizeof(ColorLinear)))
    {
        SetError(outError, "ShutterBlurAccumulator dimensions overflow allocation size");
        return false;
    }
    if (!std::isfinite(config.ShutterAngleDegrees) ||
        static_cast<double>(config.ShutterAngleDegrees) < kMinShutterAngleDegrees ||
        static_cast<double>(config.ShutterAngleDegrees) > kMaxShutterAngleDegrees)
    {
        SetError(outError, "ShutterAngleDegrees must be finite and within [0, 360]");
        return false;
    }
    if (config.TapCount == 0u || config.TapCount > kMaxShutterTapCount)
    {
        SetError(outError, "TapCount must be within [1, 256]");
        return false;
    }

    m_Config = config;
    m_Weights = ComputeNormalizedHannWeights(config.TapCount);
    m_TimeOffsets = ComputeShutterTimeOffsets(config.ShutterAngleDegrees, config.TapCount);
    m_AccumBuffer.assign(static_cast<std::size_t>(pixelCount64), ColorLinear(0.0f, 0.0f, 0.0f, 0.0f));
    m_TapReceived.assign(config.TapCount, 0u);
    m_AccumulatedWeightSum = 0.0;
    m_AccumulatedTapCount = 0u;
    m_Configured = true;
    return true;
}

void ShutterBlurAccumulator::Reset()
{
    if (!m_Configured)
    {
        return;
    }
    std::fill(m_AccumBuffer.begin(), m_AccumBuffer.end(), ColorLinear(0.0f, 0.0f, 0.0f, 0.0f));
    std::fill(m_TapReceived.begin(), m_TapReceived.end(), static_cast<uint8_t>(0u));
    m_AccumulatedWeightSum = 0.0;
    m_AccumulatedTapCount = 0u;
}

bool ShutterBlurAccumulator::AccumulateTap(uint32_t tapIndex,
                                           std::span<const ColorLinear> tapPixels,
                                           std::string* outError)
{
    if (!m_Configured)
    {
        SetError(outError, "ShutterBlurAccumulator is not configured");
        return false;
    }
    if (tapIndex >= m_Config.TapCount)
    {
        SetError(outError, "Tap index is out of range");
        return false;
    }
    if (m_TapReceived[tapIndex] != 0u)
    {
        SetError(outError, "Tap index has already been accumulated for this frame");
        return false;
    }
    if (tapPixels.size() != m_AccumBuffer.size())
    {
        SetError(outError, "Tap pixel span size does not match accumulator pixel count");
        return false;
    }

    const float weight = m_Weights[tapIndex];
    const std::size_t pixelCount = m_AccumBuffer.size();
    for (std::size_t pixelIndex = 0u; pixelIndex < pixelCount; ++pixelIndex)
    {
        const ColorLinear& sample = tapPixels[pixelIndex];
        ColorLinear& dst = m_AccumBuffer[pixelIndex];
        dst.r += SanitizeFinite(sample.r) * weight;
        dst.g += SanitizeFinite(sample.g) * weight;
        dst.b += SanitizeFinite(sample.b) * weight;
        dst.a += SanitizeFinite(sample.a) * weight;
    }

    m_TapReceived[tapIndex] = 1u;
    m_AccumulatedWeightSum += static_cast<double>(weight);
    ++m_AccumulatedTapCount;
    return true;
}

bool ShutterBlurAccumulator::ResolveLinear(std::vector<ColorLinear>& outPixels, std::string* outError) const
{
    if (!m_Configured)
    {
        SetError(outError, "ShutterBlurAccumulator is not configured");
        return false;
    }
    if (m_AccumulatedTapCount == 0u || m_AccumulatedWeightSum <= 0.0)
    {
        SetError(outError, "No shutter taps have been accumulated");
        return false;
    }

    const std::size_t pixelCount = m_AccumBuffer.size();
    outPixels.resize(pixelCount);
    const float invWeight = static_cast<float>(1.0 / m_AccumulatedWeightSum);
    for (std::size_t pixelIndex = 0u; pixelIndex < pixelCount; ++pixelIndex)
    {
        const ColorLinear& accum = m_AccumBuffer[pixelIndex];
        outPixels[pixelIndex] = ColorLinear(
            accum.r * invWeight,
            accum.g * invWeight,
            accum.b * invWeight,
            accum.a * invWeight);
    }
    return true;
}

bool ShutterBlurAccumulator::ResolveToSrgb8(const ShutterDitherSettings& dither,
                                            std::span<const Mathematics::Vector2> motionPixels,
                                            std::vector<uint8_t>& outRgba8,
                                            std::string* outError) const
{
    if (!m_Configured)
    {
        SetError(outError, "ShutterBlurAccumulator is not configured");
        return false;
    }
    if (!ValidateDitherAndMotion(m_Config, dither, motionPixels, outError))
    {
        return false;
    }

    std::vector<ColorLinear> linearPixels;
    if (!ResolveLinear(linearPixels, outError))
    {
        return false;
    }

    constexpr float kLsb8Bit = 1.0f / 255.0f;
    const std::size_t pixelCount = linearPixels.size();
    outRgba8.resize(pixelCount * 4u);
    const float ditherScale = dither.AmplitudeLsb * kLsb8Bit;
    const uint32_t width = m_Config.Width;

    for (std::size_t pixelIndex = 0u; pixelIndex < pixelCount; ++pixelIndex)
    {
        const ColorSRGB srgb = linearPixels[pixelIndex].ToSRGB();
        const float mask = ComputeMotionMask(dither, motionPixels, pixelIndex);
        const float scaledAmplitude = ditherScale * mask;

        float ditherRed = 0.0f;
        float ditherGreen = 0.0f;
        float ditherBlue = 0.0f;
        if (scaledAmplitude > 0.0f)
        {
            const uint32_t pixelX = static_cast<uint32_t>(pixelIndex % width);
            const uint32_t pixelY = static_cast<uint32_t>(pixelIndex / width);
            ditherRed = SampleTpdfNoise(pixelX, pixelY, 0u, dither.FrameSeed) * scaledAmplitude;
            ditherGreen = SampleTpdfNoise(pixelX, pixelY, 1u, dither.FrameSeed) * scaledAmplitude;
            ditherBlue = SampleTpdfNoise(pixelX, pixelY, 2u, dither.FrameSeed) * scaledAmplitude;
        }

        const std::size_t byteOffset = pixelIndex * 4u;
        outRgba8[byteOffset + 0u] = QuantizeToByte(srgb.r + ditherRed);
        outRgba8[byteOffset + 1u] = QuantizeToByte(srgb.g + ditherGreen);
        outRgba8[byteOffset + 2u] = QuantizeToByte(srgb.b + ditherBlue);
        outRgba8[byteOffset + 3u] = QuantizeToByte(srgb.a);
    }
    return true;
}

bool ShutterBlurAccumulator::ResolveToPq10Bit(const Pq10BitPackOptions& options,
                                              std::span<const Mathematics::Vector2> motionPixels,
                                              std::vector<uint32_t>& outRgb10A2,
                                              std::string* outError) const
{
    if (!m_Configured)
    {
        SetError(outError, "ShutterBlurAccumulator is not configured");
        return false;
    }
    if (!std::isfinite(options.PaperWhiteNits) || options.PaperWhiteNits <= 0.0f)
    {
        SetError(outError, "PaperWhiteNits must be finite and positive");
        return false;
    }
    if (!ValidateDitherAndMotion(m_Config, options.Dither, motionPixels, outError))
    {
        return false;
    }

    std::vector<ColorLinear> linearPixels;
    if (!ResolveLinear(linearPixels, outError))
    {
        return false;
    }

    constexpr float kLsb10Bit = 1.0f / 1023.0f;
    const std::size_t pixelCount = linearPixels.size();
    outRgb10A2.resize(pixelCount);
    const float ditherScale = options.Dither.AmplitudeLsb * kLsb10Bit;
    const double paperWhiteNits = static_cast<double>(options.PaperWhiteNits);
    const uint32_t width = m_Config.Width;

    for (std::size_t pixelIndex = 0u; pixelIndex < pixelCount; ++pixelIndex)
    {
        const ColorLinear gamutLinear = options.ConvertRec709ToRec2020
            ? LinearRec709ToRec2020(linearPixels[pixelIndex])
            : linearPixels[pixelIndex];

        const float pqRed = EncodePqFromNits(static_cast<double>(std::max(0.0f, SanitizeFinite(gamutLinear.r))) * paperWhiteNits);
        const float pqGreen = EncodePqFromNits(static_cast<double>(std::max(0.0f, SanitizeFinite(gamutLinear.g))) * paperWhiteNits);
        const float pqBlue = EncodePqFromNits(static_cast<double>(std::max(0.0f, SanitizeFinite(gamutLinear.b))) * paperWhiteNits);

        const float mask = ComputeMotionMask(options.Dither, motionPixels, pixelIndex);
        const float scaledAmplitude = ditherScale * mask;

        float ditherRed = 0.0f;
        float ditherGreen = 0.0f;
        float ditherBlue = 0.0f;
        if (scaledAmplitude > 0.0f)
        {
            const uint32_t pixelX = static_cast<uint32_t>(pixelIndex % width);
            const uint32_t pixelY = static_cast<uint32_t>(pixelIndex / width);
            ditherRed = SampleTpdfNoise(pixelX, pixelY, 0u, options.Dither.FrameSeed) * scaledAmplitude;
            ditherGreen = SampleTpdfNoise(pixelX, pixelY, 1u, options.Dither.FrameSeed) * scaledAmplitude;
            ditherBlue = SampleTpdfNoise(pixelX, pixelY, 2u, options.Dither.FrameSeed) * scaledAmplitude;
        }

        // Matches VideoPixelFormat::RGB10A2 (A2B10G10R10: R in low 10 bits, A in top 2 bits).
        const uint32_t red10 = QuantizeTo10Bit(pqRed + ditherRed);
        const uint32_t green10 = QuantizeTo10Bit(pqGreen + ditherGreen);
        const uint32_t blue10 = QuantizeTo10Bit(pqBlue + ditherBlue);
        const uint32_t alpha2 = QuantizeTo2Bit(gamutLinear.a);
        outRgb10A2[pixelIndex] = (alpha2 << 30u) | (blue10 << 20u) | (green10 << 10u) | red10;
    }
    return true;
}

} // namespace GameEngine::Sequencer
