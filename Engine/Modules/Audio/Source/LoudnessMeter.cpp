#include "Audio/LoudnessMeter.h"

#include "Audio/AdaptiveMusic.h"
#include "Audio/AudioTypes.h"
#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>

namespace GameEngine::Audio
{
namespace
{

constexpr float64 kLufsOffset = -0.691;
constexpr float64 kMinMeanSquare = 1.0e-15;
constexpr uint32 kMinSampleRate = 8000u;
constexpr uint32 kMinLimiterLatencyFrames = 20u;
constexpr uint32 kLimiterDelayOverheadFrames = 15u;
constexpr uint32 kSumRefreshInterval = 4096u;
constexpr float64 kKaiserBeta = 5.0;
constexpr float64 kSincCutoffNormalized = 0.495;
constexpr float64 kAbsoluteGateEnergy = 1.1724653045822981e-7; // 10^((-70 + 0.691) / 10)

float64 FlushSubnormalDouble(float64 value) noexcept
{
    return (std::fabs(value) < 1.0e-30) ? 0.0 : value;
}

float64 ModifiedBesselI0(float64 value)
{
    float64 sum = 1.0;
    float64 term = 1.0;
    const float64 halfSquared = 0.25 * value * value;
    for (uint32 order = 1u; order < 32u; ++order)
    {
        const float64 orderF = static_cast<float64>(order);
        term *= halfSquared / (orderF * orderF);
        sum += term;
        if (term <= 1.0e-15 * sum)
            break;
    }
    return sum;
}

float64 NormalizedSinc(float64 value)
{
    if (std::fabs(value) < 1.0e-12)
        return 1.0;
    const float64 scaled = std::numbers::pi_v<float64> * value;
    return std::sin(scaled) / scaled;
}

float32 TimeMsToCoeff(float32 timeMs, uint32 sampleRate)
{
    const float64 seconds = std::max(0.0001, static_cast<float64>(timeMs) * 0.001);
    const float64 sr = static_cast<float64>(std::max(kMinSampleRate, sampleRate));
    return static_cast<float32>(std::exp(-1.0 / (seconds * sr)));
}

float64 DbToLinearDouble(float64 decibels)
{
    if (!std::isfinite(decibels) || decibels <= kMinLoudnessLufs)
        return 0.0;
    return std::pow(10.0, decibels * 0.05);
}

} // namespace

// ── TruePeakDetector ───────────────────────────────────────────────────────

TruePeakDetector::TruePeakDetector()
{
    BuildFilterCoefficients();
}

void TruePeakDetector::BuildFilterCoefficients()
{
    constexpr float64 kHalfSpan = static_cast<float64>(kTruePeakTapsPerPhase) * 0.5;
    constexpr uint32 kCenterTap = (kTruePeakTapsPerPhase / 2u) - 1u;
    const float64 denomI0 = ModifiedBesselI0(kKaiserBeta);

    for (uint32 phaseIndex = 0u; phaseIndex < kTruePeakOversampleFactor - 1u; ++phaseIndex)
    {
        const float64 fraction =
            static_cast<float64>(phaseIndex + 1u) / static_cast<float64>(kTruePeakOversampleFactor);
        float64 tapSum = 0.0;
        for (uint32 tapIndex = 0u; tapIndex < kTruePeakTapsPerPhase; ++tapIndex)
        {
            const float64 distance =
                (static_cast<float64>(tapIndex) - static_cast<float64>(kCenterTap)) - fraction;
            const float64 normalized = distance / kHalfSpan;
            float64 window = 0.0;
            if (std::fabs(normalized) < 1.0)
            {
                const float64 radical = std::sqrt(std::max(0.0, 1.0 - normalized * normalized));
                window = ModifiedBesselI0(kKaiserBeta * radical) / denomI0;
            }
            const float64 coeff = NormalizedSinc(2.0 * kSincCutoffNormalized * distance) * window;
            m_PhaseCoeffs[phaseIndex][tapIndex] = coeff;
            tapSum += coeff;
        }
        const float64 invSum = (std::fabs(tapSum) > 1.0e-12) ? (1.0 / tapSum) : 1.0;
        for (float64& coeff : m_PhaseCoeffs[phaseIndex])
            coeff *= invSum;
    }
}

void TruePeakDetector::Reset()
{
    for (ChannelHistory& channelHistory : m_History)
    {
        channelHistory.Ring.fill(0.0f);
        channelHistory.WriteIndex = 0u;
    }
    m_MaxTruePeakLinear = 0.0f;
}

float32 TruePeakDetector::EvaluatePhases(const ChannelHistory& history) const
{
    constexpr uint32 kCenterTap = (kTruePeakTapsPerPhase / 2u) - 1u;
    const uint32 latestIndex =
        (history.WriteIndex + kTruePeakTapsPerPhase - 1u) % kTruePeakTapsPerPhase;
    const uint32 centerIndex =
        (latestIndex + kTruePeakTapsPerPhase - kCenterTap) % kTruePeakTapsPerPhase;

    float32 peak = std::fabs(history.Ring[centerIndex]);
    for (uint32 phaseIndex = 0u; phaseIndex < kTruePeakOversampleFactor - 1u; ++phaseIndex)
    {
        float64 accum = 0.0;
        const auto& coeffs = m_PhaseCoeffs[phaseIndex];
        for (uint32 tapIndex = 0u; tapIndex < kTruePeakTapsPerPhase; ++tapIndex)
        {
            const uint32 ringIndex =
                (latestIndex + kTruePeakTapsPerPhase - tapIndex) % kTruePeakTapsPerPhase;
            accum += coeffs[tapIndex] * static_cast<float64>(history.Ring[ringIndex]);
        }
        peak = std::max(peak, static_cast<float32>(std::fabs(accum)));
    }
    return peak;
}

float32 TruePeakDetector::ProcessSample(float32 sample, uint32 channel)
{
    if (channel >= kMaxDspChannels)
        return 0.0f;

    const float32 safeSample = std::isfinite(sample) ? FlushSubnormal(sample) : 0.0f;
    ChannelHistory& history = m_History[channel];
    history.Ring[history.WriteIndex] = safeSample;
    history.WriteIndex = (history.WriteIndex + 1u) % kTruePeakTapsPerPhase;

    const float32 peak = EvaluatePhases(history);
    m_MaxTruePeakLinear = std::max(m_MaxTruePeakLinear, peak);
    return peak;
}

float32 TruePeakDetector::ProcessFrame(std::span<const float32> frameSamples)
{
    const uint32 activeChannels =
        static_cast<uint32>(std::min<size_t>(frameSamples.size(), kMaxDspChannels));
    float32 framePeak = 0.0f;
    for (uint32 channelIndex = 0u; channelIndex < activeChannels; ++channelIndex)
        framePeak = std::max(framePeak, ProcessSample(frameSamples[channelIndex], channelIndex));
    return framePeak;
}

void TruePeakDetector::ProcessInterleaved(std::span<const float32> samples, uint32 channels)
{
    if (channels == 0u || samples.empty())
        return;

    const uint32 activeChannels = std::min(channels, kMaxDspChannels);
    const size_t frameCount = samples.size() / channels;
    for (size_t frameIndex = 0u; frameIndex < frameCount; ++frameIndex)
    {
        const size_t baseOffset = frameIndex * channels;
        for (uint32 channelIndex = 0u; channelIndex < activeChannels; ++channelIndex)
            ProcessSample(samples[baseOffset + channelIndex], channelIndex);
    }
}

void TruePeakDetector::FlushTail(uint32 channels)
{
    const uint32 activeChannels = std::min(channels, kMaxDspChannels);
    const uint32 tailFrames = kTruePeakTapsPerPhase / 2u;
    for (uint32 frameIndex = 0u; frameIndex < tailFrames; ++frameIndex)
    {
        for (uint32 channelIndex = 0u; channelIndex < activeChannels; ++channelIndex)
            ProcessSample(0.0f, channelIndex);
    }
}

float64 TruePeakDetector::GetMaxTruePeakDbTp() const
{
    if (m_MaxTruePeakLinear <= 1.0e-6f)
        return kMinLoudnessLufs;
    return 20.0 * std::log10(static_cast<float64>(m_MaxTruePeakLinear));
}

// ── LoudnessMeter ──────────────────────────────────────────────────────────

void LoudnessMeter::KWeightBiquad::Reset()
{
    Z1.fill(0.0);
    Z2.fill(0.0);
}

float64 LoudnessMeter::KWeightBiquad::ProcessSample(float64 input, uint32 channel)
{
    const float64 output = B0 * input + Z1[channel];
    Z1[channel] = FlushSubnormalDouble(B1 * input - A1 * output + Z2[channel]);
    Z2[channel] = FlushSubnormalDouble(B2 * input - A2 * output);
    return output;
}

LoudnessMeter::LoudnessMeter(const LoudnessMeterConfig& config)
{
    Configure(config);
}

void LoudnessMeter::Configure(const LoudnessMeterConfig& config)
{
    m_SampleRate = std::max(kMinSampleRate, config.SampleRate);
    m_Channels = std::clamp(config.Channels, 1u, kMaxDspChannels);
    m_HopFrames = std::max<uint64>(1u, static_cast<uint64>(std::llround(static_cast<float64>(m_SampleRate) * 0.1)));
    UpdateFilterCoefficients();
    ApplyDefaultChannelWeights();
    Reset();
    ReserveDurationSeconds(config.ReserveSeconds);
}

void LoudnessMeter::SetChannelWeights(std::span<const float64> weights)
{
    m_ChannelWeights.fill(0.0);
    const size_t count = std::min<size_t>(weights.size(), kMaxDspChannels);
    for (size_t channelIndex = 0u; channelIndex < count; ++channelIndex)
    {
        const float64 weight = weights[channelIndex];
        m_ChannelWeights[channelIndex] = (std::isfinite(weight) && weight > 0.0) ? weight : 0.0;
    }
}

void LoudnessMeter::ReserveDurationSeconds(float64 seconds)
{
    if (!std::isfinite(seconds) || seconds <= 0.0)
        return;
    const size_t blocks = static_cast<size_t>(std::ceil(seconds * 10.0));
    if (blocks > m_GatingBlockEnergies.capacity())
        m_GatingBlockEnergies.reserve(blocks);
}

void LoudnessMeter::Reset()
{
    m_FramesInSubBlock = 0u;
    m_SubBlockWriteIndex = 0u;
    m_SubBlocksFilled = 0u;
    m_PreFilter.Reset();
    m_RlbHighPass.Reset();
    m_TruePeak.Reset();
    m_CurrentSubBlockSumSq.fill(0.0);
    for (auto& subBlock : m_SubBlockMeanSq)
        subBlock.fill(0.0);
    m_GatingBlockEnergies.clear();
    m_LastMomentaryEnergy = 0.0;
    m_LastShortTermEnergy = 0.0;
}

void LoudnessMeter::UpdateFilterCoefficients()
{
    const float64 sr = static_cast<float64>(m_SampleRate);
    const float64 pi = std::numbers::pi_v<float64>;

    // ITU-R BS.1770-4 Annex 1 Stage 1: pre-filter high shelf.
    constexpr float64 kShelfFreqHz = 1681.974450955533;
    constexpr float64 kShelfGainDb = 3.999843853973347;
    constexpr float64 kShelfQ = 0.7071752369554196;
    const float64 kShelf = std::tan(pi * std::min(kShelfFreqHz, 0.45 * sr) / sr);
    const float64 vh = std::pow(10.0, kShelfGainDb / 20.0);
    const float64 vb = std::pow(vh, 0.4996667741545416);
    const float64 a0Shelf = 1.0 + kShelf / kShelfQ + kShelf * kShelf;
    m_PreFilter.B0 = (vh + vb * kShelf / kShelfQ + kShelf * kShelf) / a0Shelf;
    m_PreFilter.B1 = (2.0 * (kShelf * kShelf - vh)) / a0Shelf;
    m_PreFilter.B2 = (vh - vb * kShelf / kShelfQ + kShelf * kShelf) / a0Shelf;
    m_PreFilter.A1 = (2.0 * (kShelf * kShelf - 1.0)) / a0Shelf;
    m_PreFilter.A2 = (1.0 - kShelf / kShelfQ + kShelf * kShelf) / a0Shelf;

    // ITU-R BS.1770-4 Annex 1 Stage 2: RLB weighting high-pass filter.
    constexpr float64 kHighPassFreqHz = 38.13547087602444;
    constexpr float64 kHighPassQ = 0.5003270373238773;
    const float64 kHighPass = std::tan(pi * std::min(kHighPassFreqHz, 0.45 * sr) / sr);
    const float64 a0HighPass = 1.0 + kHighPass / kHighPassQ + kHighPass * kHighPass;
    m_RlbHighPass.B0 = 1.0;
    m_RlbHighPass.B1 = -2.0;
    m_RlbHighPass.B2 = 1.0;
    m_RlbHighPass.A1 = (2.0 * (kHighPass * kHighPass - 1.0)) / a0HighPass;
    m_RlbHighPass.A2 = (1.0 - kHighPass / kHighPassQ + kHighPass * kHighPass) / a0HighPass;
}

void LoudnessMeter::ApplyDefaultChannelWeights()
{
    // BS.1770-4 speaker weights: front/center = 1.0, LFE (index 3 in >= 6 ch) = 0.0, surrounds = 1.41.
    m_ChannelWeights.fill(1.0);
    if (m_Channels == 4u)
    {
        m_ChannelWeights[2] = 1.41;
        m_ChannelWeights[3] = 1.41;
    }
    else if (m_Channels == 5u)
    {
        m_ChannelWeights[3] = 1.41;
        m_ChannelWeights[4] = 1.41;
    }
    else if (m_Channels >= 6u)
    {
        m_ChannelWeights[3] = 0.0;
        for (uint32 channelIndex = 4u; channelIndex < m_Channels; ++channelIndex)
            m_ChannelWeights[channelIndex] = 1.41;
    }
    for (uint32 channelIndex = m_Channels; channelIndex < kMaxDspChannels; ++channelIndex)
        m_ChannelWeights[channelIndex] = 0.0;
}

float64 LoudnessMeter::ComputeWindowEnergy(size_t subBlockCount) const
{
    const float64 invCount = 1.0 / static_cast<float64>(subBlockCount);
    float64 totalWeightedEnergy = 0.0;
    for (uint32 channelIndex = 0u; channelIndex < m_Channels; ++channelIndex)
    {
        const float64 weight = m_ChannelWeights[channelIndex];
        if (weight <= 0.0)
            continue;
        float64 channelSum = 0.0;
        for (size_t offset = 0u; offset < subBlockCount; ++offset)
        {
            const size_t slot = (m_SubBlockWriteIndex + kShortTermSubBlocks - offset) % kShortTermSubBlocks;
            channelSum += m_SubBlockMeanSq[slot][channelIndex];
        }
        totalWeightedEnergy += weight * (channelSum * invCount);
    }
    return totalWeightedEnergy;
}

void LoudnessMeter::CommitSubBlock()
{
    const float64 invHop = 1.0 / static_cast<float64>(m_HopFrames);
    for (uint32 channelIndex = 0u; channelIndex < m_Channels; ++channelIndex)
    {
        m_SubBlockMeanSq[m_SubBlockWriteIndex][channelIndex] = m_CurrentSubBlockSumSq[channelIndex] * invHop;
        m_CurrentSubBlockSumSq[channelIndex] = 0.0;
    }
    m_FramesInSubBlock = 0u;
    if (m_SubBlocksFilled < kShortTermSubBlocks)
        ++m_SubBlocksFilled;

    if (m_SubBlocksFilled >= kMomentarySubBlocks)
    {
        m_LastMomentaryEnergy = ComputeWindowEnergy(kMomentarySubBlocks);
        m_GatingBlockEnergies.push_back(m_LastMomentaryEnergy);
    }
    if (m_SubBlocksFilled >= kShortTermSubBlocks)
        m_LastShortTermEnergy = ComputeWindowEnergy(kShortTermSubBlocks);

    m_SubBlockWriteIndex = (m_SubBlockWriteIndex + 1u) % kShortTermSubBlocks;
}

void LoudnessMeter::ProcessInterleaved(std::span<const float32> samples, uint32 channels)
{
    if (channels == 0u || samples.empty())
        return;

    const uint32 activeChannels = std::min(channels, m_Channels);
    const size_t frameCount = samples.size() / channels;
    for (size_t frameIndex = 0u; frameIndex < frameCount; ++frameIndex)
    {
        const size_t baseOffset = frameIndex * channels;
        for (uint32 channelIndex = 0u; channelIndex < activeChannels; ++channelIndex)
        {
            const float32 rawSample = samples[baseOffset + channelIndex];
            const float32 safeSample = std::isfinite(rawSample) ? rawSample : 0.0f;
            m_TruePeak.ProcessSample(safeSample, channelIndex);

            const float64 stageOne = m_PreFilter.ProcessSample(static_cast<float64>(safeSample), channelIndex);
            const float64 weighted = m_RlbHighPass.ProcessSample(stageOne, channelIndex);
            m_CurrentSubBlockSumSq[channelIndex] += weighted * weighted;
        }
        ++m_FramesInSubBlock;
        if (m_FramesInSubBlock >= m_HopFrames)
            CommitSubBlock();
    }
}

void LoudnessMeter::FlushTruePeakTail()
{
    m_TruePeak.FlushTail(m_Channels);
}

float64 LoudnessMeter::EnergyToLufs(float64 weightedMeanSquare)
{
    if (!std::isfinite(weightedMeanSquare) || weightedMeanSquare <= kMinMeanSquare)
        return kMinLoudnessLufs;
    return std::max(kMinLoudnessLufs, kLufsOffset + 10.0 * std::log10(weightedMeanSquare));
}

float64 LoudnessMeter::GetMomentaryLufs() const
{
    if (!HasMomentaryWindow())
        return kMinLoudnessLufs;
    return EnergyToLufs(m_LastMomentaryEnergy);
}

float64 LoudnessMeter::GetShortTermLufs() const
{
    if (!HasShortTermWindow())
        return kMinLoudnessLufs;
    return EnergyToLufs(m_LastShortTermEnergy);
}

float64 LoudnessMeter::GetIntegratedLufs() const
{
    if (m_GatingBlockEnergies.empty())
        return kMinLoudnessLufs;

    float64 absSum = 0.0;
    size_t absCount = 0u;
    for (float64 energy : m_GatingBlockEnergies)
    {
        if (energy > kAbsoluteGateEnergy)
        {
            absSum += energy;
            ++absCount;
        }
    }
    if (absCount == 0u)
        return kMinLoudnessLufs;

    const float64 relativeGateEnergy = (absSum / static_cast<float64>(absCount)) * 0.1;
    const float64 combinedGateEnergy = std::max(kAbsoluteGateEnergy, relativeGateEnergy);

    float64 relSum = 0.0;
    size_t relCount = 0u;
    for (float64 energy : m_GatingBlockEnergies)
    {
        if (energy > combinedGateEnergy)
        {
            relSum += energy;
            ++relCount;
        }
    }
    if (relCount == 0u)
        return kMinLoudnessLufs;

    return EnergyToLufs(relSum / static_cast<float64>(relCount));
}

float64 LoudnessMeter::ComputeGainToTargetDb(float64 measuredLufs,
                                             float64 targetLufs,
                                             float64 maxBoostDb,
                                             float64 maxCutDb)
{
    if (!std::isfinite(measuredLufs) || !std::isfinite(targetLufs) || measuredLufs <= kAbsoluteGateLufs)
        return 0.0;
    const float64 safeBoost = std::max(0.0, std::isfinite(maxBoostDb) ? maxBoostDb : 0.0);
    const float64 safeCut = std::max(0.0, std::isfinite(maxCutDb) ? maxCutDb : 0.0);
    return std::clamp(targetLufs - measuredLufs, -safeCut, safeBoost);
}

// ── TruePeakLimiter ────────────────────────────────────────────────────────

TruePeakLimiter::TruePeakLimiter(uint32 sampleRate,
                                 uint32 channels,
                                 const TruePeakLimiterConfig& config)
{
    Configure(sampleRate, channels, config);
}

void TruePeakLimiter::Configure(uint32 sampleRate,
                                uint32 channels,
                                const TruePeakLimiterConfig& config)
{
    m_SampleRate = std::max(kMinSampleRate, sampleRate);
    m_Channels = std::clamp(channels, 1u, kMaxDspChannels);
    m_Config = config;
    m_Config.CeilingDbTp = std::clamp(
        std::isfinite(config.CeilingDbTp) ? config.CeilingDbTp : -1.0f, -36.0f, 0.0f);
    m_Config.LookaheadMs = std::clamp(
        std::isfinite(config.LookaheadMs) ? config.LookaheadMs : 5.0f, 0.5f, 50.0f);
    m_Config.ReleaseMs = std::clamp(
        std::isfinite(config.ReleaseMs) ? config.ReleaseMs : 50.0f, 1.0f, 2000.0f);

    m_CeilingLinear = static_cast<float32>(DbToLinearDouble(static_cast<float64>(m_Config.CeilingDbTp)));
    m_ReleaseCoeff = TimeMsToCoeff(m_Config.ReleaseMs, m_SampleRate);

    const uint32 requestedFrames = static_cast<uint32>(
        std::llround(static_cast<float64>(m_SampleRate) * static_cast<float64>(m_Config.LookaheadMs) * 0.001));
    m_LatencyFrames = std::max(kMinLimiterLatencyFrames, requestedFrames);
    m_AttackFrames = m_LatencyFrames - kLimiterDelayOverheadFrames;
    m_HoldFrames = m_AttackFrames + kTruePeakTapsPerPhase;

    m_DelayBuffer.assign(static_cast<size_t>(m_LatencyFrames) * m_Channels, 0.0f);
    m_AvgBuffer.assign(m_AttackFrames, 1.0f);
    m_MinDeque.assign(static_cast<size_t>(m_HoldFrames) + 1u, DequeEntry{});
    Reset();
}

void TruePeakLimiter::Reset()
{
    m_FrameCounter = 0u;
    m_AudioWriteIndex = 0u;
    m_AvgWriteIndex = 0u;
    m_AvgRunningSum = static_cast<float64>(m_AttackFrames);
    m_AvgRefreshCounter = 0u;
    m_DequeHead = 0u;
    m_DequeTail = 0u;
    m_DequeCount = 0u;
    m_HeldReleaseGain = 1.0f;
    m_CurrentGainLinear = 1.0f;
    m_GainReductionDb = 0.0f;
    m_Detector.Reset();
    std::fill(m_DelayBuffer.begin(), m_DelayBuffer.end(), 0.0f);
    std::fill(m_AvgBuffer.begin(), m_AvgBuffer.end(), 1.0f);
}

float32 TruePeakLimiter::UpdateGainEnvelope(float32 truePeakLinear)
{
    const float32 requiredGain =
        (truePeakLinear > m_CeilingLinear && truePeakLinear > 1.0e-6f)
            ? (m_CeilingLinear / truePeakLinear)
            : 1.0f;
    const uint32 dequeCapacity = static_cast<uint32>(m_MinDeque.size());

    while (m_DequeCount > 0u && m_MinDeque[m_DequeHead].FrameIndex + m_HoldFrames <= m_FrameCounter)
    {
        m_DequeHead = (m_DequeHead + 1u) % dequeCapacity;
        --m_DequeCount;
    }

    while (m_DequeCount > 0u)
    {
        const uint32 lastIndex = (m_DequeTail + dequeCapacity - 1u) % dequeCapacity;
        if (m_MinDeque[lastIndex].RequiredGain < requiredGain)
            break;
        m_DequeTail = lastIndex;
        --m_DequeCount;
    }

    m_MinDeque[m_DequeTail] = DequeEntry{m_FrameCounter, requiredGain};
    m_DequeTail = (m_DequeTail + 1u) % dequeCapacity;
    ++m_DequeCount;
    ++m_FrameCounter;

    const float32 windowMinGain = m_MinDeque[m_DequeHead].RequiredGain;
    if (windowMinGain < m_HeldReleaseGain)
        m_HeldReleaseGain = windowMinGain;
    else
        m_HeldReleaseGain =
            m_ReleaseCoeff * m_HeldReleaseGain + (1.0f - m_ReleaseCoeff) * windowMinGain;

    const float32 evicted = m_AvgBuffer[m_AvgWriteIndex];
    m_AvgBuffer[m_AvgWriteIndex] = m_HeldReleaseGain;
    m_AvgWriteIndex = (m_AvgWriteIndex + 1u) % m_AttackFrames;
    m_AvgRunningSum += static_cast<float64>(m_HeldReleaseGain) - static_cast<float64>(evicted);

    ++m_AvgRefreshCounter;
    if (m_AvgRefreshCounter >= kSumRefreshInterval)
    {
        m_AvgRefreshCounter = 0u;
        float64 refreshedSum = 0.0;
        for (float32 entry : m_AvgBuffer)
            refreshedSum += static_cast<float64>(entry);
        m_AvgRunningSum = refreshedSum;
    }

    m_CurrentGainLinear =
        Math::Clamp01(static_cast<float32>(m_AvgRunningSum / static_cast<float64>(m_AttackFrames)));
    return m_CurrentGainLinear;
}

void TruePeakLimiter::PushAndPopSampleFrame(std::span<float32> frameSamples, uint32 activeChannels)
{
    float32 frameTruePeak = 0.0f;
    const size_t delayBase = static_cast<size_t>(m_AudioWriteIndex) * m_Channels;

    for (uint32 channelIndex = 0u; channelIndex < activeChannels; ++channelIndex)
    {
        const float32 inputSample = std::isfinite(frameSamples[channelIndex]) ? frameSamples[channelIndex] : 0.0f;
        frameTruePeak = std::max(frameTruePeak, m_Detector.ProcessSample(inputSample, channelIndex));
        const float32 delayedSample = m_DelayBuffer[delayBase + channelIndex];
        m_DelayBuffer[delayBase + channelIndex] = inputSample;
        frameSamples[channelIndex] = delayedSample;
    }

    m_AudioWriteIndex = (m_AudioWriteIndex + 1u) % m_LatencyFrames;
    const float32 gain = UpdateGainEnvelope(frameTruePeak);
    for (uint32 channelIndex = 0u; channelIndex < activeChannels; ++channelIndex)
        frameSamples[channelIndex] *= gain;

    const float32 reductionDb = std::max(0.0f, -StemMixer::LinearToDecibels(gain));
    m_GainReductionDb = reductionDb;
}

void TruePeakLimiter::ProcessInterleaved(std::span<float32> samples, uint32 channels)
{
    if (channels == 0u || samples.empty())
        return;

    const uint32 activeChannels = std::min(channels, m_Channels);
    const size_t frameCount = samples.size() / channels;
    float32 peakReductionDb = 0.0f;

    for (size_t frameIndex = 0u; frameIndex < frameCount; ++frameIndex)
    {
        std::span<float32> frame = samples.subspan(frameIndex * channels, channels);
        PushAndPopSampleFrame(frame, activeChannels);
        peakReductionDb = std::max(peakReductionDb, m_GainReductionDb);
    }
    m_GainReductionDb = peakReductionDb;
}

void TruePeakLimiter::Flush(std::span<float32> outSamples, uint32 channels)
{
    if (channels == 0u || outSamples.empty())
        return;

    std::fill(outSamples.begin(), outSamples.end(), 0.0f);
    ProcessInterleaved(outSamples, channels);
}

// ── MasteringGainStage ─────────────────────────────────────────────────────

MasteringResult MasteringGainStage::NormalizeBuffer(std::span<float32> samples,
                                                    uint32 channels,
                                                    uint32 sampleRate) const
{
    MasteringResult result{};
    if (channels == 0u || samples.empty() || sampleRate == 0u)
        return result;

    const uint32 safeChannels = std::min(channels, kMaxDspChannels);
    const size_t frameCount = samples.size() / channels;
    if (frameCount == 0u)
        return result;

    LoudnessMeterConfig meterConfig{};
    meterConfig.SampleRate = sampleRate;
    meterConfig.Channels = safeChannels;
    meterConfig.ReserveSeconds = static_cast<float64>(frameCount) / static_cast<float64>(sampleRate) + 1.0;

    LoudnessMeter inputMeter(meterConfig);
    inputMeter.ProcessInterleaved(samples, channels);
    if (!inputMeter.HasMomentaryWindow())
        return result;

    result.InputIntegratedLufs = inputMeter.GetIntegratedLufs();
    if (result.InputIntegratedLufs <= kAbsoluteGateLufs)
        return result;

    result.AppliedGainDb =
        LoudnessMeter::ComputeGainToTargetDb(result.InputIntegratedLufs, TargetLufs, MaxBoostDb, MaxCutDb);
    const float32 gainLinear = static_cast<float32>(DbToLinearDouble(result.AppliedGainDb));

    TruePeakLimiter limiter(sampleRate, safeChannels, LimiterConfig);
    const size_t latencyFrames = static_cast<size_t>(limiter.GetLatencyFrames());
    std::vector<float32> padded((frameCount + latencyFrames) * channels, 0.0f);

    for (size_t sampleIndex = 0u; sampleIndex < frameCount * channels; ++sampleIndex)
    {
        const float32 inputSample = std::isfinite(samples[sampleIndex]) ? samples[sampleIndex] : 0.0f;
        padded[sampleIndex] = inputSample * gainLinear;
    }

    limiter.ProcessInterleaved(padded, channels);

    const size_t copyOffset = latencyFrames * channels;
    std::copy_n(padded.begin() + static_cast<std::ptrdiff_t>(copyOffset),
                frameCount * channels,
                samples.begin());

    LoudnessMeter outputMeter(meterConfig);
    outputMeter.ProcessInterleaved(samples, channels);
    outputMeter.FlushTruePeakTail();
    result.OutputIntegratedLufs = outputMeter.GetIntegratedLufs();
    result.OutputMaxTruePeakDbTp = outputMeter.GetMaxTruePeakDbTp();
    result.Valid = true;
    return result;
}

} // namespace GameEngine::Audio
