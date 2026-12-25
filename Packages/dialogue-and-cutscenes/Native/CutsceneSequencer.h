#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace GameEngine::DialogueAndCutscenes
{

struct CueHandle
{
    std::uint64_t Value = 0;

    bool IsValid() const { return Value != 0; }
    bool operator==(const CueHandle& other) const = default;
};

struct CueDefinition
{
    std::string CueType;
    std::string Payload;
    float DelaySeconds = 0.0f;
    std::string WaitForMessage;
    float DurationSeconds = 0.0f;
};

enum class CueState : std::uint8_t
{
    Waiting,
    Active,
    Completed,
    Cancelled
};

const char* CueStateLabel(CueState state);

enum class CueLineEndReason : std::uint8_t
{
    None,
    Completed,
    Skipped,
    Interrupted
};

const char* CueLineEndReasonLabel(CueLineEndReason reason);

struct ActiveCueSnapshot
{
    CueHandle Handle;
    std::size_t DefinitionIndex = 0;
    std::string CueType;
    std::string Payload;
    std::string WaitForMessage;
    float DelayRemainingSeconds = 0.0f;
    float ElapsedActiveSeconds = 0.0f;
    float DurationSeconds = 0.0f;
    CueState State = CueState::Waiting;
};

enum class CueEventKind : std::uint8_t
{
    Spawned,
    MessagePosted,
    Activated,
    Completed,
    Cancelled
};

const char* CueEventKindLabel(CueEventKind kind);

struct CueEventRecord
{
    CueEventKind Kind = CueEventKind::Spawned;
    CueHandle Handle;
    std::string CueType;
    std::string Detail;
};

// Clean-room per-line timed cutscene cue sequencer.
//
// Each BeginLine() call cancels any remaining cues from the previous line via
// OnCancel, resets per-line message gates, and spawns fresh short-lived CueHandles.
// Calling Step(dt) advances delays, releases cues gated by PostMessage(), invokes
// OnActivate/OnComplete deterministically, and retires finished handles so no cues leak.
// Calling SkipLine() or Interrupt() cleanly invokes OnCancel for every waiting or
// active handle and retires them immediately.
class CutsceneSequencer
{
public:
    using CueCallback = std::function<void(const ActiveCueSnapshot&)>;

    void SetOnActivate(CueCallback callback) { m_OnActivate = std::move(callback); }
    void SetOnComplete(CueCallback callback) { m_OnComplete = std::move(callback); }
    void SetOnCancel(CueCallback callback) { m_OnCancel = std::move(callback); }

    std::vector<CueHandle> BeginLine(std::span<const CueDefinition> cues);

    // Advances waiting delays and active cue durations by deltaSeconds (clamped >= 0).
    // Safe against re-entrant SkipLine(), Interrupt(), BeginLine(), or Reset() inside callbacks.
    void Step(float deltaSeconds);

    // Marks a message gate as satisfied for the current line.
    // Waiting cues gated on this message activate on the next Step() call.
    void PostMessage(std::string_view message);

    // Cancels all waiting and active cues for the current line and invokes OnCancel on each.
    void SkipLine();

    // Interrupts the current line with the same clean teardown guarantees as SkipLine().
    void Interrupt();

    // Tears down any live cues via OnCancel and clears counters, messages, and event log.
    void Reset();

    bool HasLiveCues() const { return !m_LiveCues.empty(); }
    bool IsLineComplete() const { return m_LineStarted && m_LiveCues.empty(); }
    std::size_t GetLiveCueCount() const { return m_LiveCues.size(); }
    std::size_t GetCompletedCount() const { return m_CompletedCount; }
    std::size_t GetCancelledCount() const { return m_CancelledCount; }
    std::size_t GetSkipCount() const { return m_SkipCount; }
    CueLineEndReason GetLastEndReason() const { return m_LastEndReason; }

    std::vector<ActiveCueSnapshot> GetLiveCues() const;
    const std::unordered_set<std::string>& GetReceivedMessages() const { return m_ReceivedMessages; }
    const std::vector<CueEventRecord>& GetEventLog() const { return m_EventLog; }

private:
    void CancelAllLive(CueLineEndReason reason);
    void RecordEvent(CueEventKind kind, CueHandle handle, std::string cueType, std::string detail);
    bool IsMessageSatisfied(const std::string& message) const;

    std::vector<ActiveCueSnapshot> m_LiveCues;
    std::unordered_set<std::string> m_ReceivedMessages;
    std::vector<CueEventRecord> m_EventLog;

    std::uint64_t m_NextHandleId = 1;
    std::uint64_t m_LineGeneration = 0;
    std::size_t m_CompletedCount = 0;
    std::size_t m_CancelledCount = 0;
    std::size_t m_SkipCount = 0;
    CueLineEndReason m_LastEndReason = CueLineEndReason::None;
    bool m_LineStarted = false;

    CueCallback m_OnActivate;
    CueCallback m_OnComplete;
    CueCallback m_OnCancel;
};

} // namespace GameEngine::DialogueAndCutscenes
