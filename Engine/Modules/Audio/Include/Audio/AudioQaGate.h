#pragma once

#include "Audio/LoudnessMeter.h"
#include "Types/Types.h"

#include <span>
#include <vector>

namespace GameEngine::Audio
{

inline constexpr uint32 kAudioQaAllChannels = 0xFFFFFFFFu;

/// Severity attached to an AudioQaFinding.
enum class AudioQaSeverity : uint8
{
    Info = 0,
    Warning,
    Error,
};

/// Category of defect reported by AudioQaGate.
enum class AudioQaIssueType : uint8
{
    DigitalClipping = 0,
    TruePeakExceeded,
    SilenceDropout,
    DcOffsetExceeded,
    LoudnessOutOfWindow,
    NonFiniteSample,
};

/// Structured defect emitted during automated audio QA analysis.
struct AudioQaFinding
{
    AudioQaIssueType Type = AudioQaIssueType::DigitalClipping;
    AudioQaSeverity Severity = AudioQaSeverity::Error;
    uint32 Channel = kAudioQaAllChannels;
    uint64 StartFrame = 0u;
    uint64 EndFrame = 0u;
    float64 MeasuredValue = 0.0;
    float64 ThresholdValue = 0.0;
    String Message;
};

/// Thresholds evaluated by AudioQaGate::AnalyzeInterleaved.
struct AudioQaThresholds
{
    float32 ClippingSampleThreshold = 0.9999f;
    uint32 MinClippingRunFrames = 3u;
    float32 MaxTruePeakDbTp = -1.0f;
    float32 SilenceThresholdDb = -60.0f;
    float32 MinSilenceDropoutMs = 250.0f;
    float32 MaxAbsDcOffset = 0.005f;
    bool CheckLoudnessWindow = true;
    float64 TargetMinLufs = -24.0;
    float64 TargetMaxLufs = -14.0;
};

/// Aggregated metrics and findings produced by AudioQaGate.
struct AudioQaReport
{
    bool Passed = true;
    uint32 SampleRate = 48000u;
    uint32 Channels = 0u;
    uint64 TotalFrames = 0u;
    float64 IntegratedLufs = kMinLoudnessLufs;
    float64 MaxTruePeakDbTp = kMinLoudnessLufs;
    float64 MaxSamplePeakLinear = 0.0;
    std::vector<float64> ChannelDcOffsets;
    std::vector<AudioQaFinding> Findings;

    bool HasErrors() const;
    size_t CountByType(AudioQaIssueType type) const;
};

/// Automated QA validator checking clipping, true peaks, silence dropouts, DC offset, and LUFS.
/// Thread safety: stateless and safe to call concurrently across buffers.
class AudioQaGate
{
  public:
    explicit AudioQaGate(const AudioQaThresholds& thresholds = {});

    void SetThresholds(const AudioQaThresholds& thresholds);
    const AudioQaThresholds& GetThresholds() const { return m_Thresholds; }

    AudioQaReport AnalyzeInterleaved(std::span<const float32> samples,
                                     uint32 channels,
                                     uint32 sampleRate) const;

  private:
    AudioQaThresholds m_Thresholds{};
};

} // namespace GameEngine::Audio
