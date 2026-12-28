#pragma once

#include "Mathematics/Vector3.h"
#include "Types/Types.h"

#include <array>
#include <span>

namespace GameEngine::Audio
{

/// Fractional delay-line interpolation mode for interaural time difference (ITD).
enum class DelayInterpolationMode : uint8
{
    Linear = 0,
    Hermite,
};

/// Tuning parameters for the built-in spherical-head binaural spatializer.
struct BinauralConfig
{
    uint32 SampleRate = 48000u;
    float32 HeadRadiusMeters = 0.0875f;
    float32 SpeedOfSoundMetersPerSecond = 343.0f;
    DelayInterpolationMode Interpolation = DelayInterpolationMode::Hermite;
};

/// Computed binaural cues for a source direction in left-handed listener-local space
/// (+Z forward, +Y up, +X right ear).
struct BinauralParameters
{
    float32 AzimuthRadians = 0.0f;
    float32 ElevationRadians = 0.0f;
    float32 ItdSeconds = 0.0f; // > 0 means right ear leads (left ear delayed)
    float32 DelaySamplesL = 0.0f;
    float32 DelaySamplesR = 0.0f;
    float32 GainL = 1.0f;
    float32 GainR = 1.0f;
    float32 HeadShadowCutoffHzL = 20000.0f;
    float32 HeadShadowCutoffHzR = 20000.0f;
};

/// Real-time-safe spherical-head binaural spatializer (Woodworth ITD fractional delay line,
/// frequency-dependent ILD, and per-ear one-pole head-shadow low-pass filter).
/// Zero heap allocations during audio processing.
class BinauralSpatializer
{
  public:
    static constexpr float32 kDefaultHeadRadiusMeters = 0.0875f;
    static constexpr float32 kBaseDelaySamples = 2.0f;
    static constexpr size_t kDelayBufferSize = 512u;

    explicit BinauralSpatializer(const BinauralConfig& config = {});

    void Configure(const BinauralConfig& config);
    const BinauralConfig& GetConfig() const { return m_Config; }
    void Reset();

    /// Evaluates Woodworth ITD, ILD gains, and head-shadow LPF cutoffs for a direction in
    /// left-handed listener-local space (+Z forward, +Y up, +X right ear).
    BinauralParameters ComputeParameters(const Mathematics::Vector3& listenerLocalDirection) const;

    /// Updates target binaural parameters. Pass `snapImmediately = true` to avoid slewing on start.
    void SetDirection(const Mathematics::Vector3& listenerLocalDirection, bool snapImmediately = false);
    const BinauralParameters& GetCurrentParameters() const { return m_TargetParams; }

    /// Spatializes a mono buffer into separate left and right output buffers.
    void ProcessStereoBlock(std::span<const float32> monoInput,
                            std::span<float32> leftOut,
                            std::span<float32> rightOut);

    /// In-place interleaved processor: downmixes all input channels to mono, renders binaural
    /// stereo into channels 0 (L) and 1 (R), and zeroes any extra channels (> 2).
    void ProcessInterleavedStereo(std::span<float32> interleavedSamples, uint32 channels);

    /// Transforms a world-space offset (emitter minus listener) into left-handed listener-local
    /// coordinates (+Z forward, +Y up, +X right ear), matching SpatializerHandedness.h.
    static Mathematics::Vector3 WorldOffsetToListenerLocal(
        const Mathematics::Vector3& worldOffset,
        const Mathematics::Vector3& listenerForward,
        const Mathematics::Vector3& listenerUp);

    /// Woodworth spherical-head ITD formula: (a / c) * (|alpha| + sin(|alpha|)) in seconds.
    static float32 ComputeWoodworthItdSeconds(
        float32 lateralAngleRadians,
        float32 headRadiusMeters = kDefaultHeadRadiusMeters,
        float32 speedOfSoundMetersPerSecond = 343.0f);

  private:
    static constexpr size_t kDelayMask = kDelayBufferSize - 1u;

    float32 ReadDelayedSample(float32 delaySamples) const;
    float32 CutoffToOnePoleCoeff(float32 cutoffHz) const;
    void AdvanceSample(float32 monoSample, float32& outLeft, float32& outRight);

    BinauralConfig m_Config{};
    BinauralParameters m_TargetParams{};

    std::array<float32, kDelayBufferSize> m_DelayBuffer{};
    size_t m_WriteIndex = 0u;

    float32 m_CurDelayL = kBaseDelaySamples;
    float32 m_CurDelayR = kBaseDelaySamples;
    float32 m_CurGainL = 1.0f;
    float32 m_CurGainR = 1.0f;
    float32 m_CurCoeffL = 1.0f;
    float32 m_CurCoeffR = 1.0f;
    float32 m_TargetCoeffL = 1.0f;
    float32 m_TargetCoeffR = 1.0f;
    float32 m_SlewCoeff = 0.01f;

    float32 m_FilterStateL = 0.0f;
    float32 m_FilterStateR = 0.0f;
};

} // namespace GameEngine::Audio
