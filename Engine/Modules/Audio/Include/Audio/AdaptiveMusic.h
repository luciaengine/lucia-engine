#pragma once

#include "Types/Types.h"

#include <optional>
#include <span>
#include <vector>

namespace GameEngine::Audio
{

/// Musical meter expressed as beats per bar over beat note value.
struct TimeSignature
{
    uint32 BeatsPerBar = 4u;
    uint32 BeatUnit = 4u;
};

/// Continuous and quantized musical position tracked by a BeatClock.
struct MusicalPosition
{
    uint64 Bar = 0u;
    uint32 BeatInBar = 0u;
    uint32 SubBeat = 0u;
    float64 TotalBeats = 0.0;
    float64 PhaseInBeat = 0.0;
    float64 PhaseInBar = 0.0;
    float64 PhaseInLoop = 0.0;
};

/// Musical boundary crossed while advancing a BeatClock.
struct BeatBoundaryEvent
{
    uint64 Bar = 0u;
    uint32 BeatInBar = 0u;
    uint32 SubBeat = 0u;
    float64 TotalBeats = 0.0;
    float64 ExactTimeSeconds = 0.0;
    bool IsBeat = false;
    bool IsBar = false;
    bool IsLoop = false;
};

/// High-precision beat/bar/loop clock supporting both wall-time and sample-accurate stepping.
class BeatClock
{
  public:
    explicit BeatClock(float64 bpm = 120.0,
                       TimeSignature timeSignature = {},
                       uint32 subBeatsPerBeat = 4u,
                       uint32 loopLengthBars = 4u);

    void SetBpm(float64 bpm);
    float64 GetBpm() const { return m_Bpm; }

    void SetTimeSignature(TimeSignature timeSignature);
    TimeSignature GetTimeSignature() const { return m_TimeSignature; }

    void SetSubBeatsPerBeat(uint32 subBeatsPerBeat);
    uint32 GetSubBeatsPerBeat() const { return m_SubBeatsPerBeat; }

    void SetLoopLengthBars(uint32 loopLengthBars);
    uint32 GetLoopLengthBars() const { return m_LoopLengthBars; }

    void Reset();

    /// Advances the clock by `deltaSeconds` and returns all crossed sub-beat, beat, bar, and loop boundaries.
    std::vector<BeatBoundaryEvent> Advance(float64 deltaSeconds);

    /// Advances the clock by an exact number of audio sample frames at `sampleRate`.
    std::vector<BeatBoundaryEvent> AdvanceSamples(uint64 sampleFrames, uint32 sampleRate);

    MusicalPosition GetPosition() const;
    float64 GetElapsedSeconds() const { return m_ElapsedSeconds; }
    float64 GetSecondsPerBeat() const { return 60.0 / m_Bpm; }
    float64 GetSecondsPerBar() const
    {
        return GetSecondsPerBeat() * static_cast<float64>(m_TimeSignature.BeatsPerBar);
    }

    float64 GetBeatsUntilNextBeat() const;
    float64 GetBeatsUntilNextBar() const;
    float64 GetBeatsUntilNextLoop() const;

  private:
    void SyncNextSubBeatIndex();

    float64 m_Bpm = 120.0;
    TimeSignature m_TimeSignature{};
    uint32 m_SubBeatsPerBeat = 4u;
    uint32 m_LoopLengthBars = 4u;
    float64 m_TotalBeats = 0.0;
    float64 m_ElapsedSeconds = 0.0;
    uint64 m_NextSubBeatIndex = 1u;
};

/// Musical boundary at which a queued segment transition executes.
enum class MusicQuantization : uint8
{
    Immediate,
    NextBeat,
    NextBar,
    NextLoop,
};

/// Emitted when a music segment transition executes.
struct MusicTransitionEvent
{
    uint32 FromSegmentId = 0u;
    uint32 ToSegmentId = 0u;
    MusicQuantization Quantization = MusicQuantization::NextBar;
    float64 TriggerTimeSeconds = 0.0;
    uint64 Bar = 0u;
    uint32 BeatInBar = 0u;
};

/// Pending transition awaiting its quantized boundary.
struct PendingTransition
{
    uint32 TargetSegmentId = 0u;
    MusicQuantization Quantization = MusicQuantization::NextBar;
};

/// Schedules segment transitions cleanly onto exact musical boundaries from a BeatClock.
class TransitionScheduler
{
  public:
    void SetActiveSegment(uint32 segmentId);
    uint32 GetActiveSegment() const { return m_ActiveSegmentId; }

    bool HasPendingTransition() const { return m_Pending.has_value(); }
    std::optional<PendingTransition> GetPendingTransition() const { return m_Pending; }
    void CancelPendingTransition();

    /// Requests a switch to `targetSegmentId`. `Immediate` executes synchronously and returns
    /// the event; quantized modes queue the request and return `std::nullopt`.
    std::optional<MusicTransitionEvent> RequestTransition(uint32 targetSegmentId,
                                                          MusicQuantization quantization,
                                                          const BeatClock& clock);

    /// Evaluates queued transitions against boundary events returned by `BeatClock::Advance*`.
    std::vector<MusicTransitionEvent> ProcessBoundaries(
        std::span<const BeatBoundaryEvent> boundaries);

  private:
    uint32 m_ActiveSegmentId = 0u;
    std::optional<PendingTransition> m_Pending;
};

/// Gain interpolation curve applied during vertical stem crossfades.
enum class StemFadeCurve : uint8
{
    Linear,
    EqualPower,
    LogarithmicDb,
    SmoothStep,
};

/// Configuration for a single adaptive vertical music stem.
struct StemConfig
{
    uint32 Id = 0u;
    String Name;
    float32 IntensityMin = 0.0f;
    float32 IntensityFull = 0.5f;
    float32 IntensityFadeOutStart = 1.1f;
    float32 IntensityFadeOutEnd = 1.2f;
    float32 BaseGain = 1.0f;
    float32 FadeInSeconds = 0.25f;
    float32 FadeOutSeconds = 0.5f;
    StemFadeCurve Curve = StemFadeCurve::EqualPower;
    bool Muted = false;
    bool Solo = false;
    bool Enabled = true;
};

/// Vertical stem mixer driving smooth intensity-based crossfades with mute, solo, and fade-in/out.
class StemMixer
{
  public:
    bool AddStem(const StemConfig& config);
    bool RemoveStem(uint32 stemId);
    void Clear();
    size_t GetStemCount() const { return m_Stems.size(); }

    void SetIntensity(float32 intensity);
    float32 GetIntensity() const { return m_Intensity; }

    void SetStemMuted(uint32 stemId, bool muted);
    void SetStemSolo(uint32 stemId, bool solo);
    void SetStemBaseGain(uint32 stemId, float32 baseGain);
    void SetStemFadeCurve(uint32 stemId, StemFadeCurve curve);
    void SetStemEnabled(uint32 stemId, bool enabled);

    void Advance(float32 deltaSeconds);
    void SnapToTargets();

    float32 GetStemGain(uint32 stemId) const;
    float32 GetStemGainDb(uint32 stemId) const;
    float32 GetStemTargetGain(uint32 stemId) const;

    static float32 LinearToDecibels(float32 linearGain);
    static float32 DecibelsToLinear(float32 decibels);
    static float32 ApplyFadeCurve(float32 normalizedLevel, StemFadeCurve curve);

  private:
    struct StemState
    {
        StemConfig Config{};
        float32 CurrentLevel = 0.0f;
        float32 TargetLevel = 0.0f;
    };

    StemState* FindStem(uint32 stemId);
    const StemState* FindStem(uint32 stemId) const;
    void RecomputeTargets();
    bool HasAnySolo() const;

    std::vector<StemState> m_Stems;
    float32 m_Intensity = 0.0f;
};

} // namespace GameEngine::Audio
