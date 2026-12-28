#pragma once

#include "Mathematics/Vector2.h"
#include "Types/Color.h"

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace GameEngine::Sequencer
{

/// Maximum number of temporal sub-frame shutter taps accepted by ShutterBlurAccumulator.
inline constexpr uint32_t kMaxShutterTapCount = 256u;

/// Configuration for a multi-tap Hann-weighted RGBA32F shutter-blur accumulator.
struct ShutterBlurConfig
{
    uint32_t Width = 0u;
    uint32_t Height = 0u;
    /// Shutter opening angle in degrees, clamped/validated in [0.0, 360.0].
    /// A value of 0.0 collapses all tap offsets to the frame center (instantaneous shutter).
    float ShutterAngleDegrees = 180.0f;
    /// Number of sub-frame temporal taps in [1, kMaxShutterTapCount].
    uint32_t TapCount = 9u;
};

/// Parameters controlling motion-masked triangular probability density function (TPDF) dither
/// applied during quantized output packing.
struct ShutterDitherSettings
{
    /// When false, output packing performs plain nearest-level quantization with no dither.
    bool Enabled = true;
    /// Dither peak amplitude in units of destination LSB (1.0 adds TPDF noise in (-1, +1) LSB).
    float AmplitudeLsb = 1.0f;
    /// When true, static pixels whose motion speed is at or below MotionThreshold receive zero dither.
    bool MotionMasked = true;
    /// Motion speed below or equal to this value yields a zero dither mask when MotionMasked is true.
    float MotionThreshold = 0.01f;
    /// Motion speed at or above this value yields a full (1.0) dither mask when MotionMasked is true.
    float MotionFullScale = 1.0f;
    /// Deterministic per-frame seed decorrelating the spatial dither field across frames.
    uint32_t FrameSeed = 0u;
};

/// Parameters for SMPTE ST 2084 (PQ) 10-bit output packing into A2B10G10R10 words.
struct Pq10BitPackOptions
{
    /// Scene-linear value 1.0 maps to this luminance in cd/m^2 (nits) before ST 2084 encoding.
    float PaperWhiteNits = 203.0f;
    /// Converts linear Rec.709/sRGB primaries to linear Rec.2020 primaries before PQ encoding.
    bool ConvertRec709ToRec2020 = true;
    ShutterDitherSettings Dither{};
};

/// Computes exact normalized midpoint-sampled Hann window weights for `tapCount` sub-frame taps.
/// Every weight is strictly positive and sums to 1.0 (accumulated in double precision).
/// Returns an empty vector when `tapCount` is 0 or exceeds `kMaxShutterTapCount`.
std::vector<float> ComputeNormalizedHannWeights(uint32_t tapCount);

/// Computes normalized frame-interval time offsets centered around 0.0 for `shutterAngleDegrees`
/// in [0.0, 360.0] across `tapCount` taps. For 0 degrees every offset is 0.0.
/// Returns an empty vector when parameters are out of range or non-finite.
std::vector<float> ComputeShutterTimeOffsets(float shutterAngleDegrees, uint32_t tapCount);

/// Evaluates the SMPTE ST 2084 (PQ) opto-electronic transfer function for absolute luminance in nits,
/// clamped to [0.0, 10000.0]. Returns a normalized PQ code value in [0.0, 1.0].
float EncodePqFromNits(double luminanceNits);

/// Evaluates a deterministic zero-mean TPDF sample in (-1.0, +1.0) for pixel, channel, and frame seed.
float SampleTpdfNoise(uint32_t pixelX, uint32_t pixelY, uint32_t channelIndex, uint32_t frameSeed);

/// Accumulates multiple sub-frame linear RGBA32F taps with normalized Hann weights and packs
/// the resolved linear frame into linear RGBA32F, dithered sRGB8 RGBA, or 10-bit PQ (RGB10A2).
/// Thread affinity: single-writer per instance; const accessors are safe for concurrent reads.
class ShutterBlurAccumulator
{
public:
    ShutterBlurAccumulator() = default;
    ~ShutterBlurAccumulator() = default;

    ShutterBlurAccumulator(const ShutterBlurAccumulator&) = delete;
    ShutterBlurAccumulator& operator=(const ShutterBlurAccumulator&) = delete;
    ShutterBlurAccumulator(ShutterBlurAccumulator&&) noexcept = default;
    ShutterBlurAccumulator& operator=(ShutterBlurAccumulator&&) noexcept = default;

    /// Validates `config`, allocates the accumulation buffer, and precomputes weights and offsets.
    bool Configure(const ShutterBlurConfig& config, std::string* outError = nullptr);

    /// Clears accumulated pixel values and tap tracking while preserving the active configuration.
    void Reset();

    /// Accumulates one linear RGBA32F tap frame at `tapIndex`. Rejects out-of-range indices,
    /// duplicate taps, and mismatched pixel buffer lengths.
    bool AccumulateTap(uint32_t tapIndex,
                       std::span<const ColorLinear> tapPixels,
                       std::string* outError = nullptr);

    /// Resolves accumulated weighted pixels into linear RGBA32F, normalizing by accumulated weight sum.
    bool ResolveLinear(std::vector<ColorLinear>& outPixels, std::string* outError = nullptr) const;

    /// Resolves accumulated pixels and packs them to 8-bit sRGB RGBA with optional motion-masked TPDF dither.
    /// `motionPixels` may be empty (treated as zero motion per pixel) or must contain Width * Height elements.
    bool ResolveToSrgb8(const ShutterDitherSettings& dither,
                        std::span<const Mathematics::Vector2> motionPixels,
                        std::vector<uint8_t>& outRgba8,
                        std::string* outError = nullptr) const;

    /// Resolves accumulated pixels and packs them into A2B10G10R10 (R in low 10 bits, A in top 2 bits)
    /// using SMPTE ST 2084 (PQ) encoding with optional Rec.709-to-Rec.2020 gamut conversion and TPDF dither.
    bool ResolveToPq10Bit(const Pq10BitPackOptions& options,
                          std::span<const Mathematics::Vector2> motionPixels,
                          std::vector<uint32_t>& outRgb10A2,
                          std::string* outError = nullptr) const;

    bool IsConfigured() const { return m_Configured; }
    const ShutterBlurConfig& GetConfig() const { return m_Config; }
    std::span<const float> GetWeights() const { return m_Weights; }
    std::span<const float> GetTimeOffsets() const { return m_TimeOffsets; }
    uint32_t GetAccumulatedTapCount() const { return m_AccumulatedTapCount; }
    double GetAccumulatedWeightSum() const { return m_AccumulatedWeightSum; }

private:
    ShutterBlurConfig m_Config{};
    std::vector<ColorLinear> m_AccumBuffer;
    std::vector<float> m_Weights;
    std::vector<float> m_TimeOffsets;
    std::vector<uint8_t> m_TapReceived;
    double m_AccumulatedWeightSum = 0.0;
    uint32_t m_AccumulatedTapCount = 0u;
    bool m_Configured = false;
};

} // namespace GameEngine::Sequencer
