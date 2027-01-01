#pragma once

#include "AssetCandidateStore.h"
#include "CompilationReceipt.h"
#include "CreatorAssetSlots.h"
#include "CreatorSessionState.h"
#include "Engine/GameUI/GameplayPlaytest.h"
#include "LiveTuningController.h"

#include "PromptFiles/PromptFile.h"
#include "JobSystem/JobChannel.h"
#include "Events/Event.h"
#include "Editor/Registries/EditorPluginRegistry.h"

#include <filesystem>
#include <nlohmann/json.hpp>
#include <utility>
#include <string_view>

namespace GameEngine::Editor
{
struct AssetJobEvent;
struct GameDirection;
}

namespace GameEngine::CreatorSession
{

/// Facade owning the CreatorSession state machine and supporting registries,
/// exposing clean JSON-RPC command handling for the `creator_*` MCP methods.
class CreatorSessionService
{
public:
    static CreatorSessionService& Get();

    CreatorSessionService();

    /// Binds WAL journal and persistent project stores under `<projectRoot>/.lucia/creator-session/`.
    /// An empty root detaches the project and clears its state. A new root replays the saved data.
    void BindProjectRoot(const std::filesystem::path& projectRoot);

    /// Flushes persistent asset job, compilation receipt, and feedback stores to the bound project root.
    void SaveProjectStores() const;
    void RecordAssetEvent(const Editor::AssetJobEvent& ev);

    const std::filesystem::path& BoundProjectRoot() const { return m_BoundProjectRoot; }

    CreatorSession& Session() { return m_Session; }
    const CreatorSession& Session() const { return m_Session; }

    AssetCandidateStore& AssetJobs() { return m_AssetJobs; }
    const AssetCandidateStore& AssetJobs() const { return m_AssetJobs; }

    CompilationReceiptStore& Receipts() { return m_Receipts; }
    const CompilationReceiptStore& Receipts() const { return m_Receipts; }

    uint64_t AssetVersion() const { return m_AssetVersion; }
    CreatorAssetSlots& Slots() { return m_Slots; }

    Editor::GameViewSnapshots* GameSnapshots() const { return m_GameSnapshots; }
    Editor::SessionDirections* Directions() const { return m_Directions; }
    Event<>& PanelUpdate() { return m_PanelUpdate; }

    LiveTuningController& Live() { return m_Live; }

    LiveTuningRegistry& Tuning() { return m_Tuning; }
    const LiveTuningRegistry& Tuning() const { return m_Tuning; }

    PlaytestFeedbackStore& Feedback() { return m_Feedback; }
    const PlaytestFeedbackStore& Feedback() const { return m_Feedback; }

    /// The panel and the assistant observe and control the same encounter.
    bool RunInPanel(std::string_view id, std::string_view digest);
    void StopPlaytest();
    uint64_t PlaytestVersion() const { return m_PlaytestVersion; }
    uint64_t TestVersion() const { return m_TestVersion; }
    const std::string& TestName() const { return m_TestName; }
    const nlohmann::json& LastTest() const { return m_LastTest; }
    bool Running() const { return !m_Running.expired(); }

    /// Save a submitted request, its cause and its original files in the local project.
    std::string RecordRequest(std::string kind, std::string author, std::string source, std::string text,
                              const std::vector<PromptFile>& files, nlohmann::json details = {}, std::string parent = {});
    /// Host action only. Keep the submitted request with its approved preview.
    nlohmann::json KeepDirection(const Editor::GameDirection& direction, bool saveNote);
    JobSystem::JobChannel& ReferenceJobs();

    void ShowStudio(bool show = true) { m_ShowStudio = show; }
    bool StudioRequested() const { return m_ShowStudio; }
    const Editor::GameWorkspace& Workspace() const { return m_Workspace; }

    /// The panel opens a draft. A variation never sends a prompt on its own.
    void AskForVariation(std::string id) { m_Variation = std::move(id); }
    std::string TakeVariation() { return std::exchange(m_Variation, {}); }

    /// Decisions are made in the editor. Assistant requests can only propose them.
    bool ReviewIntent(std::string_view id, bool accept);

    /// Handles one `creator_*` command. Returns true when `method` is owned by this service.
    bool HandleCommand(std::string_view method,
                       const nlohmann::json& params,
                       nlohmann::json& outResult);

private:
    friend class CreatorSessionEditorPlugin;
    struct Writing
    {
        std::string Request;
        JobSystem::TaskHandle Handle;
    };
    void RecordReferences(const std::string& id, const std::string& digest);
    template <class Writer>
    void WriteReferences(const std::string& id, Writer save);
    void PollReferences(bool closing);
    std::unique_ptr<JobSystem::JobChannel> m_ReferenceJobs;
    std::vector<Writing> m_Writing;

    void PollPanelRun();
    nlohmann::json ProposeIntent(const nlohmann::json& request);
    nlohmann::json SubmitFeedback(const nlohmann::json& request, bool record = true);
    nlohmann::json ListFeedback(const nlohmann::json& request) const;
    bool StoreReadable(std::string_view file) const;
    std::filesystem::path StoreDir() const;

    std::vector<std::string> m_UnreadableStores;
    Editor::DeferredCommandPoll m_PanelRun;
    std::weak_ptr<GameplayPlaytest> m_Running;
    nlohmann::json m_LastTest;
    std::string m_TestName;
    uint64_t m_TestVersion = 1;
    uint64_t m_AssetVersion = 1;
    uint64_t m_PlaytestVersion = 1;
    bool m_ShowStudio = false;
    Editor::GameWorkspace m_Workspace;
    std::string m_Variation;
    std::filesystem::path m_BoundProjectRoot;
    CreatorSession m_Session;
    AssetCandidateStore m_AssetJobs;
    CreatorAssetSlots m_Slots{m_Session, m_AssetJobs};
    CompilationReceiptStore m_Receipts;
    LiveTuningRegistry m_Tuning;
    LiveTuningController m_Live{m_Session, m_Tuning};
    Editor::GameViewSnapshots* m_GameSnapshots = nullptr;
    Editor::SessionDirections* m_Directions = nullptr;
    Event<> m_PanelUpdate;
    PlaytestFeedbackStore m_Feedback;
};

/// Lightweight editor plugin exposing CreatorSessionService commands over the debug server.
class CreatorSessionEditorPlugin final : public Editor::IEditorPlugin
{
public:
    void SetWorkspaceUpdate(void (*update)()) { m_UpdateWorkspace = update; }
    const Plugins::PluginDescriptor& GetDescriptor() const override;
    void OnEditorAttach(const Editor::EditorHostServices& services) override;
    void OnEditorUpdate() override;
    void OnSceneInvalidated() override;
    void OnEditorShutdown() override;
    bool TryInvokeCommand(std::string_view method,
                          const nlohmann::json& parameters,
                          nlohmann::json& result) override;
    void OnPlayModeStateChanged(Editor::EditorPlayModePhase phase) override;
    bool TryStartDeferredCommand(std::string_view method, const nlohmann::json& parameters,
                                 Editor::DeferredCommandPoll& poll) override;

private:
    void (*m_UpdateWorkspace)() = nullptr;
    std::function<bool()> m_IsPaused;
};

} // namespace GameEngine::CreatorSession
