#pragma once

#include "CreatorEditCommand.h"

#include <cstdint>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace GameEngine::CreatorSession
{

/// Four-pointer state separation:
///  - DocumentRevision: authoritative document state revision (monotonic)
///  - ActiveRuntimeRevision: last revision ACKed by the live runtime/preview
///  - ActiveCheckpointId: last durable known-good checkpoint id
///  - ActiveArtifactDigest: content digest of the active playable artifact
struct SessionPointers
{
    uint64_t DocumentRevision = 0;
    uint64_t ActiveRuntimeRevision = 0;
    std::string ActiveCheckpointId;
    std::string ActiveArtifactDigest;
};

/// Pinned user goal/requirement record decoupled from disposable AI transcripts.
struct IntentRecord
{
    std::string IntentId;
    std::string Summary;
    std::vector<std::string> AcceptanceCriteria;
    uint64_t CreatedAtRevision = 0;
    bool Active = true;
};

/// Durable snapshot of authoritative state at a specific revision and artifact.
struct CheckpointRecord
{
    std::string CheckpointId;
    uint64_t DocumentRevision = 0;
    std::string ArtifactDigest;
    std::string Label;
    nlohmann::json DocumentSnapshot = nlohmann::json::object();
    bool Verified = false;
};

/// Staged conflicting edit kept aside instead of clobbering authoritative state.
struct ConflictCandidate
{
    std::string CandidateId;
    EditCommand Command;
    std::string Reason;
    uint64_t ObservedDocumentRevision = 0;
};

enum class SessionPhase : uint8_t
{
    Recovering,
    Ready,
};

enum class ApplyOutcome : uint8_t
{
    Applied,
    Coalesced,
    DuplicateNoOp,
    RebasedAndApplied,
    StaleEpochRejected,
    ConflictNeedsCandidate,
    ValidationFailed,
};

struct ApplyResult
{
    ApplyOutcome Outcome = ApplyOutcome::ValidationFailed;
    uint64_t ResultingDocumentRevision = 0;
    bool RuntimeAckPending = false;
    std::string Message;
    std::string ConflictCandidateId;
};

std::string_view ToString(SessionPhase phase);
std::string_view ToString(ApplyOutcome outcome);

/// Authoritative session state machine for fast-path edits, four-pointer tracking,
/// optimistic non-overlapping rebase, undo/redo, checkpoints, intents, and WAL recovery.
class CreatorSession
{
public:
    CreatorSession() = default;

    /// Transitions Recovering -> Ready for a new session epoch, replaying the attached
    /// journal first if one exists on disk.
    void BeginSession(uint64_t epoch);

    /// Binds a JSONL journal file path for durable append-only logging and recovery.
    void AttachJournalPath(std::filesystem::path journalPath);

    /// Replays a JSONL journal file, tolerating a truncated final line from a crash.
    /// Returns the number of valid journal records applied.
    size_t RecoverFromJournal(const std::filesystem::path& journalPath);

    SessionPhase Phase() const { return m_Phase; }
    uint64_t Epoch() const { return m_Epoch; }
    const SessionPointers& Pointers() const { return m_Pointers; }
    const nlohmann::json& Document() const { return m_Document; }
    bool IsRuntimeInSync() const { return m_Pointers.ActiveRuntimeRevision == m_Pointers.DocumentRevision; }

    size_t UndoDepth() const { return m_UndoStack.size(); }
    size_t RedoDepth() const { return m_RedoStack.size(); }

    const std::vector<IntentRecord>& Intents() const { return m_Intents; }
    const std::vector<CheckpointRecord>& Checkpoints() const { return m_Checkpoints; }
    const std::vector<ConflictCandidate>& ConflictCandidates() const { return m_ConflictCandidates; }

    ApplyResult ApplyEdit(EditCommand cmd);

    /// Deterministic undo/redo; each advances DocumentRevision monotonically so runtime
    /// ACK ordering never becomes ambiguous.
    bool Undo();
    bool Redo();

    /// Records explicit runtime ACK for a revision. Rejects wrong epoch, revisions ahead
    /// of DocumentRevision, or backwards ACKs.
    bool AckRuntimeRevision(uint64_t epoch, uint64_t appliedRevision, std::string artifactDigest = {});

    CheckpointRecord CreateCheckpoint(std::string label, std::string artifactDigest = {}, bool verified = false);
    bool RestoreCheckpoint(std::string_view checkpointId);

    bool PinIntent(IntentRecord intent);

    nlohmann::json GetEntityComponent(std::string_view entityId, std::string_view componentName) const;
    nlohmann::json StatusJson() const;

private:
    struct CommittedEntry
    {
        uint64_t Revision = 0;
        EditCommand Command;
    };

    void ApplyPatchToDocument(const std::string& entityId,
                              const std::string& componentName,
                              const nlohmann::json& patch);
    nlohmann::json CaptureInversePatch(const std::string& entityId,
                                       const std::string& componentName,
                                       const nlohmann::json& patch) const;
    void AppendJournalRecord(const nlohmann::json& record);
    bool ReplayJournalRecord(const nlohmann::json& record);

    SessionPhase m_Phase = SessionPhase::Recovering;
    uint64_t m_Epoch = 1;
    SessionPointers m_Pointers;
    nlohmann::json m_Document = nlohmann::json::object();

    std::vector<EditCommand> m_UndoStack;
    std::vector<EditCommand> m_RedoStack;
    std::vector<CommittedEntry> m_History;
    std::unordered_set<std::string> m_SeenOperationIds;

    std::vector<IntentRecord> m_Intents;
    std::vector<CheckpointRecord> m_Checkpoints;
    std::vector<ConflictCandidate> m_ConflictCandidates;
    uint64_t m_NextCheckpointSeq = 1;
    uint64_t m_NextConflictSeq = 1;

    std::filesystem::path m_JournalPath;
    bool m_ReplayingJournal = false;
};

} // namespace GameEngine::CreatorSession
