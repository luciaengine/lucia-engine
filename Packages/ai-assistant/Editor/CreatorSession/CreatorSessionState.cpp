#include "CreatorSessionState.h"

#include "AssetCore/GUID.h"
#include "CreatorStoreIO.h"
#include "Types/StringUtils.h"

#include <chrono>

#include <algorithm>
#include <fstream>
#include <system_error>

namespace GameEngine::CreatorSession
{
namespace
{

nlohmann::json IntentToJson(const IntentRecord& intent)
{
    return nlohmann::json{
        {"intentId", intent.IntentId},
        {"summary", intent.Summary},
        {"acceptanceCriteria", intent.AcceptanceCriteria},
        {"createdAtRevision", intent.CreatedAtRevision},
        {"kind", intent.Kind},
        {"decision", ToString(intent.Decision)},
        {"active", intent.Decision == IntentDecision::Accepted},
    };
}

bool IntentFromJson(const nlohmann::json& json, IntentRecord& out)
{
    if (!json.is_object())
        return false;
    IntentRecord rec;
    rec.IntentId = json.value("intentId", std::string{});
    rec.Summary = json.value("summary", std::string{});
    if (rec.IntentId.empty() || rec.Summary.empty())
        return false;
    if (json.contains("acceptanceCriteria") && json.at("acceptanceCriteria").is_array())
    {
        for (const auto& item : json.at("acceptanceCriteria"))
        {
            if (item.is_string())
                rec.AcceptanceCriteria.push_back(item.get<std::string>());
        }
    }
    rec.CreatedAtRevision = json.value("createdAtRevision", uint64_t{0});
    rec.Kind = json.value("kind", "goal");
    const auto decision = json.value("decision", json.value("active", true) ? "accepted" : "rejected");
    if (decision == "proposed")
        rec.Decision = IntentDecision::Proposed;
    else if (decision == "rejected")
        rec.Decision = IntentDecision::Rejected;
    else if (decision != "accepted")
        return false;
    out = std::move(rec);
    return true;
}

nlohmann::json CheckpointToJson(const CheckpointRecord& cp)
{
    return nlohmann::json{
        {"checkpointId", cp.CheckpointId},
        {"documentRevision", cp.DocumentRevision},
        {"artifactDigest", cp.ArtifactDigest},
        {"label", cp.Label},
        {"documentSnapshot", cp.DocumentSnapshot},
        {"verified", cp.Verified},
    };
}

bool CheckpointFromJson(const nlohmann::json& json, CheckpointRecord& out)
{
    if (!json.is_object())
        return false;
    CheckpointRecord cp;
    cp.CheckpointId = json.value("checkpointId", std::string{});
    if (cp.CheckpointId.empty())
        return false;
    cp.DocumentRevision = json.value("documentRevision", uint64_t{0});
    cp.ArtifactDigest = json.value("artifactDigest", std::string{});
    cp.Label = json.value("label", std::string{});
    if (json.contains("documentSnapshot") && json.at("documentSnapshot").is_object())
        cp.DocumentSnapshot = json.at("documentSnapshot");
    cp.Verified = json.value("verified", false);
    out = std::move(cp);
    return true;
}

} // namespace

std::string_view ToString(IntentDecision decision)
{
    switch (decision)
    {
    case IntentDecision::Proposed: return "proposed";
    case IntentDecision::Accepted: return "accepted";
    case IntentDecision::Rejected: return "rejected";
    }
    return "proposed";
}

std::string_view ToString(SessionPhase phase)
{
    switch (phase)
    {
    case SessionPhase::Recovering: return "recovering";
    case SessionPhase::Ready:      return "ready";
    }
    return "recovering";
}

std::string_view ToString(ApplyOutcome outcome)
{
    switch (outcome)
    {
    case ApplyOutcome::Applied:                return "applied";
    case ApplyOutcome::Coalesced:              return "coalesced";
    case ApplyOutcome::DuplicateNoOp:          return "duplicate_noop";
    case ApplyOutcome::RebasedAndApplied:      return "rebased_and_applied";
    case ApplyOutcome::StaleEpochRejected:     return "stale_epoch_rejected";
    case ApplyOutcome::ConflictNeedsCandidate: return "conflict_needs_candidate";
    case ApplyOutcome::ValidationFailed:       return "validation_failed";
    }
    return "validation_failed";
}

void CreatorSession::AttachJournalPath(std::filesystem::path journalPath)
{
    m_JournalPath = std::move(journalPath);
}

void CreatorSession::BeginSession(uint64_t epoch)
{
    m_JournalSynced = m_JournalPath.empty() || StoreIO::SafeFile(m_JournalPath);
    m_Phase = SessionPhase::Recovering;
    m_Epoch = epoch == 0 ? 1 : epoch;
    m_Document = nlohmann::json::object();
    m_EditHistory.reset();
    m_InterruptedDraft = nullptr;
    m_Pointers = SessionPointers{};
    m_UndoStack.clear();
    m_RedoStack.clear();
    m_History.clear();
    m_Timeline = {};
    m_Origin.clear();
    m_LastRestore = 0;
    m_SeenOperationIds.clear();
    m_Intents.clear();
    m_Checkpoints.clear();
    m_ConflictCandidates.clear();
    m_NextCheckpointSeq = 1;
    m_NextConflictSeq = 1;

    if (!m_JournalPath.empty() && m_JournalSynced)
    {
        std::error_code ec;
        if (std::filesystem::exists(m_JournalPath, ec) && !ec)
            RecoverFromJournal(m_JournalPath);
    }

    m_Phase = SessionPhase::Ready;
}

size_t CreatorSession::RecoverFromJournal(const std::filesystem::path& journalPath)
{
    std::ifstream in(journalPath);
    if (!in.is_open())
    {
        if (journalPath == m_JournalPath)
            m_JournalSynced = false;
        return 0;
    }

    bool missingNewline = false;
    m_ReplayingJournal = true;
    size_t replayed = 0;
    std::string line;
    while (std::getline(in, line))
    {
        missingNewline = in.eof();
        if (line.empty())
            continue;
        nlohmann::json record = nlohmann::json::parse(line, nullptr, false);
        // The last write before a crash can be torn. Later sessions append at
        // a fresh line so their edits remain recoverable.
        if (record.is_discarded() || !record.is_object())
            continue;
        try
        {
            if (ReplayJournalRecord(record))
            {
                m_Timeline.Observe(record, m_Pointers.DocumentRevision, m_UndoStack);
                ++replayed;
            }
        }
        catch (const nlohmann::json::exception&)
        {
            continue;
        }
    }
    if (journalPath == m_JournalPath && in.bad())
        m_JournalSynced = false;
    in.close();
    if (m_JournalSynced && missingNewline && journalPath == m_JournalPath)
        m_JournalSynced = static_cast<bool>(std::ofstream(m_JournalPath, std::ios::app) << std::endl);
    m_ReplayingJournal = false;
    if (InPlay())
        FinishPlay({}, true);
    return replayed;
}

nlohmann::json CreatorSession::CaptureInversePatch(const std::string& entityId,
                                                   const std::string& componentName,
                                                   const nlohmann::json& patch) const
{
    nlohmann::json inverse = nlohmann::json::object();
    const nlohmann::json* comp = nullptr;
    if (m_Document.is_object())
    {
        auto entIt = m_Document.find(entityId);
        if (entIt != m_Document.end() && entIt->is_object())
        {
            auto compIt = entIt->find(componentName);
            if (compIt != entIt->end() && compIt->is_object())
                comp = &(*compIt);
        }
    }
    for (auto it = patch.begin(); it != patch.end(); ++it)
    {
        if (comp && comp->contains(it.key()))
            inverse[it.key()] = comp->at(it.key());
        else
            inverse[it.key()] = nullptr; // Sentinel: key did not exist prior to patch.
    }
    return inverse;
}

void CreatorSession::ApplyPatchToDocument(const std::string& entityId,
                                          const std::string& componentName,
                                          const nlohmann::json& patch)
{
    if (!m_Document.is_object())
        m_Document = nlohmann::json::object();
    if (!m_Document.contains(entityId) || !m_Document[entityId].is_object())
        m_Document[entityId] = nlohmann::json::object();
    if (!m_Document[entityId].contains(componentName) || !m_Document[entityId][componentName].is_object())
        m_Document[entityId][componentName] = nlohmann::json::object();

    auto& comp = m_Document[entityId][componentName];
    for (auto it = patch.begin(); it != patch.end(); ++it)
    {
        if (it.value().is_null())
            comp.erase(it.key());
        else
            comp[it.key()] = it.value();
    }
}

ApplyResult CreatorSession::ApplyEdit(EditCommand cmd, const LiveWrite& write)
{
    ApplyResult result;
    result.ResultingDocumentRevision = m_Pointers.DocumentRevision;
    result.RuntimeAckPending = !IsRuntimeInSync();

    if (m_Phase != SessionPhase::Ready && !m_ReplayingJournal)
    {
        result.Outcome = ApplyOutcome::ValidationFailed;
        result.Message = "CreatorSession is not in Ready phase.";
        return result;
    }

    if (!ValidateEditCommand(cmd, result.Message))
    {
        result.Outcome = ApplyOutcome::ValidationFailed;
        return result;
    }

    if (!m_ReplayingJournal && cmd.ProjectSessionEpoch != 0 && cmd.ProjectSessionEpoch != m_Epoch)
    {
        result.Outcome = ApplyOutcome::StaleEpochRejected;
        result.Message = "Rejected stale EditCommand from epoch "
                       + std::to_string(cmd.ProjectSessionEpoch)
                       + " (active epoch " + std::to_string(m_Epoch) + ").";
        return result;
    }

    if (m_SeenOperationIds.contains(cmd.OperationId))
    {
        result.Outcome = ApplyOutcome::DuplicateNoOp;
        result.Message = "Duplicate operationId ignored idempotently.";
        return result;
    }

    bool rebased = false;
    if (!m_ReplayingJournal && (cmd.ExpectedDocumentRevision > m_Pointers.DocumentRevision
        || (write && cmd.ExpectedDocumentRevision < m_LastRestore)))
    {
        result.Message = "The document changed. Read the current tuning keys and try again.";
        return result;
    }
    if (!m_ReplayingJournal && (write || cmd.ExpectedDocumentRevision != 0)
        && cmd.ExpectedDocumentRevision < m_Pointers.DocumentRevision)
    {
        for (const CommittedEntry& entry : m_History)
        {
            if (entry.Revision <= cmd.ExpectedDocumentRevision)
                continue;
            if (DoEditPatchesOverlap(entry.Command, cmd))
            {
                ConflictCandidate candidate;
                candidate.CandidateId = "conflict-" + std::to_string(m_NextConflictSeq++);
                candidate.Command = std::move(cmd);
                candidate.ObservedDocumentRevision = m_Pointers.DocumentRevision;
                candidate.Reason = "Overlapping edit against committed revision "
                                 + std::to_string(entry.Revision);
                const std::string id = candidate.CandidateId;
                const std::string reason = candidate.Reason;
                m_ConflictCandidates.push_back(std::move(candidate));

                result.Outcome = ApplyOutcome::ConflictNeedsCandidate;
                result.ConflictCandidateId = id;
                result.Message = reason;
                return result;
            }
        }
        rebased = true;
    }

    cmd.ProjectSessionEpoch = m_Epoch;
    if (!m_ReplayingJournal || !cmd.InversePatch.is_object() || cmd.InversePatch.empty())
        cmd.InversePatch = CaptureInversePatch(cmd.TargetEntityId, cmd.ComponentName, cmd.TypedPatch);

    if (write && !write(cmd, cmd.InversePatch, result.Message))
        return result;
    ApplyPatchToDocument(cmd.TargetEntityId, cmd.ComponentName, cmd.TypedPatch);
    m_SeenOperationIds.insert(cmd.OperationId);

    bool coalesced = false;
    if (!m_UndoStack.empty() && CanCoalesceEditCommands(m_UndoStack.back(), cmd))
    {
        CoalesceEditCommand(m_UndoStack.back(), cmd);
        coalesced = true;
    }
    else
    {
        m_UndoStack.push_back(cmd);
    }
    m_RedoStack.clear();

    ++m_Pointers.DocumentRevision;
    m_History.push_back(CommittedEntry{m_Pointers.DocumentRevision, cmd});

    if (!m_ReplayingJournal)
    {
        AppendJournalRecord(nlohmann::json{
            {"type", "edit"},
            {"revision", m_Pointers.DocumentRevision},
            {"command", ToJson(cmd)},
            {"parent", m_Origin},
        });
    }

    result.ResultingDocumentRevision = m_Pointers.DocumentRevision;
    result.RuntimeAckPending = !IsRuntimeInSync();
    if (rebased)
    {
        result.Outcome = ApplyOutcome::RebasedAndApplied;
        result.Message = "Non-overlapping edit auto-rebased and applied.";
    }
    else if (coalesced)
    {
        result.Outcome = ApplyOutcome::Coalesced;
        result.Message = "Gesture edit coalesced into active undo step.";
    }
    else
    {
        result.Outcome = ApplyOutcome::Applied;
        result.Message = "Edit applied.";
    }
    return result;
}

void CreatorSession::BeginPlay()
{
    if (InPlay())
        return;
    m_EditHistory.emplace(EditHistory{m_Pointers, m_Document, std::move(m_UndoStack), std::move(m_RedoStack)});
    m_UndoStack.clear();
    m_RedoStack.clear();
    if (!m_ReplayingJournal)
        AppendJournalRecord({{"type", "play_begin"}});
}

void CreatorSession::FinishPlay(const std::vector<std::string>& kept, bool interrupted,
                                const nlohmann::json& originals)
{
    if (!InPlay())
        return;
    auto baseline = std::move(*m_EditHistory);
    m_EditHistory.reset();
    const bool changed = m_Pointers.DocumentRevision != baseline.Pointers.DocumentRevision;
    if (interrupted && changed)
        m_InterruptedDraft = {{"documentRevision", m_Pointers.DocumentRevision}, {"document", std::move(m_Document)}};
    m_Document = std::move(baseline.Document);
    auto play = std::move(m_UndoStack);
    m_UndoStack = std::move(baseline.Undo);
    m_RedoStack = std::move(baseline.Redo);
    m_Pointers.ActiveCheckpointId = std::move(baseline.Pointers.ActiveCheckpointId);
    m_Pointers.ActiveArtifactDigest = std::move(baseline.Pointers.ActiveArtifactDigest);
    if (changed)
    {
        // Replay order is the order in which the editor committed the changes.
        // A stale or refused write never emits a successful replay.
        const std::unordered_set<std::string> selected(kept.begin(), kept.end());
        for (auto& command : play)
        {
            if (command.GestureId.empty() || !selected.contains(command.GestureId))
                continue;
            if (command.TypedPatch.size() == 1 && originals.contains(command.GestureId))
                command.InversePatch[command.TypedPatch.begin().key()] = originals.at(command.GestureId);
            ApplyPatchToDocument(command.TargetEntityId, command.ComponentName, command.TypedPatch);
            m_UndoStack.push_back(std::move(command));
            m_RedoStack.clear();
        }
        m_LastRestore = ++m_Pointers.DocumentRevision;
    }
    if (!m_ReplayingJournal)
        AppendJournalRecord({{"type", "play_end"}, {"kept", kept}, {"interrupted", interrupted}, {"originals", originals}});
}

bool CreatorSession::ReplayGesture(std::string_view gesture, bool undo)
{
    const auto& stack = undo ? m_UndoStack : m_RedoStack;
    if (gesture.empty() || stack.empty() || stack.back().GestureId != gesture)
        return false;
    return undo ? Undo() : Redo();
}

bool CreatorSession::Undo()
{
    if (m_UndoStack.empty())
        return false;

    EditCommand cmd = std::move(m_UndoStack.back());
    m_UndoStack.pop_back();

    ApplyPatchToDocument(cmd.TargetEntityId, cmd.ComponentName, cmd.InversePatch);
    m_RedoStack.push_back(std::move(cmd));
    ++m_Pointers.DocumentRevision;
    m_LastRestore = m_Pointers.DocumentRevision;

    if (!m_ReplayingJournal)
    {
        AppendJournalRecord(nlohmann::json{
            {"type", "undo"},
            {"revision", m_Pointers.DocumentRevision},
        });
    }
    return true;
}

bool CreatorSession::Redo()
{
    if (m_RedoStack.empty())
        return false;

    EditCommand cmd = std::move(m_RedoStack.back());
    m_RedoStack.pop_back();

    ApplyPatchToDocument(cmd.TargetEntityId, cmd.ComponentName, cmd.TypedPatch);
    m_UndoStack.push_back(std::move(cmd));
    ++m_Pointers.DocumentRevision;
    m_LastRestore = m_Pointers.DocumentRevision;

    if (!m_ReplayingJournal)
    {
        AppendJournalRecord(nlohmann::json{
            {"type", "redo"},
            {"revision", m_Pointers.DocumentRevision},
        });
    }
    return true;
}

bool CreatorSession::AckRuntimeRevision(uint64_t epoch, uint64_t appliedRevision, std::string artifactDigest)
{
    if (!m_ReplayingJournal && epoch != m_Epoch)
        return false;
    if (appliedRevision > m_Pointers.DocumentRevision)
        return false;
    if (appliedRevision < m_Pointers.ActiveRuntimeRevision)
        return false;

    m_Pointers.ActiveRuntimeRevision = appliedRevision;
    if (!artifactDigest.empty())
        m_Pointers.ActiveArtifactDigest = std::move(artifactDigest);

    if (!m_ReplayingJournal)
    {
        AppendJournalRecord(nlohmann::json{
            {"type", "ack"},
            {"epoch", epoch},
            {"appliedRevision", appliedRevision},
            {"artifactDigest", m_Pointers.ActiveArtifactDigest},
        });
    }
    return true;
}

CheckpointRecord CreatorSession::CreateCheckpoint(std::string label, std::string artifactDigest, bool verified)
{
    CheckpointRecord cp;
    cp.CheckpointId = "cp-" + std::to_string(m_NextCheckpointSeq);
    cp.DocumentRevision = m_Pointers.DocumentRevision;
    cp.ArtifactDigest = artifactDigest.empty() ? m_Pointers.ActiveArtifactDigest : std::move(artifactDigest);
    cp.Label = std::move(label);
    cp.DocumentSnapshot = m_Document;
    cp.Verified = verified;

    if (!m_ReplayingJournal &&
        !AppendJournalRecord({{"type", "checkpoint"}, {"checkpoint", CheckpointToJson(cp)}}))
        return {};
    ++m_NextCheckpointSeq;
    m_Pointers.ActiveCheckpointId = cp.CheckpointId;
    if (!cp.ArtifactDigest.empty())
        m_Pointers.ActiveArtifactDigest = cp.ArtifactDigest;
    m_Checkpoints.push_back(cp);
    return cp;
}

bool CreatorSession::RestoreCheckpoint(std::string_view checkpointId)
{
    for (const CheckpointRecord& cp : m_Checkpoints)
    {
        if (cp.CheckpointId != checkpointId)
            continue;
        m_Document = cp.DocumentSnapshot;
        m_Pointers.ActiveCheckpointId = cp.CheckpointId;
        if (!cp.ArtifactDigest.empty())
            m_Pointers.ActiveArtifactDigest = cp.ArtifactDigest;
        ++m_Pointers.DocumentRevision;
        m_LastRestore = m_Pointers.DocumentRevision;
        m_UndoStack.clear();
        m_RedoStack.clear();

        if (!m_ReplayingJournal)
        {
            AppendJournalRecord(nlohmann::json{
                {"type", "restore_checkpoint"},
                {"checkpointId", std::string(checkpointId)},
                {"revision", m_Pointers.DocumentRevision},
            });
        }
        return true;
    }
    return false;
}

bool CreatorSession::PinIntent(IntentRecord intent)
{
    if (intent.IntentId.empty() || intent.Summary.empty())
        return false;
    const auto current = std::ranges::find(m_Intents, intent.IntentId, &IntentRecord::IntentId);
    if (current != m_Intents.end())
        intent.CreatedAtRevision = current->CreatedAtRevision;
    else if (!m_ReplayingJournal && intent.CreatedAtRevision == 0)
        intent.CreatedAtRevision = m_Pointers.DocumentRevision;

    if (!m_ReplayingJournal && !AppendJournalRecord({{"type", "intent"}, {"intent", IntentToJson(intent)}}))
        return false;
    if (current != m_Intents.end())
        *current = std::move(intent);
    else
        m_Intents.push_back(std::move(intent));
    return true;
}

nlohmann::json CreatorSession::GetEntityComponent(std::string_view entityId, std::string_view componentName) const
{
    if (!m_Document.is_object())
        return nlohmann::json::object();
    auto entIt = m_Document.find(std::string(entityId));
    if (entIt == m_Document.end() || !entIt->is_object())
        return nlohmann::json::object();
    auto compIt = entIt->find(std::string(componentName));
    if (compIt == entIt->end() || !compIt->is_object())
        return nlohmann::json::object();
    return *compIt;
}

nlohmann::json CreatorSession::StatusJson() const
{
    nlohmann::json intentsJson = nlohmann::json::array();
    for (const auto& intent : m_Intents)
        intentsJson.push_back(IntentToJson(intent));

    return nlohmann::json{
        {"phase", std::string(ToString(m_Phase))},
        {"epoch", m_Epoch},
        {"pointers", {
            {"documentRevision", m_Pointers.DocumentRevision},
            {"activeRuntimeRevision", m_Pointers.ActiveRuntimeRevision},
            {"activeCheckpointId", m_Pointers.ActiveCheckpointId},
            {"activeArtifactDigest", m_Pointers.ActiveArtifactDigest},
        }},
        {"runtimeInSync", IsRuntimeInSync()},
        {"journalSynced", m_JournalSynced},
        {"playHistoryActive", InPlay()},
        {"interruptedDraftAvailable", !m_InterruptedDraft.is_null()},
        {"undoDepth", m_UndoStack.size()},
        {"redoDepth", m_RedoStack.size()},
        {"intentCount", m_Intents.size()},
        {"intents", intentsJson},
        {"checkpointCount", m_Checkpoints.size()},
        {"conflictCandidateCount", m_ConflictCandidates.size()},
    };
}

CreatorSession::Origin::Origin(CreatorSession& owner, const std::string& id)
    : m_Owner(owner), m_Epoch(owner.Epoch()), m_Previous(std::move(owner.m_Origin))
{
    owner.m_Origin = owner.Timeline().Find(id) ? id : std::string{};
}

CreatorSession::Origin::~Origin()
{
    if (m_Owner.Epoch() == m_Epoch)
        m_Owner.m_Origin = std::move(m_Previous);
}

std::string CreatorSession::Record(std::string kind, std::string author, std::string source,
                                   std::string summary, nlohmann::json details, std::string parent)
{
    if (parent.empty())
        parent = m_Origin;
    if (m_ReplayingJournal || kind.empty() || TrimWhitespaceView(summary).empty() ||
        (!parent.empty() && !m_Timeline.Find(parent)) || (!details.is_null() && !details.is_object()))
        return {};
    const auto id = GUID::Generate().ToCompactString();
    if (!AppendJournalRecord({{"type", "activity"}, {"eventId", id}, {"parent", std::move(parent)},
        {"kind", std::move(kind)}, {"author", std::move(author)}, {"source", std::move(source)},
        {"summary", std::move(summary)}, {"details", details.is_null() ? nlohmann::json::object() : std::move(details)}}))
        return {};
    return id;
}

bool CreatorSession::AppendJournalRecord(nlohmann::json record)
{
    if (record.at("type") != "ack")
    {
        if (!record.contains("eventId"))
            record["eventId"] = GUID::Generate().ToCompactString();
        record["timeMs"] = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
    }
    if (m_JournalPath.empty())
    {
        m_Timeline.Observe(record, m_Pointers.DocumentRevision, m_UndoStack);
        return true;
    }
    // Once a write fails, a later success cannot repair the gap. Show the
    // loss of durability and leave the last readable history for recovery.
    if (m_JournalSynced && StoreIO::SafeFile(m_JournalPath))
    {
        std::error_code ec;
        const auto parent = m_JournalPath.parent_path();
        if (!parent.empty())
            std::filesystem::create_directories(parent, ec);
        if (!ec)
        {
            std::ofstream out(m_JournalPath, std::ios::app);
            out << record.dump() << '\n';
            out.close();
            if (out)
            {
                m_Timeline.Observe(record, m_Pointers.DocumentRevision, m_UndoStack);
                return true;
            }
        }
    }
    m_JournalSynced = false;
    return false;
}

bool CreatorSession::ReplayJournalRecord(const nlohmann::json& record)
{
    const std::string type = record.value("type", std::string{});
    if (type == "activity")
        return true;
    if (type == "play_begin")
    {
        if (InPlay())
            FinishPlay({}, true);
        BeginPlay();
        return true;
    }
    if (type == "play_end")
    {
        FinishPlay(record.at("kept").get<std::vector<std::string>>(), record.value("interrupted", false),
                   record.value("originals", nlohmann::json::object()));
        return true;
    }
    if (type == "edit")
    {
        if (!record.contains("command"))
            return false;
        EditCommand cmd;
        std::string err;
        if (!FromJson(record.at("command"), cmd, err))
            return false;
        const ApplyResult r = ApplyEdit(std::move(cmd));
        return r.Outcome == ApplyOutcome::Applied
            || r.Outcome == ApplyOutcome::Coalesced
            || r.Outcome == ApplyOutcome::DuplicateNoOp;
    }
    if (type == "undo")
        return Undo();
    if (type == "redo")
        return Redo();
    if (type == "ack")
    {
        const uint64_t epoch = record.value("epoch", m_Epoch);
        const uint64_t rev = record.value("appliedRevision", uint64_t{0});
        const std::string digest = record.value("artifactDigest", std::string{});
        return AckRuntimeRevision(epoch, rev, digest);
    }
    if (type == "checkpoint")
    {
        if (!record.contains("checkpoint"))
            return false;
        CheckpointRecord cp;
        if (!CheckpointFromJson(record.at("checkpoint"), cp))
            return false;
        m_Checkpoints.push_back(cp);
        m_Pointers.ActiveCheckpointId = cp.CheckpointId;
        if (!cp.ArtifactDigest.empty())
            m_Pointers.ActiveArtifactDigest = cp.ArtifactDigest;
        ++m_NextCheckpointSeq;
        return true;
    }
    if (type == "restore_checkpoint")
    {
        const std::string id = record.value("checkpointId", std::string{});
        return RestoreCheckpoint(id);
    }
    if (type == "intent")
    {
        if (!record.contains("intent"))
            return false;
        IntentRecord intent;
        if (!IntentFromJson(record.at("intent"), intent))
            return false;
        return PinIntent(std::move(intent));
    }
    return false;
}

} // namespace GameEngine::CreatorSession
