#pragma once

#include "AssetCandidateStore.h"
#include "CompilationReceipt.h"
#include "CreatorSessionState.h"
#include "LiveTuningSchema.h"

#include "Editor/Registries/EditorPluginRegistry.h"

#include <filesystem>
#include <nlohmann/json.hpp>
#include <string_view>

namespace GameEngine::CreatorSession
{

/// Facade owning the CreatorSession state machine and supporting registries,
/// exposing clean JSON-RPC command handling for the 8 `creator_*` MCP methods.
class CreatorSessionService
{
public:
    static CreatorSessionService& Get();

    CreatorSessionService();

    /// Binds WAL journal and persistent project stores under `<projectRoot>/.lucia/creator-session/`.
    /// Safe no-op if `projectRoot` is empty or already bound. Replays existing journal and loads stores.
    void BindProjectRoot(const std::filesystem::path& projectRoot);

    /// Flushes persistent asset job, compilation receipt, and feedback stores to the bound project root.
    void SaveProjectStores() const;

    const std::filesystem::path& BoundProjectRoot() const { return m_BoundProjectRoot; }

    CreatorSession& Session() { return m_Session; }
    const CreatorSession& Session() const { return m_Session; }

    AssetCandidateStore& AssetJobs() { return m_AssetJobs; }
    const AssetCandidateStore& AssetJobs() const { return m_AssetJobs; }

    CompilationReceiptStore& Receipts() { return m_Receipts; }
    const CompilationReceiptStore& Receipts() const { return m_Receipts; }

    LiveTuningRegistry& Tuning() { return m_Tuning; }
    const LiveTuningRegistry& Tuning() const { return m_Tuning; }

    PlaytestFeedbackStore& Feedback() { return m_Feedback; }
    const PlaytestFeedbackStore& Feedback() const { return m_Feedback; }

    /// Handles one `creator_*` command. Returns true when `method` is owned by this service.
    bool HandleCommand(std::string_view method,
                       const nlohmann::json& params,
                       nlohmann::json& outResult);

private:
    std::filesystem::path StoreDir() const;

    std::filesystem::path m_BoundProjectRoot;
    CreatorSession m_Session;
    AssetCandidateStore m_AssetJobs;
    CompilationReceiptStore m_Receipts;
    LiveTuningRegistry m_Tuning;
    PlaytestFeedbackStore m_Feedback;
};

/// Lightweight editor plugin exposing CreatorSessionService commands over the debug server.
class CreatorSessionEditorPlugin final : public Editor::IEditorPlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override;
    void OnEditorAttach(const Editor::EditorHostServices& services) override;
    void OnSceneInvalidated() override;
    void OnEditorShutdown() override;
    bool TryInvokeCommand(std::string_view method,
                          const nlohmann::json& parameters,
                          nlohmann::json& result) override;
    void OnPlayModeStateChanged(Editor::EditorPlayModePhase phase) override;
};

} // namespace GameEngine::CreatorSession
