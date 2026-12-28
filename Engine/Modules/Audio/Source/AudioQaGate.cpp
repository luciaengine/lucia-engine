#include "Audio/AudioQaGate.h"

#include "Audio/AdaptiveMusic.h"
#include "Mathematics/Interpolation.h"
#include "Types/FormatNumber.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Audio
{
namespace
{

struct ChannelRunState
{
    bool InClipRun = false;
    uint64 ClipStartFrame = 0u;

    bool InTruePeakRun = false;
    uint64 TruePeakStartFrame = 0u;
    float32 TruePeakMaxLinear = 0.0f;

    float64 SampleSum = 0.0;
};

void EmitClippingRunIfLong(AudioQaReport& report,
                           uint32 channelIndex,
                           ChannelRunState& state,
                           uint64 endFrame,
                           const AudioQaThresholds& thresholds)
{
    if (!state.InClipRun)
        return;
    const uint64 runFrames = endFrame - state.ClipStartFrame;
    if (runFrames >= thresholds.MinClippingRunFrames)
    {
        AudioQaFinding finding{};
        finding.Type = AudioQaIssueType::DigitalClipping;
        finding.Severity = AudioQaSeverity::Error;
        finding.Channel = channelIndex;
        finding.StartFrame = state.ClipStartFrame;
        finding.EndFrame = endFrame;
        finding.MeasuredValue = static_cast<float64>(runFrames);
        finding.ThresholdValue = static_cast<float64>(thresholds.MinClippingRunFrames);
        finding.Message = "Digital clipping run of " + std::to_string(runFrames) +
                          " frames on channel " + std::to_string(channelIndex);
        report.Findings.push_back(std::move(finding));
    }
    state.InClipRun = false;
}

void EmitTruePeakRun(AudioQaReport& report,
                     uint32 channelIndex,
                     ChannelRunState& state,
                     uint64 endFrame,
                     float32 ceilingDbTp)
{
    if (!state.InTruePeakRun)
        return;
    const float64 peakDbTp = 20.0 * std::log10(std::max(1.0e-6, static_cast<float64>(state.TruePeakMaxLinear)));
    AudioQaFinding finding{};
    finding.Type = AudioQaIssueType::TruePeakExceeded;
    finding.Severity = AudioQaSeverity::Error;
    finding.Channel = channelIndex;
    finding.StartFrame = state.TruePeakStartFrame;
    finding.EndFrame = endFrame;
    finding.MeasuredValue = peakDbTp;
    finding.ThresholdValue = static_cast<float64>(ceilingDbTp);
    finding.Message = "True peak " + FormatFixedPlaces(peakDbTp, 2) + " dBTP exceeded " +
                      FormatFixedPlaces(static_cast<float64>(ceilingDbTp), 2) +
                      " dBTP on channel " + std::to_string(channelIndex);
    report.Findings.push_back(std::move(finding));
    state.InTruePeakRun = false;
    state.TruePeakMaxLinear = 0.0f;
}

void EmitSilenceRunIfLong(AudioQaReport& report,
                          uint64 startFrame,
                          uint64 endFrame,
                          uint64 minSilenceFrames,
                          float32 minSilenceMs)
{
    const uint64 runFrames = endFrame - startFrame;
    if (runFrames < minSilenceFrames)
        return;
    const float64 durationMs =
        (static_cast<float64>(runFrames) * 1000.0) / static_cast<float64>(report.SampleRate);
    AudioQaFinding finding{};
    finding.Type = AudioQaIssueType::SilenceDropout;
    finding.Severity = AudioQaSeverity::Error;
    finding.Channel = kAudioQaAllChannels;
    finding.StartFrame = startFrame;
    finding.EndFrame = endFrame;
    finding.MeasuredValue = durationMs;
    finding.ThresholdValue = static_cast<float64>(minSilenceMs);
    finding.Message = "Silence dropout of " + FormatFixedPlaces(durationMs, 1) + " ms";
    report.Findings.push_back(std::move(finding));
}

} // namespace

bool AudioQaReport::HasErrors() const
{
    for (const AudioQaFinding& finding : Findings)
    {
        if (finding.Severity == AudioQaSeverity::Error)
            return true;
    }
    return false;
}

size_t AudioQaReport::CountByType(AudioQaIssueType type) const
{
    size_t count = 0u;
    for (const AudioQaFinding& finding : Findings)
    {
        if (finding.Type == type)
            ++count;
    }
    return count;
}

AudioQaGate::AudioQaGate(const AudioQaThresholds& thresholds)
    : m_Thresholds(thresholds)
{
    SetThresholds(thresholds);
}

void AudioQaGate::SetThresholds(const AudioQaThresholds& thresholds)
{
    m_Thresholds = thresholds;
    m_Thresholds.ClippingSampleThreshold =
        std::clamp(thresholds.ClippingSampleThreshold, 0.1f, 1.0f);
    m_Thresholds.MinClippingRunFrames = std::max(1u, thresholds.MinClippingRunFrames);
    m_Thresholds.MaxTruePeakDbTp = std::clamp(thresholds.MaxTruePeakDbTp, -36.0f, 12.0f);
    m_Thresholds.SilenceThresholdDb = std::clamp(thresholds.SilenceThresholdDb, -120.0f, 0.0f);
    m_Thresholds.MinSilenceDropoutMs = std::max(1.0f, thresholds.MinSilenceDropoutMs);
    m_Thresholds.MaxAbsDcOffset = Math::Clamp01(thresholds.MaxAbsDcOffset);
}

AudioQaReport AudioQaGate::AnalyzeInterleaved(std::span<const float32> samples,
                                              uint32 channels,
                                              uint32 sampleRate) const
{
    AudioQaReport report{};
    report.SampleRate = sampleRate;
    report.Channels = channels;
    if (channels == 0u || sampleRate == 0u || samples.empty())
        return report;

    const size_t frameCount = samples.size() / channels;
    report.TotalFrames = static_cast<uint64>(frameCount);
    if (frameCount == 0u)
        return report;

    const uint32 measuredChannels = std::min(channels, kMaxDspChannels);
    const float32 silenceLinear = StemMixer::DecibelsToLinear(m_Thresholds.SilenceThresholdDb);
    const float32 truePeakCeilingLinear = StemMixer::DecibelsToLinear(m_Thresholds.MaxTruePeakDbTp);
    const uint64 minSilenceFrames = std::max<uint64>(
        1u,
        static_cast<uint64>(std::llround(static_cast<float64>(sampleRate) *
                                         static_cast<float64>(m_Thresholds.MinSilenceDropoutMs) *
                                         0.001)));

    std::vector<ChannelRunState> channelStates(channels);
    TruePeakDetector truePeakDetector;
    LoudnessMeterConfig meterConfig{};
    meterConfig.SampleRate = sampleRate;
    meterConfig.Channels = measuredChannels;
    meterConfig.ReserveSeconds =
        static_cast<float64>(frameCount) / static_cast<float64>(sampleRate) + 1.0;
    LoudnessMeter loudnessMeter(meterConfig);
    loudnessMeter.ProcessInterleaved(samples, channels);

    bool inSilenceRun = false;
    uint64 silenceStartFrame = 0u;
    uint64 nonFiniteCount = 0u;
    uint64 firstNonFiniteFrame = 0u;
    uint64 lastNonFiniteFrame = 0u;

    for (size_t frameIndex = 0u; frameIndex < frameCount; ++frameIndex)
    {
        const uint64 frameNumber = static_cast<uint64>(frameIndex);
        const size_t baseOffset = frameIndex * channels;
        float32 frameMaxAbs = 0.0f;

        for (uint32 channelIndex = 0u; channelIndex < channels; ++channelIndex)
        {
            const float32 rawSample = samples[baseOffset + channelIndex];
            ChannelRunState& state = channelStates[channelIndex];

            if (!std::isfinite(rawSample))
            {
                if (nonFiniteCount == 0u)
                    firstNonFiniteFrame = frameNumber;
                lastNonFiniteFrame = frameNumber;
                ++nonFiniteCount;
                EmitClippingRunIfLong(report, channelIndex, state, frameNumber, m_Thresholds);
                EmitTruePeakRun(report, channelIndex, state, frameNumber, m_Thresholds.MaxTruePeakDbTp);
                continue;
            }

            const float32 magnitude = std::fabs(rawSample);
            frameMaxAbs = std::max(frameMaxAbs, magnitude);
            report.MaxSamplePeakLinear =
                std::max(report.MaxSamplePeakLinear, static_cast<float64>(magnitude));
            state.SampleSum += static_cast<float64>(rawSample);

            if (magnitude >= m_Thresholds.ClippingSampleThreshold)
            {
                if (!state.InClipRun)
                {
                    state.InClipRun = true;
                    state.ClipStartFrame = frameNumber;
                }
            }
            else
            {
                EmitClippingRunIfLong(report, channelIndex, state, frameNumber, m_Thresholds);
            }

            if (channelIndex < kMaxDspChannels)
            {
                const float32 sampleTruePeak = truePeakDetector.ProcessSample(rawSample, channelIndex);
                if (sampleTruePeak > truePeakCeilingLinear)
                {
                    if (!state.InTruePeakRun)
                    {
                        state.InTruePeakRun = true;
                        state.TruePeakStartFrame = frameNumber;
                    }
                    state.TruePeakMaxLinear = std::max(state.TruePeakMaxLinear, sampleTruePeak);
                }
                else
                {
                    EmitTruePeakRun(
                        report, channelIndex, state, frameNumber, m_Thresholds.MaxTruePeakDbTp);
                }
            }
        }

        if (frameMaxAbs < silenceLinear)
        {
            if (!inSilenceRun)
            {
                inSilenceRun = true;
                silenceStartFrame = frameNumber;
            }
        }
        else if (inSilenceRun)
        {
            EmitSilenceRunIfLong(
                report, silenceStartFrame, frameNumber, minSilenceFrames, m_Thresholds.MinSilenceDropoutMs);
            inSilenceRun = false;
        }
    }

    const uint64 totalFrames = static_cast<uint64>(frameCount);
    if (inSilenceRun)
    {
        EmitSilenceRunIfLong(
            report, silenceStartFrame, totalFrames, minSilenceFrames, m_Thresholds.MinSilenceDropoutMs);
    }

    if (nonFiniteCount > 0u)
    {
        AudioQaFinding finding{};
        finding.Type = AudioQaIssueType::NonFiniteSample;
        finding.Severity = AudioQaSeverity::Error;
        finding.Channel = kAudioQaAllChannels;
        finding.StartFrame = firstNonFiniteFrame;
        finding.EndFrame = lastNonFiniteFrame + 1u;
        finding.MeasuredValue = static_cast<float64>(nonFiniteCount);
        finding.ThresholdValue = 0.0;
        finding.Message = "Detected " + std::to_string(nonFiniteCount) + " non-finite samples";
        report.Findings.push_back(std::move(finding));
    }

    // Check trailing true-peak FIR tail for peaks sitting near the buffer boundary.
    truePeakDetector.FlushTail(measuredChannels);

    report.ChannelDcOffsets.resize(channels, 0.0);
    for (uint32 channelIndex = 0u; channelIndex < channels; ++channelIndex)
    {
        ChannelRunState& state = channelStates[channelIndex];
        EmitClippingRunIfLong(report, channelIndex, state, totalFrames, m_Thresholds);
        EmitTruePeakRun(report, channelIndex, state, totalFrames, m_Thresholds.MaxTruePeakDbTp);

        const float64 dcOffset = state.SampleSum / static_cast<float64>(totalFrames);
        report.ChannelDcOffsets[channelIndex] = dcOffset;
        if (std::fabs(dcOffset) > static_cast<float64>(m_Thresholds.MaxAbsDcOffset))
        {
            AudioQaFinding finding{};
            finding.Type = AudioQaIssueType::DcOffsetExceeded;
            finding.Severity = AudioQaSeverity::Error;
            finding.Channel = channelIndex;
            finding.StartFrame = 0u;
            finding.EndFrame = totalFrames;
            finding.MeasuredValue = dcOffset;
            finding.ThresholdValue = static_cast<float64>(m_Thresholds.MaxAbsDcOffset);
            finding.Message = "DC offset " + FormatFixedPlaces(dcOffset, 4) +
                              " exceeded +/-" +
                              FormatFixedPlaces(static_cast<float64>(m_Thresholds.MaxAbsDcOffset), 4) +
                              " on channel " + std::to_string(channelIndex);
            report.Findings.push_back(std::move(finding));
        }
    }

    report.IntegratedLufs = loudnessMeter.GetIntegratedLufs();
    report.MaxTruePeakDbTp = truePeakDetector.GetMaxTruePeakDbTp();

    if (report.MaxTruePeakDbTp > static_cast<float64>(m_Thresholds.MaxTruePeakDbTp) &&
        report.CountByType(AudioQaIssueType::TruePeakExceeded) == 0u)
    {
        const uint64 tailFrames = std::min<uint64>(totalFrames, TruePeakDetector::GetGroupDelayFrames());
        AudioQaFinding finding{};
        finding.Type = AudioQaIssueType::TruePeakExceeded;
        finding.Severity = AudioQaSeverity::Error;
        finding.Channel = kAudioQaAllChannels;
        finding.StartFrame = totalFrames - tailFrames;
        finding.EndFrame = totalFrames;
        finding.MeasuredValue = report.MaxTruePeakDbTp;
        finding.ThresholdValue = static_cast<float64>(m_Thresholds.MaxTruePeakDbTp);
        finding.Message = "Trailing true peak " + FormatFixedPlaces(report.MaxTruePeakDbTp, 2) +
                          " dBTP exceeded " +
                          FormatFixedPlaces(static_cast<float64>(m_Thresholds.MaxTruePeakDbTp), 2) +
                          " dBTP";
        report.Findings.push_back(std::move(finding));
    }

    if (m_Thresholds.CheckLoudnessWindow && loudnessMeter.HasMomentaryWindow())
    {
        const float64 minLufs = std::min(m_Thresholds.TargetMinLufs, m_Thresholds.TargetMaxLufs);
        const float64 maxLufs = std::max(m_Thresholds.TargetMinLufs, m_Thresholds.TargetMaxLufs);
        if (report.IntegratedLufs < minLufs || report.IntegratedLufs > maxLufs)
        {
            const float64 bound = (report.IntegratedLufs < minLufs) ? minLufs : maxLufs;
            AudioQaFinding finding{};
            finding.Type = AudioQaIssueType::LoudnessOutOfWindow;
            finding.Severity = AudioQaSeverity::Error;
            finding.Channel = kAudioQaAllChannels;
            finding.StartFrame = 0u;
            finding.EndFrame = totalFrames;
            finding.MeasuredValue = report.IntegratedLufs;
            finding.ThresholdValue = bound;
            finding.Message = "Integrated loudness " + FormatFixedPlaces(report.IntegratedLufs, 2) +
                              " LUFS outside [" + FormatFixedPlaces(minLufs, 1) + ", " +
                              FormatFixedPlaces(maxLufs, 1) + "] LUFS";
            report.Findings.push_back(std::move(finding));
        }
    }

    report.Passed = !report.HasErrors();
    return report;
}

} // namespace GameEngine::Audio
