#include "CreatorSessionService.h"

#include "Core/Engine.h"
#include "CreatorPlaytests.h"
#include "CreatorStoreIO.h"
#include "DebugServer/DebugServerReply.h"
#include "Editor/EditorPaths.h"
#include "Editor/Registries/EditorSceneCommands.h"

#include "Types/StringUtils.h"

#include <algorithm>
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
    if (projectRoot == m_BoundProjectRoot)
        return;

    PollReferences(true);
    m_Variation.clear();
    m_ShowStudio = false;
    if (!m_BoundProjectRoot.empty())
        SaveProjectStores();

    StopPlaytest();
    PollPanelRun();
    m_Running.reset();
    ++m_TestVersion;
    m_TestName.clear();
    m_LastTest = nullptr;
    ++m_PlaytestVersion;
    m_Live.Invalidate();
    m_Slots.Invalidate();
    *m_Live.HistoryEvents() = {};
    ++m_AssetVersion;
    m_AssetJobs = {};
    m_Receipts = {};
    m_Tuning = {};
    m_Feedback = {};
    m_BoundProjectRoot = projectRoot;
    m_Live.LoadProjectControls(projectRoot);
    const std::filesystem::path dir = StoreDir();
    m_Session.AttachJournalPath(projectRoot.empty() ? std::filesystem::path{} : dir / "session.jsonl");
    m_Session.BeginSession(m_Session.Epoch() + 1);

    m_UnreadableStores.clear();
    if (projectRoot.empty())
        return;
    auto load = [&](auto& store, const char* name)
    {
        const auto path = dir / name;
        std::error_code error;
        std::string message;
        if (!StoreIO::SafeFile(path) ||
            (std::filesystem::exists(path, error) && !store.LoadFromFile(path, message)) || error)
            m_UnreadableStores.emplace_back(name);
    };
    load(m_AssetJobs, "asset_jobs.json");
    load(m_Receipts, "receipts.json");
    load(m_Feedback, "feedback.json");
}

bool CreatorSessionService::StoreReadable(std::string_view file) const
{
    return std::ranges::find(m_UnreadableStores, file) == m_UnreadableStores.end();
}

void CreatorSessionService::SaveProjectStores() const
{
    if (m_BoundProjectRoot.empty())
        return;

    const std::filesystem::path dir = StoreDir();
    std::string err;
    if (StoreReadable("asset_jobs.json"))
        m_AssetJobs.SaveToFile(dir / "asset_jobs.json", err);
    if (StoreReadable("receipts.json"))
        m_Receipts.SaveToFile(dir / "receipts.json", err);
    if (StoreReadable("feedback.json"))
        m_Feedback.SaveToFile(dir / "feedback.json", err);
}

void CreatorSessionService::RecordAssetEvent(const Editor::AssetJobEvent& ev)
{
    // A worker can report back after a project switch. Never resolve its job ID
    // against the new project, even if the same name was used there.
    const bool otherProject = !ev.ProjectRoot.empty() && ev.ProjectRoot != m_BoundProjectRoot;
    const auto path = ev.ProjectRoot / ".lucia" / "creator-session" / "asset_jobs.json";
    AssetCandidateStore previous;
    std::string error;
    if (otherProject && !previous.LoadFromFile(path, error))
        return;
    if (!otherProject && !StoreReadable("asset_jobs.json"))
        return;
    if (!otherProject)
        ++m_AssetVersion;
    auto& store = otherProject ? previous : m_AssetJobs;
    std::string err;
    switch (ev.EventKind)
    {
    case Editor::AssetJobEvent::Kind::Enqueued:
    {
        AssetJobRecord job;
        job.JobId = ev.JobId;
        job.OriginTurnId = ev.OriginTurnId;
        job.Provider = ev.Provider;
        job.TargetSlot = ev.TargetSlot;
        store.EnqueueJob(std::move(job), err);
        break;
    }
    case Editor::AssetJobEvent::Kind::Running:
        store.MarkJobRunning(ev.JobId);
        break;
    case Editor::AssetJobEvent::Kind::Completed:
    {
        AssetCandidate cand;
        cand.CandidateId = ev.CandidateId;
        cand.ContentDigest = ev.ContentDigest;
        cand.AssetPath = ev.AssetPath;
        cand.AssetGuid = ev.AssetGuid;
        cand.SlotKind = ev.SlotKind;
        cand.Provider = ev.Provider;
        cand.Prompt = ev.Prompt;
        cand.License = ev.License;
        if (store.CompleteJobWithCandidate(ev.JobId, std::move(cand), err).empty())
            store.FailJob(ev.JobId, err);
        break;
    }
    case Editor::AssetJobEvent::Kind::Cancelled:
        store.CancelJob(ev.JobId, ev.Error);
        break;
    case Editor::AssetJobEvent::Kind::Failed:
        store.FailJob(ev.JobId, ev.Error);
        break;
    }
    if (otherProject)
        store.SaveToFile(path, err);
    else if (!m_BoundProjectRoot.empty())
    {
        m_AssetJobs.SaveToFile(StoreDir() / "asset_jobs.json", err);
        const auto* request = m_Session.Timeline().AssetRequest(ev.JobId);
        const auto* job = m_AssetJobs.FindJob(ev.JobId);
        if (!request || !job || job->Status == AssetJobStatus::Queued || job->Status == AssetJobStatus::Running)
            return;
        const std::string status = job->Status == AssetJobStatus::Succeeded ? "Ready" :
                                   job->Status == AssetJobStatus::Cancelled ? "Canceled" : "Failed";
        m_Session.Record("asset", "Lucia", job->Kind, ev.AssetPath.empty() ? status : ev.AssetPath,
            {{"jobId", ev.JobId}, {"outcome", status}, {"candidate", ev.CandidateId},
             {"assetGuid", ev.AssetGuid}, {"digest", ev.ContentDigest}}, request->Id);
    }
}

bool CreatorSessionService::HandleCommand(std::string_view method,
                                          const nlohmann::json& params,
                                          nlohmann::json& outResult)
{
    m_Live.SynchronizeHistory();
    if (method == "creator_session_status")
    {
        m_Live.Update();
        nlohmann::json status = m_Session.StatusJson();
        status["playtestRunning"] = Running();
        if (Running())
            status["playtestName"] = m_TestName;
        status["gameView"] = m_Live.Observation();
        status["assetJobCount"] = m_AssetJobs.Jobs().size();
        status["assetCandidateCount"] = m_AssetJobs.Candidates().size();
        status["compilationReceiptCount"] = m_Receipts.Receipts().size();
        status["tuningKeyCount"] = m_Tuning.ListKeys().size();
        status["feedbackCount"] = m_Feedback.All().size();
        status["unreadableStores"] = m_UnreadableStores;
        status["boundProjectRoot"] = m_BoundProjectRoot.generic_string();
        outResult = std::move(status);
        return true;
    }

    if (method == "creator_read_draft")
    {
        outResult = {{"documentRevision", m_Session.Pointers().DocumentRevision},
                     {"document", m_Session.Document()}, {"playHistoryActive", m_Session.InPlay()},
                     {"interruptedDraft", m_Session.InterruptedDraft()}};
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
        m_Live.Update();
        if (CreatorAssetSlots::IsAssignment(cmd))
        {
            outResult = Editor::RefuseRequest("Inspect the asset slot and adopt a validated candidate.");
            return true;
        }
        if (params.contains("keyId") || EqualsIgnoreCase(cmd.ComponentName, "Camera") ||
            (cmd.Policy == ApplyPolicy::ImmediateLive && (m_Session.InPlay() || m_Live.Playing())))
        {
            outResult = m_Live.Apply(params, cmd);
            return true;
        }

        bool liveApplied = false;
        std::string liveApplyNote;
        CreatorSession::LiveWrite write;
        if (cmd.Policy == ApplyPolicy::ImmediateLive)
        {
            write = [&](const EditCommand& edit, nlohmann::json&, std::string& reason) {
                liveApplied = Editor::EditorSceneCommands::Get().ApplyComponentPatch(
                    edit.TargetEntityId, edit.ComponentName, edit.TypedPatch.dump(), reason);
                liveApplyNote = reason;
                return liveApplied;
            };
        }
        const ApplyResult applied = m_Session.ApplyEdit(std::move(cmd), write);
        if (applied.Outcome == ApplyOutcome::ValidationFailed)
        {
            outResult = Editor::RefuseRequest(applied.Message);
            return true;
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
        outResult = Editor::RefuseRequest("Only the runtime can acknowledge a revision.");
        return true;
    }

    if (method == "creator_create_checkpoint")
    {
        if ((!params.is_object() && !params.is_null()) ||
            (params.contains("label") && !params.at("label").is_string()) ||
            (params.contains("artifactDigest") && !params.at("artifactDigest").is_string()) ||
            (params.contains("verified") && !params.at("verified").is_boolean()))
        {
            outResult = Editor::RefuseRequest("Use text for the checkpoint label and digest.");
            return true;
        }
        const std::string label = params.is_object() ? params.value("label", std::string("checkpoint")) : std::string("checkpoint");
        const std::string artifactDigest = params.is_object() ? params.value("artifactDigest", std::string{}) : std::string{};
        const bool verified = params.is_object() ? params.value("verified", false) : false;
        if (verified)
        {
            outResult = Editor::RefuseRequest("A checkpoint needs independent verification before it can be marked verified.");
            return true;
        }
        const CheckpointRecord cp = m_Session.CreateCheckpoint(label, artifactDigest, verified);
        if (cp.CheckpointId.empty())
        {
            outResult = Editor::RefuseRequest("Could not save a checkpoint to the project journal.");
            return true;
        }
        outResult = nlohmann::json{
            {"checkpointId", cp.CheckpointId},
            {"documentRevision", cp.DocumentRevision},
            {"artifactDigest", cp.ArtifactDigest},
            {"label", cp.Label},
            {"verified", cp.Verified},
        };
        return true;
    }

    if (method == "creator_customize_editor")
    {
        outResult = m_BoundProjectRoot.empty() ? Editor::RefuseRequest("Open a project before customizing a control.")
                                             : m_Live.CustomizeEditor(params);
        return true;
    }

    if (method == "creator_list_tuning_keys")
    {
        if (params.contains("category") && !params.at("category").is_string())
        {
            outResult = Editor::RefuseRequest("Category must be a string.");
            return true;
        }
        const std::string category = params.is_object() ? params.value("category", std::string{}) : std::string{};
        m_Live.Update();
        outResult = m_Live.List(category, params);
        return true;
    }

    if ((method == "creator_list_asset_jobs" || method == "creator_register_asset_job") &&
        !StoreReadable("asset_jobs.json"))
    {
        outResult = Editor::RefuseRequest("Cannot read the asset history. Repair asset_jobs.json and reopen the project.");
        return true;
    }

    if (method == "creator_list_asset_jobs")
    {
        if (params.contains("jobId") && (!params.at("jobId").is_string() ||
            !m_AssetJobs.FindJob(params.at("jobId").get_ref<const std::string&>())))
            outResult = Editor::RefuseRequest("No matching asset job in this project.");
        else
            outResult = m_AssetJobs.ToJson(params.is_object() ? params.value("jobId", std::string{}) : std::string{});
        return true;
    }

    if (method == "creator_register_asset_job")
    {
        if (!params.is_object())
        {
            outResult = Editor::RefuseRequest("creator_register_asset_job requires a JSON object.");
            return true;
        }
        for (const char* key : {"jobId", "originTurnId", "provider", "targetSlot", "kind", "prompt", "license", "reference"})
        {
            if (params.contains(key) && !params.at(key).is_string())
            {
                outResult = Editor::RefuseRequest("Use text for asset job fields.");
                return true;
            }
        }
        AssetJobRecord job;
        job.Kind = params.value("kind", std::string{});
        job.Prompt = params.value("prompt", std::string{});
        job.License = params.value("license", std::string{});
        job.Reference = params.value("reference", std::string{});
        job.JobId = params.value("jobId", std::string{});
        job.OriginTurnId = params.value("originTurnId", std::string{});
        job.Provider = params.value("provider", std::string{});
        job.TargetSlot = params.value("targetSlot", std::string{});
        std::string err;
        job.Settings = nlohmann::json::object();
        for (const char* key : {"duration", "steps", "resolution", "aspectRatio", "animation", "topology", "silent", "assetPath"})
            if (params.contains(key) && params.at(key).is_primitive())
                job.Settings[key] = params.at(key);
        auto queued = m_AssetJobs;
        if (!m_Slots.BindJob(params, job, err) || !queued.EnqueueJob(std::move(job), err))
        {
            outResult = Editor::RefuseRequest(err);
            return true;
        }
        if (!m_BoundProjectRoot.empty() && !queued.SaveToFile(StoreDir() / "asset_jobs.json", err))
        {
            outResult = Editor::RefuseRequest(err);
            return true;
        }
        m_AssetJobs = std::move(queued);
        ++m_AssetVersion;
        const auto* saved = m_AssetJobs.FindJob(params.at("jobId").get_ref<const std::string&>());
        if (saved && !m_BoundProjectRoot.empty())
        {
            const bool imported = saved->Provider == "project";
            const std::string path = saved->Settings.contains("assetPath") && saved->Settings.at("assetPath").is_string()
                ? saved->Settings.at("assetPath").get<std::string>() : std::string{};
            const auto* parent = m_Session.Timeline().Find(saved->OriginTurnId);
            const bool variation = parent && (parent->Kind == "generation" || parent->Kind == "variation");
            m_Session.Record(imported ? "import" : variation ? "variation" : "generation", "You",
                imported ? "Project file" : saved->Kind, imported ? path : saved->Prompt,
                {{"mode", "generate"}, {"jobId", saved->JobId}, {"kind", saved->Kind},
                 {"provider", saved->Provider}, {"slot", saved->TargetSlot}},
                parent ? parent->Id : std::string{});
        }
        outResult = nlohmann::json{
            {"jobId", params.value("jobId", std::string{})},
            {"status", "queued"},
            {"projectScoped", true},
        };
        return true;
    }

    if (method == "creator_inspect_asset_slots")
    {
        outResult = m_Slots.Inspect(params);
        return true;
    }

    if (method == "creator_adopt_asset_candidate" && m_BoundProjectRoot.empty())
    {
        outResult = Editor::RefuseRequest("Open a project before adopting an asset.");
        return true;
    }

    if (method == "creator_list_playtests")
    {
        outResult = CreatorPlaytests::List(m_BoundProjectRoot, params);
        return true;
    }
    if (method == "creator_save_playtest")
    {
        outResult = CreatorPlaytests::Save(m_BoundProjectRoot, params);
        if (!Editor::IsRefusal(outResult))
            ++m_PlaytestVersion;
        return true;
    }
    if (method == "creator_list_playtest_reports")
    {
        outResult = CreatorPlaytests::Reports(m_BoundProjectRoot, params);
        return true;
    }

    if (method == "creator_pin_intent")
    {
        outResult = ProposeIntent(params);
        return true;
    }
    if (method == "creator_submit_playtest_feedback" || method == "creator_list_feedback")
    {
        if (!StoreReadable("feedback.json"))
            outResult = Editor::RefuseRequest("Repair feedback.json and reopen the project before using playtest notes.");
        else if (method == "creator_submit_playtest_feedback")
            outResult = SubmitFeedback(params);
        else
            outResult = ListFeedback(params);
        return true;
    }

    return false;
}

bool CreatorSessionService::RunInPanel(std::string_view id, std::string_view digest)
{
    if (Running() || m_PanelRun)
        return false;
    return Editor::EditorPluginRegistry::Get().TryStartDeferredCommand("creator_run_playtest",
        {{"planId", id}, {"planSha256", digest}}, m_PanelRun);
}

void CreatorSessionService::StopPlaytest()
{
    if (auto test = m_Running.lock())
        test->Stop("Stopped in Live Tuning.");
}

void CreatorSessionService::PollPanelRun()
{
    if (!m_PanelRun)
        return;
    nlohmann::json result;
    if (m_PanelRun(result))
    {
        if (Editor::IsRefusal(result))
        {
            m_LastTest = std::move(result);
            ++m_TestVersion;
        }
        m_PanelRun = {};
    }
}

const Plugins::PluginDescriptor& CreatorSessionEditorPlugin::GetDescriptor() const
{
    static const Plugins::PluginDescriptor descriptor{
        "creator-session", "Creator Session", "1.0.0", true};
    return descriptor;
}

void CreatorSessionEditorPlugin::OnEditorAttach(const Editor::EditorHostServices& host)
{
    m_IsPaused = host.IsPaused;
    CreatorSessionService::Get().m_Workspace = host.Workspace;
    CreatorSessionService::Get().m_GameSnapshots = host.GameSnapshots;
    CreatorSessionService::Get().m_Directions = host.Directions;
    CreatorSessionService::Get().Live().Attach(host);
    CreatorSessionService::Get().Slots().Attach(host, CreatorSessionService::Get().Live().HistoryEvents());
    CreatorSessionService::Get().BindProjectRoot(Editor::GetCurrentEditorProjectPaths().projectRoot);
}

void CreatorSessionEditorPlugin::OnEditorUpdate()
{
    auto& service = CreatorSessionService::Get();
    service.Live().Update();
    if (auto test = service.m_Running.lock())
    {
        auto* world = EngineCore::GetInstance().GetPrimaryWorld();
        if (!world || !service.Live().Playing() || (m_IsPaused && m_IsPaused()))
            test->Stop("Play stopped or paused.");
        else
        {
            auto& engine = EngineCore::GetInstance();
            auto* input = engine.GetRuntimeInput();
            test->Update(*world, service.Session().Epoch(), service.Session().Pointers().DocumentRevision,
                         input != engine.GetInputSystem() ? input : nullptr);
        }
    }
    service.PollPanelRun();
    service.PollReferences(false);
    if (m_UpdateWorkspace)
        m_UpdateWorkspace();
    service.PanelUpdate().Invoke();
}

void CreatorSessionEditorPlugin::OnSceneInvalidated()
{
    if (auto test = CreatorSessionService::Get().m_Running.lock())
        test->Stop("The scene changed.");
    CreatorSessionService::Get().Live().Invalidate();
    CreatorSessionService::Get().Slots().Invalidate();
    CreatorSessionService::Get().BindProjectRoot(Editor::GetCurrentEditorProjectPaths().projectRoot);
}

void CreatorSessionEditorPlugin::OnEditorShutdown()
{
    if (auto test = CreatorSessionService::Get().m_Running.lock())
        test->Stop("The editor stopped.");
    CreatorSessionService::Get().PollPanelRun();
    CreatorSessionService::Get().PollReferences(true);
    m_IsPaused = {};
    CreatorSessionService::Get().ShowStudio(false);
    CreatorSessionService::Get().m_Workspace = {};
    CreatorSessionService::Get().m_GameSnapshots = nullptr;
    CreatorSessionService::Get().m_Directions = nullptr;
    CreatorSessionService::Get().Live().Attach({});
    CreatorSessionService::Get().Slots().Attach({}, {});
    CreatorSessionService::Get().SaveProjectStores();
}

bool CreatorSessionEditorPlugin::TryInvokeCommand(std::string_view method,
                                                  const nlohmann::json& parameters,
                                                  nlohmann::json& result)
{
    return CreatorSessionService::Get().HandleCommand(method, parameters, result);
}

bool CreatorSessionEditorPlugin::TryStartDeferredCommand(std::string_view method, const nlohmann::json& parameters,
                                                          Editor::DeferredCommandPoll& poll)
{
    auto& service = CreatorSessionService::Get();
    service.Live().SynchronizeHistory();
    if (method == "creator_adopt_asset_candidate")
    {
        poll = service.Slots().Adopt(parameters, service.BoundProjectRoot());
        return true;
    }
    if (method != "creator_run_playtest")
        return false;
    auto* world = EngineCore::GetInstance().GetPrimaryWorld();
    nlohmann::json plan;
    std::string digest;
    auto error = CreatorPlaytests::Resolve(service.BoundProjectRoot(), parameters, plan, digest);
    if (service.Running())
        error = "Another playtest is running.";
    else if (!world || !service.Live().Playing() || (m_IsPaused && m_IsPaused()))
        error = "Start or resume Play before running the encounter.";
    if (!error.empty())
    {
        poll = [error](nlohmann::json& result) {
            result = Editor::RefuseRequest(error);
            return true;
        };
        return true;
    }
    const auto& session = service.Session();
    auto test = std::make_shared<GameplayPlaytest>(std::move(plan), *world, session.Epoch(), session.Pointers().DocumentRevision);
    service.m_Running = test;
    const auto id = parameters.value("planId", std::string{});
    ++service.m_TestVersion;
    service.m_TestName = id.empty() ? "Playtest" : id;
    service.m_LastTest = nullptr;
    poll = [test, project = service.BoundProjectRoot(), id, digest, &service](nlohmann::json& result) {
        if (!test->Poll(result))
            return false;
        result["planSha256"] = digest;
        if (!id.empty())
            result["planId"] = id;
        CreatorPlaytests::Record(project, result);
        if (service.m_Running.lock() == test)
        {
            ++service.m_TestVersion;
            service.m_LastTest = result;
            service.m_LastTest.erase("events");
            const bool pass = result.value("passed", false);
            auto proof = service.m_LastTest;
            proof["outcome"] = pass ? "Passed" : "Failed";
            service.Session().Record("playtest", "Lucia", service.m_TestName,
                                     pass ? "Playtest passed" : "Playtest failed", std::move(proof));
            service.m_Running.reset();
        }
        return true;
    };
    return true;
}

void CreatorSessionEditorPlugin::OnPlayModeStateChanged(Editor::EditorPlayModePhase phase)
{
    using Phase = Editor::EditorPlayModePhase;
    auto& service = CreatorSessionService::Get();
    if (phase == Phase::EnteringPlay || phase == Phase::ExitingPlay)
    {
        service.Live().SynchronizeHistory();
        OnSceneInvalidated();
        if (phase == Phase::EnteringPlay)
        {
            service.Live().LoadProjectControls(service.BoundProjectRoot());
            service.Session().BeginPlay();
            service.Live().HistoryEvents()->Playing = true;
        }
    }
    else if (phase == Phase::ChangeReview)
    {
        service.Live().HistoryEvents()->Playing = false;
        service.Live().HistoryEvents()->Reviewing = true;
    }
    else if (phase == Phase::Edit && service.Session().InPlay())
    {
        service.Live().FinishPlay();
    }
}

} // namespace GameEngine::CreatorSession
