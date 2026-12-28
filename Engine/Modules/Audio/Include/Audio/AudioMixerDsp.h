#pragma once

#include "Audio/AudioTypes.h"
#include "Types/FlatMap.h"
#include "Types/Types.h"

#include <array>
#include <span>
#include <string_view>

namespace GameEngine::Audio
{

inline constexpr uint32 kMixerBusCount = 6u; // 0=Master, 1=Music, 2=SFX, 3=UI, 4=VO, 5=Aux
inline constexpr AudioBusId kInvalidAudioBusId = 0xFFFFu;
inline constexpr uint32 kMaxDspChannels = 8u;

/// Filter topology implemented by BiquadFilter.
enum class BiquadFilterType : uint8
{
    LowShelf = 0,
    PeakingEq,
    HighShelf,
    LowPass,
    HighPass,
};

/// Configuration parameters for a single second-order biquad EQ section.
struct BiquadParams
{
    BiquadFilterType Type = BiquadFilterType::PeakingEq;
    float32 FrequencyHz = 1000.0f;
    float32 GainDb = 0.0f;
    float32 Q = 0.707f;

    bool operator==(const BiquadParams&) const = default;
};

/// Transposed Direct Form II multi-channel biquad filter (zero heap allocation).
class BiquadFilter
{
  public:
    explicit BiquadFilter(uint32 sampleRate = 48000u);

    void SetSampleRate(uint32 sampleRate);
    void SetParameters(const BiquadParams& params);
    const BiquadParams& GetParameters() const { return m_Params; }
    void Reset();

    float32 ProcessSample(float32 input, uint32 channel = 0u);
    void ProcessInterleaved(std::span<float32> samples, uint32 channels);

    /// Evaluates theoretical magnitude response in dB at `frequencyHz`.
    float32 ComputeMagnitudeResponseDb(float32 frequencyHz) const;

  private:
    struct ChannelState
    {
        float32 Z1 = 0.0f;
        float32 Z2 = 0.0f;
    };

    void UpdateCoefficients();

    uint32 m_SampleRate = 48000u;
    BiquadParams m_Params{};
    float64 m_B0 = 1.0;
    float64 m_B1 = 0.0;
    float64 m_B2 = 0.0;
    float64 m_A1 = 0.0;
    float64 m_A2 = 0.0;
    std::array<ChannelState, kMaxDspChannels> m_State{};
};

/// Parameters for a three-band parametric bus EQ (low shelf, peaking mid, high shelf).
struct ParametricEqParams
{
    bool Enabled = false;
    float32 LowFreqHz = 200.0f;
    float32 LowGainDb = 0.0f;
    float32 LowQ = 0.707f;
    float32 MidFreqHz = 1200.0f;
    float32 MidGainDb = 0.0f;
    float32 MidQ = 1.0f;
    float32 HighFreqHz = 6000.0f;
    float32 HighGainDb = 0.0f;
    float32 HighQ = 0.707f;

    bool operator==(const ParametricEqParams&) const = default;
    static ParametricEqParams Lerp(const ParametricEqParams& a,
                                   const ParametricEqParams& b,
                                   float32 t);
};

/// Three-band series parametric equalizer (low shelf, peaking mid, high shelf).
class ParametricEq3Band
{
  public:
    explicit ParametricEq3Band(uint32 sampleRate = 48000u);

    void SetSampleRate(uint32 sampleRate);
    void SetParameters(const ParametricEqParams& params);
    const ParametricEqParams& GetParameters() const { return m_Params; }
    void Reset();

    void ProcessInterleaved(std::span<float32> samples, uint32 channels);
    float32 ComputeMagnitudeResponseDb(float32 frequencyHz) const;

  private:
    uint32 m_SampleRate = 48000u;
    ParametricEqParams m_Params{};
    BiquadFilter m_Low;
    BiquadFilter m_Mid;
    BiquadFilter m_High;
};

/// Parameters for a feed-forward bus compressor/limiter with optional sidechain ducking.
struct CompressorParams
{
    bool Enabled = false;
    float32 ThresholdDb = -12.0f;
    float32 Ratio = 4.0f;
    float32 AttackMs = 10.0f;
    float32 ReleaseMs = 120.0f;
    float32 KneeDb = 6.0f;
    float32 MakeupGainDb = 0.0f;
    bool LimiterEnabled = false;
    float32 LimiterCeilingDb = -0.3f;
    AudioBusId SidechainSourceBus = kInvalidAudioBusId;
    float32 SidechainSensitivity = 1.0f;

    bool operator==(const CompressorParams&) const = default;
    static CompressorParams Lerp(const CompressorParams& a,
                                 const CompressorParams& b,
                                 float32 t);
};

/// Feed-forward soft-knee compressor and brickwall-style peak limiter with external sidechain input.
class BusCompressor
{
  public:
    explicit BusCompressor(uint32 sampleRate = 48000u);

    void SetSampleRate(uint32 sampleRate);
    void SetParameters(const CompressorParams& params);
    const CompressorParams& GetParameters() const { return m_Params; }
    void Reset();

    void ProcessInterleaved(std::span<float32> samples,
                            uint32 channels,
                            float32 externalSidechainPeak = 0.0f);

    float32 GetGainReductionDb() const { return m_GainReductionDb; }
    float32 GetCurrentEnvelopeLevel() const { return m_Envelope; }

  private:
    void UpdateCoefficients();
    float32 ComputeGainReductionDb(float32 inputDb) const;

    uint32 m_SampleRate = 48000u;
    CompressorParams m_Params{};
    float32 m_AttackCoeff = 0.99f;
    float32 m_ReleaseCoeff = 0.999f;
    float32 m_LimiterReleaseCoeff = 0.999f;
    float32 m_Envelope = 0.0f;
    float32 m_LimiterGain = 1.0f;
    float32 m_GainReductionDb = 0.0f;
};

/// Complete authored DSP and gain state for a single mixer bus.
struct BusDspSettings
{
    float32 Volume = 1.0f;
    ParametricEqParams Eq{};
    CompressorParams Compressor{};
    bool Bypassed = false;

    bool operator==(const BusDspSettings&) const = default;
    static BusDspSettings Lerp(const BusDspSettings& a, const BusDspSettings& b, float32 t);
};

/// Per-bus DSP rack chaining a 3-band parametric EQ and a feed-forward compressor/limiter.
/// Real-time safe: zero heap allocations during ProcessInterleaved().
class BusDspRack
{
  public:
    explicit BusDspRack(uint32 sampleRate = 48000u);

    void SetSampleRate(uint32 sampleRate);
    void SetSettings(const BusDspSettings& settings);
    const BusDspSettings& GetSettings() const { return m_Settings; }
    void Reset();

    void ProcessInterleaved(std::span<float32> samples,
                            uint32 channels,
                            float32 externalSidechainPeak = 0.0f,
                            bool applyVolume = false);

    float32 GetGainReductionDb() const { return m_Compressor.GetGainReductionDb(); }
    float32 GetEnvelopeLevel() const { return m_Compressor.GetCurrentEnvelopeLevel(); }

  private:
    BusDspSettings m_Settings{};
    ParametricEq3Band m_Eq;
    BusCompressor m_Compressor;
};

/// Named mixer state capturing every bus's gain/DSP settings and global reverb parameters.
struct MixerSnapshot
{
    String Name;
    std::array<BusDspSettings, kMixerBusCount> Buses{};
    float32 ReverbRoomSize = 0.55f;
    float32 ReverbDamping = 0.35f;
    float32 ReverbWetMix = 0.0f;

    static MixerSnapshot Lerp(const MixerSnapshot& a, const MixerSnapshot& b, float32 t);
};

/// Stores named mixer snapshots and drives smooth timed crossfades between them.
class MixerSnapshotManager
{
  public:
    void SaveSnapshot(const MixerSnapshot& snapshot);
    bool RemoveSnapshot(std::string_view name);
    const MixerSnapshot* FindSnapshot(std::string_view name) const;
    size_t GetSnapshotCount() const { return m_Snapshots.Size(); }
    void Clear();

    /// Begins a timed crossfade from `currentState` to the saved snapshot named `name`.
    /// Passing `durationSeconds <= 0` snaps immediately on the next Advance() (or populates out).
    bool TransitionTo(std::string_view name,
                      float32 durationSeconds,
                      const MixerSnapshot& currentState);

    /// Advances an active transition. Returns true and writes `outBlendedState` while transitioning
    /// or on the frame the transition completes.
    bool Advance(float32 deltaSeconds, MixerSnapshot& outBlendedState);

    bool IsTransitioning() const { return m_Transitioning; }
    float32 GetTransitionProgress() const;
    const String& GetActiveSnapshotName() const { return m_ActiveSnapshotName; }

  private:
    FlatMap<String, MixerSnapshot> m_Snapshots;
    MixerSnapshot m_FromSnapshot{};
    MixerSnapshot m_ToSnapshot{};
    String m_ActiveSnapshotName;
    float32 m_TransitionDuration = 0.0f;
    float32 m_TransitionElapsed = 0.0f;
    bool m_Transitioning = false;
    bool m_ImmediateSnapPending = false;
};

} // namespace GameEngine::Audio
