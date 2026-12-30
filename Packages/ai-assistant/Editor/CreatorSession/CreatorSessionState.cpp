#include "CreatorSessionState.h"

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
        {"active", intent.Active},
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
    rec.Active = json.value("active", true);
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
    m_Phase = SessionPhase::Recovering;
    m_Epoch = epoch == 0 ? 1 : epoch;
    m_Document = nlohmann::json::object();
    m_Pointers = SessionPointers{};
    m_UndoStack.clear();
    m_RedoStack.clear();
    m_History.clear();
    m_SeenOperationIds.clear();
    m_Intents.clear();
    m_Checkpoints.clear();
    m_ConflictCandidates.clear();
    m_NextCheckpointSeq = 1;
    m_NextConflictSeq = 1;

    if (!m_JournalPath.empty())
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
        return 0;

    m_ReplayingJournal = true;
    size_t replayed = 0;
    std::string line;
    while (std::getline(in, line))
    {
        if (line.empty())
            continue;
        nlohmann::json record = nlohmann::json::parse(line, nullptr, false);
        if (record.is_discarded() || !record.is_object())
        {
            // Tolerate a truncated/corrupt trailing line from an abrupt exit.
            break;
        }
        if (ReplayJournalRecord(record))
            ++replayed;
    }
    m_ReplayingJournal = false;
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

ApplyResult CreatorSession::ApplyEdit(EditCommand cmd)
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
    if (!m_ReplayingJournal && cmd.ExpectedDocumentRevision != 0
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

bool CreatorSession::Undo()
{
    if (m_UndoStack.empty())
        return false;

    EditCommand cmd = std::move(m_UndoStack.back());
    m_UndoStack.pop_back();

    ApplyPatchToDocument(cmd.TargetEntityId, cmd.ComponentName, cmd.InversePatch);
    m_RedoStack.push_back(std::move(cmd));
    ++m_Pointers.DocumentRevision;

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
    cp.CheckpointId = "cp-" + std::to_string(m_NextCheckpointSeq++);
    cp.DocumentRevision = m_Pointers.DocumentRevision;
    cp.ArtifactDigest = artifactDigest.empty() ? m_Pointers.ActiveArtifactDigest : std::move(artifactDigest);
    cp.Label = std::move(label);
    cp.DocumentSnapshot = m_Document;
    cp.Verified = verified;

    m_Pointers.ActiveCheckpointId = cp.CheckpointId;
    if (!cp.ArtifactDigest.empty())
        m_Pointers.ActiveArtifactDigest = cp.ArtifactDigest;
    m_Checkpoints.push_back(cp);

    if (!m_ReplayingJournal)
    {
        AppendJournalRecord(nlohmann::json{
            {"type", "checkpoint"},
            {"checkpoint", CheckpointToJson(cp)},
        });
    }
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
    if (intent.CreatedAtRevision == 0)
        intent.CreatedAtRevision = m_Pointers.DocumentRevision;

    bool updated = false;
    for (IntentRecord& existing : m_Intents)
    {
        if (existing.IntentId == intent.IntentId)
        {
            existing = intent;
            updated = true;
            break;
        }
    }
    if (!updated)
        m_Intents.push_back(intent);

    if (!m_ReplayingJournal)
    {
        AppendJournalRecord(nlohmann::json{
            {"type", "intent"},
            {"intent", IntentToJson(intent)},
        });
    }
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
        {"undoDepth", m_UndoStack.size()},
        {"redoDepth", m_RedoStack.size()},
        {"intentCount", m_Intents.size()},
        {"intents", intentsJson},
        {"checkpointCount", m_Checkpoints.size()},
        {"conflictCandidateCount", m_ConflictCandidates.size()},
    };
}

void CreatorSession::AppendJournalRecord(const nlohmann::json& record)
{
    if (m_JournalPath.empty())
        return;
    std::error_code ec;
    const auto parent = m_JournalPath.parent_path();
    if (!parent.empty())
        std::filesystem::create_directories(parent, ec);

    std::ofstream out(m_JournalPath, std::ios::app);
    if (!out.is_open())
        return;
    out << record.dump() << '\n';
    out.flush();
}

bool CreatorSession::ReplayJournalRecord(const nlohmann::json& record)
{
    const std::string type = record.value("type", std::string{});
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
