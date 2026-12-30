#include "AgentReplyActions.h"
#include "AiAssistantPanelService.h"
#include "AiAssistantSettings.h"
#include "AssistantGate.h"
#include "CopyReplyAction.h"
#include "CreatorSession/CreatorSessionService.h"
#include "CreatorSession/LiveTuningPanel.h"
#include "MarkupActions.h"
#include "PromptPanel.h"

#include "Editor/Registries/DebugRequestGateRegistry.h"
#include "Editor/Registries/EditorAssistantBridge.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Editor/Registries/EditorPluginRegistry.h"
#include "Editor/Registries/EditorSceneCommands.h"

#include <memory>
#include <utility>

namespace
{

struct AiAssistantEditorModuleRegistrar
{
    AiAssistantEditorModuleRegistrar()
    {
        GameEngine::Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {"ai-assistant", "Editor/UI/PromptPanelChrome.css"});

        GameEngine::Editor::EditorPanelDescriptor panel;
        panel.PanelId = "AIAssistant";
        panel.Title = "AI Assistant";
        panel.TabIconClass = "prompt-panel-tab-icon";
        panel.AssetSourceAlias = "ai-assistant";
        panel.LayoutAssetPath = "Editor/UI/panels/PromptPanel.uxml";
        panel.StyleAssetPath = "Editor/UI/panels/PromptPanel.css";
        panel.DefaultDockAnchorPanelId = "SceneView";
        panel.ShowOnTopToolbarByDefault = true;
        panel.Factory = []() -> std::unique_ptr<GameEngine::UIElement> {
            return std::make_unique<GameEngine::PromptPanel>();
        };
        GameEngine::Editor::EditorPanelRegistry::Get().RegisterPanel(std::move(panel));

        GameEngine::AgentReplyActions::Register({"copy", "Copy", "Copy the reply text", GameEngine::CopyReply, {}, false, {}});
        GameEngine::RegisterMarkupActions();

        GameEngine::AiAssistantSettings::Register();

        GameEngine::Editor::DebugRequestGateRegistry::Get().Register(
            GameEngine::AssistantGate::Get().AsDebugRequestGate());

        static GameEngine::CreatorSession::CreatorSessionEditorPlugin s_CreatorSessionPlugin;
        GameEngine::Editor::EditorPluginRegistry::Get().RegisterPlugin(s_CreatorSessionPlugin);

        GameEngine::Editor::EditorSceneCommands::Get().SetAssetJobEventHandler(
            [](const GameEngine::Editor::AssetJobEvent& ev) {
                auto& store = GameEngine::CreatorSession::CreatorSessionService::Get().AssetJobs();
                std::string err;
                switch (ev.EventKind)
                {
                case GameEngine::Editor::AssetJobEvent::Kind::Enqueued:
                {
                    GameEngine::CreatorSession::AssetJobRecord job;
                    job.JobId = ev.JobId;
                    job.OriginTurnId = ev.OriginTurnId;
                    job.Provider = ev.Provider;
                    job.TargetSlot = ev.TargetSlot;
                    store.EnqueueJob(std::move(job), err);
                    break;
                }
                case GameEngine::Editor::AssetJobEvent::Kind::Running:
                    store.MarkJobRunning(ev.JobId);
                    break;
                case GameEngine::Editor::AssetJobEvent::Kind::Completed:
                {
                    GameEngine::CreatorSession::AssetCandidate cand;
                    cand.CandidateId = ev.CandidateId;
                    cand.ContentDigest = ev.ContentDigest;
                    cand.AssetPath = ev.AssetPath;
                    cand.SlotKind = ev.SlotKind;
                    cand.Provider = ev.Provider;
                    cand.Prompt = ev.Prompt;
                    cand.License = ev.License;
                    store.CompleteJobWithCandidate(ev.JobId, std::move(cand), err);
                    break;
                }
                case GameEngine::Editor::AssetJobEvent::Kind::Failed:
                    store.FailJob(ev.JobId, ev.Error);
                    break;
                }
            });

        GameEngine::Editor::EditorPanelDescriptor liveTuningPanel;
        liveTuningPanel.PanelId = "LiveTuning";
        liveTuningPanel.Title = "Live Tuning";
        liveTuningPanel.AssetSourceAlias = "ai-assistant";
        liveTuningPanel.StyleAssetPath = "Editor/UI/panels/LiveTuningPanel.css";
        liveTuningPanel.DefaultDockAnchorPanelId = "Inspector";
        liveTuningPanel.ShowOnTopToolbarByDefault = false;
        liveTuningPanel.Factory = []() -> std::unique_ptr<GameEngine::UIElement> {
            return std::make_unique<GameEngine::CreatorSession::LiveTuningPanel>();
        };
        GameEngine::Editor::EditorPanelRegistry::Get().RegisterPanel(std::move(liveTuningPanel));

        GameEngine::Editor::EditorAssistantBridge::Get().SetPromptHandler([](std::string prompt) {
            GameEngine::AiAssistantPanelService::Prefill(std::move(prompt));
            GameEngine::Editor::EditorPanelRegistry::Get().OpenPanel("AIAssistant");
        });
    }
};

AiAssistantEditorModuleRegistrar s_AiAssistantEditorModuleRegistrar;

} // namespace
