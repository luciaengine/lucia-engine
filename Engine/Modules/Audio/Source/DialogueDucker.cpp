#include "Audio/DialogueDucker.h"

#include "Audio/AdaptiveMusic.h"
#include "Audio/AudioTypes.h"
#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Audio
{
namespace
{

constexpr uint32 kMinSampleRate = 8000u;
constexpr uint32 kSumRefreshInterval = 4096u;
constexpr float32 kMinActiveReductionDb = 1.0e-5f;

float32 TimeMsToCoeff(float32 timeMs, uint32 sampleRate)
{
    const float64 seconds = std::max(0.0001, static_cast<float64>(timeMs) * 0.001);
    const float64 sr = static_cast<float64>(std::max(kMinSampleRate, sampleRate));
    return static_cast<float32>(std::exp(-1.0 / (seconds * sr)));
}

} // namespace

DialogueDucker::DialogueDucker(uint32 sampleRate, const DialogueDuckerConfig& config)
    : m_SampleRate(std::max(kMinSampleRate, sampleRate)),
      m_Config(config)
{
    SetConfig(config);
}

void DialogueDucker::SetSampleRate(uint32 sampleRate)
{
    const uint32 clamped = std::max(kMinSampleRate, sampleRate);
    if (clamped == m_SampleRate)
        return;
    m_SampleRate = clamped;
    RebuildWindowAndCoefficients();
}

void DialogueDucker::SetConfig(const DialogueDuckerConfig& config)
{
    m_Config.ThresholdDb = std::clamp(
        std::isfinite(config.ThresholdDb) ? config.ThresholdDb : -30.0f, -90.0f, 0.0f);
    m_Config.Ratio = std::clamp(
        std::isfinite(config.Ratio) ? config.Ratio : 6.0f, 1.0f, 100.0f);
    m_Config.MaxReductionDb = std::clamp(
        std::isfinite(config.MaxReductionDb) ? config.MaxReductionDb : 12.0f, 0.0f, 60.0f);
    m_Config.AttackMs = std::clamp(
        std::isfinite(config.AttackMs) ? config.AttackMs : 15.0f, 0.1f, 500.0f);
    m_Config.HoldMs = std::clamp(
        std::isfinite(config.HoldMs) ? config.HoldMs : 150.0f, 0.0f, 5000.0f);
    m_Config.ReleaseMs = std::clamp(
        std::isfinite(config.ReleaseMs) ? config.ReleaseMs : 350.0f, 1.0f, 5000.0f);
    m_Config.RmsWindowMs = std::clamp(
        std::isfinite(config.RmsWindowMs) ? config.RmsWindowMs : 10.0f, 0.5f, 200.0f);
    RebuildWindowAndCoefficients();
}

void DialogueDucker::RebuildWindowAndCoefficients()
{
    const float64 sr = static_cast<float64>(m_SampleRate);
    m_RmsWindowFrames = std::max(
        1u, static_cast<uint32>(std::llround(sr * static_cast<float64>(m_Config.RmsWindowMs) * 0.001)));
    m_HoldFrames = static_cast<uint32>(
        std::llround(sr * static_cast<float64>(m_Config.HoldMs) * 0.001));
    m_AttackCoeff = TimeMsToCoeff(m_Config.AttackMs, m_SampleRate);
    m_ReleaseCoeff = TimeMsToCoeff(m_Config.ReleaseMs, m_SampleRate);
    m_RmsRing.assign(m_RmsWindowFrames, 0.0);
    Reset();
}

void DialogueDucker::Reset()
{
    std::fill(m_RmsRing.begin(), m_RmsRing.end(), 0.0);
    m_RmsWriteIndex = 0u;
    m_HoldFramesRemaining = 0u;
    m_SumRefreshCounter = 0u;
    m_RmsRunningSumSq = 0.0;
    m_CurrentReductionDb = 0.0f;
    m_CurrentGainLinear = 1.0f;
    m_CurrentRmsDb = -120.0f;
}

float32 DialogueDucker::StepFrame(std::span<const float32> sidechainFrame)
{
    float64 frameEnergy = 0.0;
    for (float32 sample : sidechainFrame)
    {
        const float64 safeSample = std::isfinite(sample) ? static_cast<float64>(sample) : 0.0;
        frameEnergy += safeSample * safeSample;
    }
    if (!sidechainFrame.empty())
        frameEnergy /= static_cast<float64>(sidechainFrame.size());

    const float64 evicted = m_RmsRing[m_RmsWriteIndex];
    m_RmsRing[m_RmsWriteIndex] = frameEnergy;
    m_RmsWriteIndex = (m_RmsWriteIndex + 1u) % m_RmsWindowFrames;
    m_RmsRunningSumSq = std::max(0.0, m_RmsRunningSumSq + frameEnergy - evicted);

    ++m_SumRefreshCounter;
    if (m_SumRefreshCounter >= kSumRefreshInterval)
    {
        m_SumRefreshCounter = 0u;
        float64 refreshedSum = 0.0;
        for (float64 entry : m_RmsRing)
            refreshedSum += entry;
        m_RmsRunningSumSq = refreshedSum;
    }

    const float32 rmsLinear = static_cast<float32>(
        std::sqrt(m_RmsRunningSumSq / static_cast<float64>(m_RmsWindowFrames)));
    m_CurrentRmsDb = StemMixer::LinearToDecibels(rmsLinear);

    float32 targetReductionDb = 0.0f;
    if (m_CurrentRmsDb > m_Config.ThresholdDb)
    {
        const float32 overDb = m_CurrentRmsDb - m_Config.ThresholdDb;
        const float32 slope = 1.0f - (1.0f / m_Config.Ratio);
        targetReductionDb = std::clamp(overDb * slope, 0.0f, m_Config.MaxReductionDb);
        m_HoldFramesRemaining = m_HoldFrames;
    }
    else if (m_HoldFramesRemaining > 0u)
    {
        --m_HoldFramesRemaining;
        targetReductionDb = m_CurrentReductionDb;
    }

    if (targetReductionDb > m_CurrentReductionDb)
    {
        m_CurrentReductionDb =
            m_AttackCoeff * m_CurrentReductionDb + (1.0f - m_AttackCoeff) * targetReductionDb;
    }
    else if (targetReductionDb < m_CurrentReductionDb)
    {
        m_CurrentReductionDb =
            m_ReleaseCoeff * m_CurrentReductionDb + (1.0f - m_ReleaseCoeff) * targetReductionDb;
    }

    m_CurrentReductionDb = FlushSubnormal(m_CurrentReductionDb);
    if (m_CurrentReductionDb < kMinActiveReductionDb)
        m_CurrentReductionDb = 0.0f;

    m_CurrentGainLinear = Math::Clamp01(StemMixer::DecibelsToLinear(-m_CurrentReductionDb));
    return m_CurrentGainLinear;
}

void DialogueDucker::AnalyzeSidechain(std::span<const float32> sidechain,
                                      uint32 sidechainChannels,
                                      std::span<float32> outFrameGains)
{
    if (sidechainChannels == 0u || sidechain.empty() || outFrameGains.empty())
        return;

    const size_t frameCount = std::min(sidechain.size() / sidechainChannels, outFrameGains.size());
    for (size_t frameIndex = 0u; frameIndex < frameCount; ++frameIndex)
    {
        outFrameGains[frameIndex] = StepFrame(
            sidechain.subspan(frameIndex * sidechainChannels, sidechainChannels));
    }
}

void DialogueDucker::ApplyBusGain(std::span<float32> busSamples,
                                  uint32 busChannels,
                                  std::span<const float32> frameGains)
{
    if (busChannels == 0u || busSamples.empty() || frameGains.empty())
        return;

    const size_t frameCount = std::min(busSamples.size() / busChannels, frameGains.size());
    for (size_t frameIndex = 0u; frameIndex < frameCount; ++frameIndex)
    {
        const float32 gain = frameGains[frameIndex];
        const size_t baseOffset = frameIndex * busChannels;
        for (uint32 channelIndex = 0u; channelIndex < busChannels; ++channelIndex)
            busSamples[baseOffset + channelIndex] *= gain;
    }
}

void DialogueDucker::ProcessBus(std::span<const float32> sidechain,
                                uint32 sidechainChannels,
                                std::span<float32> targetBus,
                                uint32 targetChannels)
{
    if (sidechainChannels == 0u || targetChannels == 0u || sidechain.empty() || targetBus.empty())
        return;

    const size_t frameCount =
        std::min(sidechain.size() / sidechainChannels, targetBus.size() / targetChannels);
    for (size_t frameIndex = 0u; frameIndex < frameCount; ++frameIndex)
    {
        const float32 gain = StepFrame(
            sidechain.subspan(frameIndex * sidechainChannels, sidechainChannels));
        const size_t targetOffset = frameIndex * targetChannels;
        for (uint32 channelIndex = 0u; channelIndex < targetChannels; ++channelIndex)
            targetBus[targetOffset + channelIndex] *= gain;
    }
}

} // namespace GameEngine::Audio
