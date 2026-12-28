#pragma once

#include "Audio/AudioMixerDsp.h"
#include "Types/Types.h"

#include <array>
#include <span>
#include <vector>

namespace GameEngine::Audio
{

inline constexpr float64 kMinLoudnessLufs = -120.0;
inline constexpr float64 kAbsoluteGateLufs = -70.0;
inline constexpr float64 kRelativeGateOffsetLu = -10.0;
inline constexpr uint32 kTruePeakOversampleFactor = 4u;
inline constexpr uint32 kTruePeakTapsPerPhase = 16u;

/// 4x oversampled polyphase Kaiser-sinc true-peak detector (BS.1770-4 Annex 2 style).
/// Thread safety: single-threaded per instance; zero heap allocation during ProcessSample/Frame.
class TruePeakDetector
{
  public:
    TruePeakDetector();

    void Reset();

    /// Feeds one sample on `channel` and returns the interpolated true peak (linear magnitude).
    float32 ProcessSample(float32 sample, uint32 channel = 0u);

    /// Feeds one interleaved frame of `channels` samples and returns the maximum true peak.
    float32 ProcessFrame(std::span<const float32> frameSamples);

    /// Processes an interleaved buffer and updates the running maximum true peak.
    void ProcessInterleaved(std::span<const float32> samples, uint32 channels);

    /// Pushes silence equal to half the FIR length to evaluate trailing peaks at end-of-stream.
    void FlushTail(uint32 channels);

    float32 GetMaxTruePeakLinear() const { return m_MaxTruePeakLinear; }
    float64 GetMaxTruePeakDbTp() const;
    static uint32 GetGroupDelayFrames() { return kTruePeakTapsPerPhase / 2u; }

  private:
    struct ChannelHistory
    {
        std::array<float32, kTruePeakTapsPerPhase> Ring{};
        uint32 WriteIndex = 0u;
    };

    void BuildFilterCoefficients();
    float32 EvaluatePhases(const ChannelHistory& history) const;

    std::array<std::array<float64, kTruePeakTapsPerPhase>, kTruePeakOversampleFactor - 1u>
        m_PhaseCoeffs{};
    std::array<ChannelHistory, kMaxDspChannels> m_History{};
    float32 m_MaxTruePeakLinear = 0.0f;
};

/// Configuration for ITU-R BS.1770-4 loudness metering.
struct LoudnessMeterConfig
{
    uint32 SampleRate = 48000u;
    uint32 Channels = 2u;
    float64 ReserveSeconds = 60.0;
};

/// ITU-R BS.1770-4 K-weighted loudness meter (momentary 400 ms, short-term 3 s, gated integrated).
/// Supports arbitrary sample rates via exact Annex 1 bilinear filter design and up to 8 channels.
/// Thread safety: single-threaded per instance; call ReserveDurationSeconds before real-time use.
class LoudnessMeter
{
  public:
    explicit LoudnessMeter(const LoudnessMeterConfig& config = {});

    void Configure(const LoudnessMeterConfig& config);
    void SetChannelWeights(std::span<const float64> weights);
    void ReserveDurationSeconds(float64 seconds);
    void Reset();

    /// Feeds interleaved PCM samples and updates momentary, short-term, integrated, and true peak.
    void ProcessInterleaved(std::span<const float32> samples, uint32 channels);

    /// Evaluates trailing true-peak filter taps for finite offline clips without adding loudness blocks.
    void FlushTruePeakTail();

    float64 GetMomentaryLufs() const;
    float64 GetShortTermLufs() const;
    float64 GetIntegratedLufs() const;
    float64 GetMaxTruePeakDbTp() const { return m_TruePeak.GetMaxTruePeakDbTp(); }
    float32 GetMaxTruePeakLinear() const { return m_TruePeak.GetMaxTruePeakLinear(); }

    bool HasMomentaryWindow() const { return m_SubBlocksFilled >= kMomentarySubBlocks; }
    bool HasShortTermWindow() const { return m_SubBlocksFilled >= kShortTermSubBlocks; }
    size_t GetGatingBlockCount() const { return m_GatingBlockEnergies.size(); }
    uint32 GetSampleRate() const { return m_SampleRate; }
    uint32 GetChannels() const { return m_Channels; }

    /// Computes gain in dB required to shift `measuredLufs` to `targetLufs`, clamped to bounds.
    static float64 ComputeGainToTargetDb(float64 measuredLufs,
                                         float64 targetLufs,
                                         float64 maxBoostDb = 24.0,
                                         float64 maxCutDb = 24.0);

    /// Converts mean-square K-weighted energy to LUFS using the BS.1770-4 -0.691 offset.
    static float64 EnergyToLufs(float64 weightedMeanSquare);

  private:
    static constexpr size_t kMomentarySubBlocks = 4u;
    static constexpr size_t kShortTermSubBlocks = 30u;

    struct KWeightBiquad
    {
        float64 B0 = 1.0;
        float64 B1 = 0.0;
        float64 B2 = 0.0;
        float64 A1 = 0.0;
        float64 A2 = 0.0;
        std::array<float64, kMaxDspChannels> Z1{};
        std::array<float64, kMaxDspChannels> Z2{};

        void Reset();
        float64 ProcessSample(float64 input, uint32 channel);
    };

    void UpdateFilterCoefficients();
    void ApplyDefaultChannelWeights();
    void CommitSubBlock();
    float64 ComputeWindowEnergy(size_t subBlockCount) const;

    uint32 m_SampleRate = 48000u;
    uint32 m_Channels = 2u;
    uint64 m_HopFrames = 4800u;
    uint64 m_FramesInSubBlock = 0u;
    size_t m_SubBlockWriteIndex = 0u;
    size_t m_SubBlocksFilled = 0u;

    KWeightBiquad m_PreFilter{};
    KWeightBiquad m_RlbHighPass{};
    TruePeakDetector m_TruePeak{};

    std::array<float64, kMaxDspChannels> m_ChannelWeights{};
    std::array<float64, kMaxDspChannels> m_CurrentSubBlockSumSq{};
    std::array<std::array<float64, kMaxDspChannels>, kShortTermSubBlocks> m_SubBlockMeanSq{};
    std::vector<float64> m_GatingBlockEnergies;
    float64 m_LastMomentaryEnergy = 0.0;
    float64 m_LastShortTermEnergy = 0.0;
};

/// Configuration for the lookahead true-peak limiter.
struct TruePeakLimiterConfig
{
    float32 CeilingDbTp = -1.0f;
    float32 LookaheadMs = 5.0f;
    float32 ReleaseMs = 50.0f;
};

/// Lookahead brickwall true-peak limiter with monotonic-deque hold and boxcar attack smoothing.
/// Thread safety: single-threaded per instance; zero heap allocation during ProcessInterleaved.
class TruePeakLimiter
{
  public:
    explicit TruePeakLimiter(uint32 sampleRate = 48000u,
                             uint32 channels = 2u,
                             const TruePeakLimiterConfig& config = {});

    void Configure(uint32 sampleRate, uint32 channels, const TruePeakLimiterConfig& config);
    void Reset();

    /// Limits interleaved PCM in place; audio output is delayed by GetLatencyFrames().
    void ProcessInterleaved(std::span<float32> samples, uint32 channels);

    /// Drains `GetLatencyFrames()` delayed samples into `outSamples` after the input stream ends.
    void Flush(std::span<float32> outSamples, uint32 channels);

    uint32 GetLatencyFrames() const { return m_LatencyFrames; }
    float32 GetGainReductionDb() const { return m_GainReductionDb; }
    float32 GetCurrentGainLinear() const { return m_CurrentGainLinear; }

  private:
    struct DequeEntry
    {
        uint64 FrameIndex = 0u;
        float32 RequiredGain = 1.0f;
    };

    void PushAndPopSampleFrame(std::span<float32> frameSamples, uint32 activeChannels);
    float32 UpdateGainEnvelope(float32 truePeakLinear);

    uint32 m_SampleRate = 48000u;
    uint32 m_Channels = 2u;
    TruePeakLimiterConfig m_Config{};

    float32 m_CeilingLinear = 0.8912509f;
    float32 m_ReleaseCoeff = 0.999f;
    uint32 m_AttackFrames = 225u;
    uint32 m_HoldFrames = 241u;
    uint32 m_LatencyFrames = 240u;

    uint64 m_FrameCounter = 0u;
    uint32 m_AudioWriteIndex = 0u;
    uint32 m_AvgWriteIndex = 0u;
    float64 m_AvgRunningSum = 0.0;
    uint32 m_AvgRefreshCounter = 0u;

    uint32 m_DequeHead = 0u;
    uint32 m_DequeTail = 0u;
    uint32 m_DequeCount = 0u;

    float32 m_HeldReleaseGain = 1.0f;
    float32 m_CurrentGainLinear = 1.0f;
    float32 m_GainReductionDb = 0.0f;

    TruePeakDetector m_Detector{};
    std::vector<float32> m_DelayBuffer;
    std::vector<float32> m_AvgBuffer;
    std::vector<DequeEntry> m_MinDeque;
};

/// Result produced by MasteringGainStage::NormalizeBuffer.
struct MasteringResult
{
    float64 InputIntegratedLufs = kMinLoudnessLufs;
    float64 OutputIntegratedLufs = kMinLoudnessLufs;
    float64 AppliedGainDb = 0.0;
    float64 OutputMaxTruePeakDbTp = kMinLoudnessLufs;
    bool Valid = false;
};

/// Two-pass target-LUFS mastering gain stage paired with a lookahead true-peak limiter.
class MasteringGainStage
{
  public:
    float64 TargetLufs = -14.0;
    float64 MaxBoostDb = 24.0;
    float64 MaxCutDb = 24.0;
    TruePeakLimiterConfig LimiterConfig{};

    /// Measures loudness, applies clamped target gain, limits true peaks, and re-measures output.
    MasteringResult NormalizeBuffer(std::span<float32> samples,
                                    uint32 channels,
                                    uint32 sampleRate) const;
};

} // namespace GameEngine::Audio
