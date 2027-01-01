#include "Projects/Creator/CreatorProjectCommands.h"

#include "Core/Engine.h"
#include "DebugServer/DebugServerReply.h"
#include "Editor/EditorPaths.h"
#include "Editor/Registries/EditorPluginRegistry.h"
#include "JobSystem/JobChannel.h"
#include "PlayMode/PlayModeManager.h"
#include "Projects/Creator/CreatorBackups.h"
#include "Projects/Creator/CreatorMediaJobs.h"
#include "Projects/NewProjectLocation.h"
#include "Projects/ProjectAcquisition.h"
#include "Projects/ProjectCatalogService.h"
#include "Projects/Creator/ProjectRevisionStore.h"
#include "Projects/ProjectStartupScene.h"
#include "Types/PathUtils.h"
#include "UndoRedo/UndoRedoService.h"

#include <algorithm>
#include <memory>

namespace GameEngine::Editor
{
namespace
{
using nlohmann::json;

DeferredCommandPoll Refused(std::string error)
{
    return [message = std::move(error)](json& result) {
        result = RefuseRequest(message);
        return true;
    };
}

bool Local(const ProjectCatalogEntry& entry)
{
    return entry.Source.Type == ProjectSourceType::Local;
}

json Templates()
{
    ProjectCatalog catalog;
    std::filesystem::path directory;
    std::string error;
    if (!ProjectCatalogService::LoadTemplateCatalog(catalog, directory, &error))
        return RefuseRequest(error);
    json entries = json::array();
    for (const auto& entry : catalog.Entries)
    {
        if (Local(entry))
            entries.push_back({{"templateId", entry.Id}, {"name", entry.Name}, {"description", entry.Description}});
    }
    return {{"templates", std::move(entries)}, {"parent", PathToUtf8(GetCurrentEditorProjectPaths().projectRoot.parent_path())}};
}

class ProjectCommands final : public IEditorPlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor descriptor{"creator-projects", "Creator Projects", "1.0.0", true};
        return descriptor;
    }

    IProjectBackups& Bind(std::function<bool()> sceneDirty, std::function<std::string()> unsaved)
    {
        m_SceneDirty = std::move(sceneDirty);
        m_Backups = std::make_unique<CreatorBackups>(std::move(unsaved));
        return *m_Backups;
    }

    bool TryInvokeCommand(std::string_view method, const json& params, json& result) override
    {
        if (method == "creator_list_game_templates")
            result = Templates();
        else if (method == "creator_cancel_asset_job")
            result = m_Media ? m_Media->Cancel(params) : RefuseRequest("No active media jobs.");
        else if (method == "creator_import_asset_candidate" || method == "creator_generate_asset")
        {
            if (!m_Media)
                m_Media = std::make_unique<CreatorMediaJobs>();
            result = m_Media->Start(params, method == "creator_import_asset_candidate");
        }
        else
            return false;
        return true;
    }

    bool TryStartDeferredCommand(std::string_view method, const json& params, DeferredCommandPoll& poll) override
    {
        if (method == "creator_create_game")
            poll = CreateGame(params);
        else if (method == "creator_list_revisions" || method == "creator_create_revision" ||
                 method == "creator_compare_revisions" || method == "creator_restore_revision")
            poll = Revision(method, params);
        else
            return false;
        return true;
    }

    void OnEditorUpdate() override
    {
        if (m_Media)
            m_Media->Update();
        if (m_Backups)
            m_Backups->Update();
    }

    void OnEditorShutdown() override
    {
        m_Backups.reset();
        m_Media.reset();
        m_Revisions.reset();
        m_Acquisition.reset();
        m_SceneDirty = {};
    }

private:
    DeferredCommandPoll CreateGame(const json& params);
    DeferredCommandPoll Revision(std::string_view method, const json& params);

    std::unique_ptr<CreatorBackups> m_Backups;
    std::unique_ptr<CreatorMediaJobs> m_Media;
    std::unique_ptr<JobSystem::JobChannel> m_Revisions;
    std::shared_ptr<ProjectAcquisition> m_Acquisition;
    std::function<bool()> m_SceneDirty;
};

DeferredCommandPoll ProjectCommands::CreateGame(const json& params)
{
    if (!params.contains("name") || !params.at("name").is_string() ||
        !params.contains("templateId") || !params.at("templateId").is_string())
        return Refused("Choose a project name and a template from creator_list_game_templates.");
    ProjectAcquireRequest request;
    std::string error;
    request.DisplayName = params.at("name").get<std::string>();
    if (!ResolveNewGameDestination(GetCurrentEditorProjectPaths().projectRoot, request.DisplayName,
                                   request.Destination, error))
        return Refused(error);

    ProjectCatalog catalog;
    if (!ProjectCatalogService::LoadTemplateCatalog(catalog, request.CatalogRoot, &error))
        return Refused(error);
    const auto entry = std::find_if(catalog.Entries.begin(), catalog.Entries.end(), [&](const auto& item) {
        return Local(item) && item.Id == params.at("templateId").get_ref<const std::string&>();
    });
    if (entry == catalog.Entries.end())
        return Refused("Choose a built-in template from creator_list_game_templates.");
    request.Entry = *entry;
    request.RequireNewDestination = true;
    if (!m_Acquisition)
        m_Acquisition = std::make_shared<ProjectAcquisition>(EngineCore::GetInstance().GetJobSystem());
    // Each pending response owns its acquisition until it has read the result.
    if (m_Acquisition.use_count() > 1 || !m_Acquisition->Start(std::move(request)))
        return Refused("The editor could not start project creation.");
    return [acquisition = m_Acquisition, id = entry->Id](json& result) {
        ProjectAcquireStatus status;
        if (!acquisition->Poll(status) || status.State == ProjectAcquireState::Running)
            return false;
        if (status.State != ProjectAcquireState::Succeeded)
            result = RefuseRequest(status.Error);
        else
            result = {{"projectRoot", PathToUtf8(status.Destination)}, {"templateId", id},
                      {"startupScene", FindNewProjectStartupScene(status.Destination)}, {"opened", false}};
        return true;
    };
}

DeferredCommandPoll ProjectCommands::Revision(std::string_view method, const json& params)
{
    if (method == "creator_create_revision" && (!m_SceneDirty || m_SceneDirty()))
        return Refused("Save the scene before creating a revision of the project on disk.");
    if (!m_Revisions)
        m_Revisions = std::make_unique<JobSystem::JobChannel>(
            EngineCore::GetInstance().GetJobSystem(), JobSystem::JobChannelDesc{"Project revisions", 1});
    const auto root = GetCurrentEditorProjectPaths().projectRoot;
    auto work = m_Revisions->Submit([root, method = std::string(method), params] {
        std::string error;
        auto result = RunProjectRevision(root, method, params, error);
        return error.empty() ? std::move(result) : RefuseRequest(error);
    });
    return [work = std::move(work)](json& result) {
        if (work.IsValid() && !work.IsDone())
            return false;
        if (!work.IsValid() || !work.TryGetResult(result))
            result = RefuseRequest("The revision job did not complete.");
        return true;
    };
}
} // namespace

std::string CreatorProjectState::Unsaved() const
{
    if (Closing)
        return "Closing project";
    if (PlayMode && PlayMode->HasPendingChanges())
        return "Review Play changes and save the scene.";
    if (PlayMode && PlayMode->IsPlayingOrPaused() && Undo)
    {
        if (Undo->GetPendingActionId())
            return "Finish the current edit before backup.";
        // Stay on the active branch. Visiting selections should never
        // invalidate a backup or allocate a history path every frame.
        for (const auto* node = Undo->FindHistoryNode(Undo->GetCurrentNodeId());
             node; node = Undo->FindHistoryNode(node->Parent))
        {
            if (const auto* type = node->GetTypeName(); !type || !IsSelectionStepTypeName(type))
                return "Stop Play and review changes before backup.";
        }
    }
    if (SceneDirty)
        return "Save scene changes to include them in the backup.";
    return {};
}

IProjectBackups& RegisterCreatorProjectCommands(std::function<CreatorProjectState()> current)
{
    static ProjectCommands commands;
    auto& backups = commands.Bind([current] {
        const auto state = current();
        return state.Closing || state.SceneDirty;
    }, [current] { return current().Unsaved(); });
    EditorPluginRegistry::Get().RegisterPlugin(commands);
    return backups;
}
} // namespace GameEngine::Editor
