#include "CreatorSessionService.h"

#include "DebugServer/DebugServerReply.h"
#include "Editor/EditorPaths.h"
#include "Editor/Registries/EditorSceneCommands.h"

#include <system_error>

namespace GameEngine::CreatorSession
{

CreatorSessionService& CreatorSessionService::Get()
{
    static CreatorSessionService instance;
    return instance;
}

CreatorSessionService::CreatorSessionService()
{
    m_Session.BeginSession(1);
}

std::filesystem::path CreatorSessionService::StoreDir() const
{
    return m_BoundProjectRoot / ".lucia" / "creator-session";
}

void CreatorSessionService::BindProjectRoot(const std::filesystem::path& projectRoot)
{
    if (projectRoot.empty() || projectRoot == m_BoundProjectRoot)
        return;

    if (!m_BoundProjectRoot.empty())
        SaveProjectStores();

    m_BoundProjectRoot = projectRoot;
    const std::filesystem::path dir = StoreDir();
    m_Session.AttachJournalPath(dir / "session.jsonl");
    m_Session.BeginSession(m_Session.Epoch() + 1);

    std::error_code ec;
    std::string err;
    const std::filesystem::path jobsPath = dir / "asset_jobs.json";
    if (std::filesystem::exists(jobsPath, ec) && !ec)
        m_AssetJobs.LoadFromFile(jobsPath, err);

    ec.clear();
    const std::filesystem::path receiptsPath = dir / "receipts.json";
    if (std::filesystem::exists(receiptsPath, ec) && !ec)
        m_Receipts.LoadFromFile(receiptsPath, err);

    ec.clear();
    const std::filesystem::path feedbackPath = dir / "feedback.json";
    if (std::filesystem::exists(feedbackPath, ec) && !ec)
        m_Feedback.LoadFromFile(feedbackPath, err);
}

void CreatorSessionService::SaveProjectStores() const
{
    if (m_BoundProjectRoot.empty())
        return;

    const std::filesystem::path dir = StoreDir();
    std::string err;
    m_AssetJobs.SaveToFile(dir / "asset_jobs.json", err);
    m_Receipts.SaveToFile(dir / "receipts.json", err);
    m_Feedback.SaveToFile(dir / "feedback.json", err);
}

bool CreatorSessionService::HandleCommand(std::string_view method,
                                          const nlohmann::json& params,
                                          nlohmann::json& outResult)
{
    if (method == "creator_session_status")
    {
        nlohmann::json status = m_Session.StatusJson();
        status["assetJobCount"] = m_AssetJobs.Jobs().size();
        status["assetCandidateCount"] = m_AssetJobs.Candidates().size();
        status["compilationReceiptCount"] = m_Receipts.Receipts().size();
        status["tuningKeyCount"] = m_Tuning.ListKeys().size();
        status["feedbackCount"] = m_Feedback.All().size();
        status["boundProjectRoot"] = m_BoundProjectRoot.generic_string();
        outResult = std::move(status);
        return true;
    }

    if (method == "creator_apply_edit_command")
    {
        EditCommand cmd;
        std::string err;
        if (!FromJson(params, cmd, err))
        {
            outResult = Editor::RefuseRequest(err);
            return true;
        }
        const ApplyPolicy policy = cmd.Policy;
        const std::string targetEntityId = cmd.TargetEntityId;
        const std::string componentName = cmd.ComponentName;
        const std::string patchJson = cmd.TypedPatch.dump();
        const ApplyResult applied = m_Session.ApplyEdit(std::move(cmd));

        bool liveApplied = false;
        std::string liveApplyNote;
        const bool committed = applied.Outcome == ApplyOutcome::Applied
                            || applied.Outcome == ApplyOutcome::Coalesced
                            || applied.Outcome == ApplyOutcome::RebasedAndApplied;
        if (committed && policy == ApplyPolicy::ImmediateLive)
        {
            liveApplied = Editor::EditorSceneCommands::Get().ApplyComponentPatch(
                targetEntityId, componentName, patchJson, liveApplyNote);
        }

        outResult = nlohmann::json{
            {"outcome", std::string(ToString(applied.Outcome))},
            {"documentRevision", applied.ResultingDocumentRevision},
            {"runtimeAckPending", applied.RuntimeAckPending},
            {"liveApplied", liveApplied},
            {"liveApplyNote", liveApplyNote},
            {"message", applied.Message},
            {"conflictCandidateId", applied.ConflictCandidateId},
        };
        return true;
    }

    if (method == "creator_ack_runtime_revision")
    {
        if (!params.is_object() || !params.contains("appliedRevision"))
        {
            outResult = Editor::RefuseRequest("creator_ack_runtime_revision requires appliedRevision.");
            return true;
        }
        const uint64_t epoch = params.value("epoch", m_Session.Epoch());
        const uint64_t appliedRevision = params.value("appliedRevision", uint64_t{0});
        const std::string artifactDigest = params.value("artifactDigest", std::string{});
        const bool accepted = m_Session.AckRuntimeRevision(epoch, appliedRevision, artifactDigest);
        if (!accepted)
        {
            outResult = Editor::RefuseRequest(
                "Rejected runtime ACK: stale epoch, out-of-order revision, or revision ahead of document.");
            return true;
        }
        outResult = nlohmann::json{
            {"accepted", true},
            {"runtimeInSync", m_Session.IsRuntimeInSync()},
            {"pointers", {
                {"documentRevision", m_Session.Pointers().DocumentRevision},
                {"activeRuntimeRevision", m_Session.Pointers().ActiveRuntimeRevision},
                {"activeCheckpointId", m_Session.Pointers().ActiveCheckpointId},
                {"activeArtifactDigest", m_Session.Pointers().ActiveArtifactDigest},
            }},
        };
        return true;
    }

    if (method == "creator_create_checkpoint")
    {
        const std::string label = params.is_object() ? params.value("label", std::string("checkpoint")) : std::string("checkpoint");
        const std::string artifactDigest = params.is_object() ? params.value("artifactDigest", std::string{}) : std::string{};
        const bool verified = params.is_object() ? params.value("verified", false) : false;
        const CheckpointRecord cp = m_Session.CreateCheckpoint(label, artifactDigest, verified);
        outResult = nlohmann::json{
            {"checkpointId", cp.CheckpointId},
            {"documentRevision", cp.DocumentRevision},
            {"artifactDigest", cp.ArtifactDigest},
            {"label", cp.Label},
            {"verified", cp.Verified},
        };
        return true;
    }

    if (method == "creator_list_tuning_keys")
    {
        const std::string category = params.is_object() ? params.value("category", std::string{}) : std::string{};
        outResult = nlohmann::json{
            {"keys", m_Tuning.ToJson(category)},
        };
        return true;
    }

    if (method == "creator_register_asset_job")
    {
        if (!params.is_object())
        {
            outResult = Editor::RefuseRequest("creator_register_asset_job requires a JSON object.");
            return true;
        }
        AssetJobRecord job;
        job.JobId = params.value("jobId", std::string{});
        job.OriginTurnId = params.value("originTurnId", std::string{});
        job.Provider = params.value("provider", std::string{});
        job.TargetSlot = params.value("targetSlot", std::string{});
        std::string err;
        if (!m_AssetJobs.EnqueueJob(std::move(job), err))
        {
            outResult = Editor::RefuseRequest(err);
            return true;
        }
        SaveProjectStores();
        outResult = nlohmann::json{
            {"jobId", params.value("jobId", std::string{})},
            {"status", "queued"},
            {"projectScoped", true},
        };
        return true;
    }

    if (method == "creator_adopt_asset_candidate")
    {
        if (!params.is_object())
        {
            outResult = Editor::RefuseRequest("creator_adopt_asset_candidate requires a JSON object.");
            return true;
        }
        SlotAdoptionRequest req;
        req.OperationId = params.value("operationId", std::string{});
        req.CandidateId = params.value("candidateId", std::string{});
        req.TargetEntityId = params.value("targetEntityId", std::string{});
        req.ComponentName = params.value("componentName", std::string{});
        req.SlotProperty = params.value("slotProperty", std::string{});
        req.ProjectSessionEpoch = params.value("projectSessionEpoch", m_Session.Epoch());
        req.ExpectedDocumentRevision = params.value("expectedDocumentRevision", m_Session.Pointers().DocumentRevision);
        req.AllowPhysicsMutation = params.value("allowPhysicsMutation", false);
        if (params.contains("extraOverrides") && params.at("extraOverrides").is_object())
            req.ExtraOverrides = params.at("extraOverrides");

        EditCommand cmd;
        std::string err;
        if (!m_AssetJobs.BuildSlotAdoptionCommand(req, cmd, err))
        {
            outResult = Editor::RefuseRequest(err);
            return true;
        }
        const std::string targetEntityId = cmd.TargetEntityId;
        const std::string componentName = cmd.ComponentName;
        const std::string patchJson = cmd.TypedPatch.dump();
        const ApplyPolicy policy = cmd.Policy;
        const ApplyResult applied = m_Session.ApplyEdit(std::move(cmd));

        bool liveApplied = false;
        std::string liveApplyNote;
        const bool committed = applied.Outcome == ApplyOutcome::Applied
                            || applied.Outcome == ApplyOutcome::Coalesced
                            || applied.Outcome == ApplyOutcome::RebasedAndApplied;
        if (committed && policy == ApplyPolicy::ImmediateLive)
        {
            liveApplied = Editor::EditorSceneCommands::Get().ApplyComponentPatch(
                targetEntityId, componentName, patchJson, liveApplyNote);
        }
        SaveProjectStores();

        outResult = nlohmann::json{
            {"outcome", std::string(ToString(applied.Outcome))},
            {"documentRevision", applied.ResultingDocumentRevision},
            {"runtimeAckPending", applied.RuntimeAckPending},
            {"liveApplied", liveApplied},
            {"liveApplyNote", liveApplyNote},
            {"message", applied.Message},
        };
        return true;
    }

    if (method == "creator_submit_playtest_feedback")
    {
        if (!params.is_object())
        {
            outResult = Editor::RefuseRequest("creator_submit_playtest_feedback requires a JSON object.");
            return true;
        }
        PlaytestFeedbackEnvelope env;
        env.FeedbackId = params.value("feedbackId", std::string{});
        env.Author = params.value("author", std::string{});
        env.Note = params.value("note", std::string{});
        env.Severity = params.value("severity", std::string("info"));
        env.CheckpointId = params.value("checkpointId", m_Session.Pointers().ActiveCheckpointId);
        env.ArtifactDigest = params.value("artifactDigest", m_Session.Pointers().ActiveArtifactDigest);
        env.DocumentRevision = params.value("documentRevision", m_Session.Pointers().DocumentRevision);
        env.BookmarkId = params.value("bookmarkId", std::string{});
        if (params.contains("entityStateSnapshot") && params.at("entityStateSnapshot").is_object())
            env.EntityStateSnapshot = params.at("entityStateSnapshot");
        if (params.contains("tags") && params.at("tags").is_array())
        {
            for (const auto& t : params.at("tags"))
            {
                if (t.is_string())
                    env.Tags.push_back(t.get<std::string>());
            }
        }

        std::string err;
        if (!m_Feedback.SubmitFeedback(std::move(env), err))
        {
            outResult = Editor::RefuseRequest(err);
            return true;
        }
        SaveProjectStores();
        const auto& saved = m_Feedback.All().back();
        outResult = nlohmann::json{
            {"feedbackId", saved.FeedbackId},
            {"checkpointId", saved.CheckpointId},
            {"artifactDigest", saved.ArtifactDigest},
            {"documentRevision", saved.DocumentRevision},
            {"severity", saved.Severity},
        };
        return true;
    }

    return false;
}

const Plugins::PluginDescriptor& CreatorSessionEditorPlugin::GetDescriptor() const
{
    static const Plugins::PluginDescriptor descriptor{
        "creator-session", "Creator Session", "1.0.0", true};
    return descriptor;
}

void CreatorSessionEditorPlugin::OnEditorAttach(const Editor::EditorHostServices&)
{
    CreatorSessionService::Get().BindProjectRoot(Editor::GetCurrentEditorProjectPaths().projectRoot);
}

void CreatorSessionEditorPlugin::OnSceneInvalidated()
{
    CreatorSessionService::Get().BindProjectRoot(Editor::GetCurrentEditorProjectPaths().projectRoot);
}

void CreatorSessionEditorPlugin::OnEditorShutdown()
{
    CreatorSessionService::Get().SaveProjectStores();
}

bool CreatorSessionEditorPlugin::TryInvokeCommand(std::string_view method,
                                                  const nlohmann::json& parameters,
                                                  nlohmann::json& result)
{
    return CreatorSessionService::Get().HandleCommand(method, parameters, result);
}

void CreatorSessionEditorPlugin::OnPlayModeStateChanged(Editor::EditorPlayModePhase phase)
{
    if (phase == Editor::EditorPlayModePhase::Play)
    {
        auto& session = CreatorSessionService::Get().Session();
        if (!session.IsRuntimeInSync())
        {
            session.AckRuntimeRevision(session.Epoch(), session.Pointers().DocumentRevision);
        }
    }
}

} // namespace GameEngine::CreatorSession
