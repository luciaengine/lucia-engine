#pragma once

#include "Types/Types.h"

#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::Input
{

enum class RecordedEventKind : uint8
{
    Key = 0,
    MouseButton,
    MouseMove,
    MouseScroll,
    GamepadAxis,
    GamepadButton,
    Touch,
    Marker,
};

struct RecordedInputEvent
{
    uint64 FrameIndex = 0;
    RecordedEventKind Kind = RecordedEventKind::Key;
    int32 Code = 0;
    int32 Action = 0;
    int32 Modifiers = 0;
    float32 ValueX = 0.0f;
    float32 ValueY = 0.0f;
    std::string MarkerName;
};

struct FrameStateCheckpoint
{
    uint64 FrameIndex = 0;
    uint64 StateHash = 0;
};

/// Serializable input recording with per-frame state hashes for deterministic replay verification.
struct InputRecording
{
    static constexpr uint32 kFormatVersion = 1;

    std::string Name;
    uint64 Seed = 0;
    float32 FixedDeltaSeconds = 1.0f / 60.0f;
    uint64 TotalFrames = 0;
    std::vector<RecordedInputEvent> Events;
    std::vector<FrameStateCheckpoint> Checkpoints;

    void RecordEvent(RecordedInputEvent event);
    void RecordMarker(uint64 frameIndex, std::string_view markerName);
    void RecordCheckpoint(uint64 frameIndex, uint64 stateHash);

    /// Returns the first frame index containing a marker matching `markerName`, or false if absent.
    bool FindMarkerFrame(std::string_view markerName, uint64& outFrame) const;

    std::string ToJsonString() const;
    static bool FromJsonString(std::string_view jsonText,
                               InputRecording& outRecording,
                               std::string* outError = nullptr);
};

enum class ReplayState : uint8
{
    Stopped = 0,
    Playing,
    Paused,
    PausedOnDivergence,
    Finished,
};

struct DivergenceInfo
{
    uint64 FrameIndex = 0;
    uint64 ExpectedHash = 0;
    uint64 ActualHash = 0;
};

/// Transport controller for replaying an InputRecording with marker seek and divergence halting.
class InputReplayController
{
  public:
    void Load(const InputRecording* recording);
    void Play();
    void Pause();
    void Stop();
    void SeekToFrame(uint64 frameIndex);
    bool RunToMarker(std::string_view markerName);

    /// Advances by one frame, appends events due on that frame to `outEvents`, and checks `actualStateHash`.
    /// Returns false when paused, finished, or halted on divergence.
    bool StepFrame(std::vector<RecordedInputEvent>& outEvents,
                   uint64* actualStateHash = nullptr);

    ReplayState State() const { return m_State; }
    uint64 CurrentFrame() const { return m_CurrentFrame; }
    const DivergenceInfo& LastDivergence() const { return m_LastDivergence; }
    bool HasDiverged() const { return m_State == ReplayState::PausedOnDivergence; }

  private:
    const InputRecording* m_Recording = nullptr;
    ReplayState m_State = ReplayState::Stopped;
    uint64 m_CurrentFrame = 0;
    uint64 m_StopAtFrame = UINT64_MAX;
    size_t m_NextEventIndex = 0;
    size_t m_NextCheckpointIndex = 0;
    DivergenceInfo m_LastDivergence{};

    void RewindCursorsTo(uint64 frameIndex);
};

struct FrameBudgetSpec
{
    float64 MaxP50Ms = 0.0;
    float64 MaxP95Ms = 0.0;
    float64 MaxP99Ms = 0.0;
    float64 MaxSingleFrameMs = 0.0;
};

struct FrameBudgetReport
{
    size_t SampleCount = 0;
    float64 P50Ms = 0.0;
    float64 P95Ms = 0.0;
    float64 P99Ms = 0.0;
    float64 MaxMs = 0.0;
    bool Passed = true;
    std::string FailureReason;
};

/// Evaluates frame-time percentiles captured during a replay against declared budget ceilings.
class FrameBudgetEvaluator
{
  public:
    static FrameBudgetReport Evaluate(const std::vector<float64>& frameTimesMs,
                                      const FrameBudgetSpec& budget);
};

} // namespace GameEngine::Input
