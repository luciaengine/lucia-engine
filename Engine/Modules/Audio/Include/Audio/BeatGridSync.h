#pragma once

#include "Audio/AdaptiveMusic.h"
#include "Types/Types.h"

#include <span>
#include <vector>

namespace GameEngine::Audio
{

/// Authored tempo-map entry defining BPM and meter starting at `StartBeat`.
/// Uses BeatClock's convention: `secondsPerBeat = 60.0 / Bpm` and bar length is `BeatsPerBar` beats.
struct TempoMapEntry
{
    float64 StartBeat = 0.0;
    float64 Bpm = 120.0;
    TimeSignature Meter{};
};

/// Sample-accurate musical position resolved against a BeatGridSync tempo map.
struct BeatGridPosition
{
    uint64 SampleIndex = 0u;
    float64 TimeSeconds = 0.0;
    float64 TotalBeats = 0.0;
    uint64 Bar = 0u;
    uint32 BeatInBar = 0u;
    float64 PhaseInBeat = 0.0;
    float64 PhaseInBar = 0.0;
    float64 Bpm = 120.0;
    TimeSignature Meter{};
    size_t SegmentIndex = 0u;
};

/// Multi-segment BPM and time-signature tempo map with sample-accurate queries and quantization.
/// Thread safety: read-only query methods are safe to call concurrently after map configuration.
class BeatGridSync
{
  public:
    explicit BeatGridSync(uint32 sampleRate = 48000u,
                          float64 defaultBpm = 120.0,
                          TimeSignature defaultMeter = {});

    void SetSampleRate(uint32 sampleRate);
    uint32 GetSampleRate() const { return m_SampleRate; }

    /// Replaces the tempo map with `entries`, sorted by StartBeat; duplicate StartBeat keeps the last.
    void SetTempoMap(std::span<const TempoMapEntry> entries);
    void Clear(float64 defaultBpm = 120.0, TimeSignature defaultMeter = {});
    size_t GetSegmentCount() const { return m_Segments.size(); }

    BeatGridPosition GetPositionAtSample(uint64 sampleIndex) const;
    float64 SampleToBeat(uint64 sampleIndex) const;
    uint64 BeatToSample(float64 totalBeats) const;
    float64 BeatToSeconds(float64 totalBeats) const;
    float64 SecondsToBeat(float64 seconds) const;

    /// Snaps `sampleIndex` forward to a beat boundary (stays put on exact match if `includeCurrent`).
    uint64 QuantizeToNextBeat(uint64 sampleIndex, bool includeCurrent = true) const;

    /// Snaps `sampleIndex` forward to a bar boundary, honoring meter changes at segment starts.
    uint64 QuantizeToNextBar(uint64 sampleIndex, bool includeCurrent = true) const;

    /// Snaps `sampleIndex` forward to a beat subdivision (e.g., 4 for 16th notes in 4/4).
    uint64 QuantizeToNextSubdivision(uint64 sampleIndex,
                                     uint32 subdivisionsPerBeat,
                                     bool includeCurrent = true) const;

  private:
    struct CompiledSegment
    {
        float64 StartBeat = 0.0;
        float64 StartTimeSeconds = 0.0;
        float64 Bpm = 120.0;
        TimeSignature Meter{};
        uint64 StartBar = 0u;
    };

    size_t FindSegmentByBeat(float64 totalBeats) const;
    size_t FindSegmentByTime(float64 timeSeconds) const;
    uint64 QuantizeToStep(uint64 sampleIndex, float64 stepBeats, bool includeCurrent) const;

    uint32 m_SampleRate = 48000u;
    std::vector<CompiledSegment> m_Segments;
};

} // namespace GameEngine::Audio
