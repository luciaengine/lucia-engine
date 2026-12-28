#pragma once

#include "Types/Types.h"

#include <span>
#include <vector>

namespace GameEngine::Audio
{

/// Configuration for sidechain dialogue ducking envelope following.
struct DialogueDuckerConfig
{
    float32 ThresholdDb = -30.0f;
    float32 Ratio = 6.0f;
    float32 MaxReductionDb = 12.0f;
    float32 AttackMs = 15.0f;
    float32 HoldMs = 150.0f;
    float32 ReleaseMs = 350.0f;
    float32 RmsWindowMs = 10.0f;
};

/// Sidechain RMS envelope follower with attack, hold, release, and max-reduction floor.
/// Thread safety: single-threaded per instance; zero heap allocation during processing calls.
class DialogueDucker
{
  public:
    explicit DialogueDucker(uint32 sampleRate = 48000u, const DialogueDuckerConfig& config = {});

    void SetSampleRate(uint32 sampleRate);
    void SetConfig(const DialogueDuckerConfig& config);
    const DialogueDuckerConfig& GetConfig() const { return m_Config; }
    void Reset();

    /// Advances the RMS detector from `sidechain` and writes per-frame linear ducking gains.
    void AnalyzeSidechain(std::span<const float32> sidechain,
                          uint32 sidechainChannels,
                          std::span<float32> outFrameGains);

    /// Applies precomputed per-frame linear gains to an interleaved music or SFX bus in place.
    static void ApplyBusGain(std::span<float32> busSamples,
                             uint32 busChannels,
                             std::span<const float32> frameGains);

    /// Advances the detector from `sidechain` and ducks `targetBus` in place without allocating.
    void ProcessBus(std::span<const float32> sidechain,
                    uint32 sidechainChannels,
                    std::span<float32> targetBus,
                    uint32 targetChannels);

    float32 GetCurrentGainReductionDb() const { return m_CurrentReductionDb; }
    float32 GetCurrentGainLinear() const { return m_CurrentGainLinear; }
    float32 GetCurrentSidechainRmsDb() const { return m_CurrentRmsDb; }
    bool IsHolding() const { return m_HoldFramesRemaining > 0u; }

  private:
    void RebuildWindowAndCoefficients();
    float32 StepFrame(std::span<const float32> sidechainFrame);

    uint32 m_SampleRate = 48000u;
    DialogueDuckerConfig m_Config{};
    uint32 m_RmsWindowFrames = 480u;
    uint32 m_RmsWriteIndex = 0u;
    uint32 m_HoldFrames = 7200u;
    uint32 m_HoldFramesRemaining = 0u;
    uint32 m_SumRefreshCounter = 0u;
    float64 m_RmsRunningSumSq = 0.0;
    float32 m_AttackCoeff = 0.99f;
    float32 m_ReleaseCoeff = 0.999f;
    float32 m_CurrentReductionDb = 0.0f;
    float32 m_CurrentGainLinear = 1.0f;
    float32 m_CurrentRmsDb = -120.0f;
    std::vector<float64> m_RmsRing;
};

} // namespace GameEngine::Audio
