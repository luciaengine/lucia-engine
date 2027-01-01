#include "AgentReplyActions.h"
#include "AiAssistantPanelService.h"
#include "AiAssistantSettings.h"
#include "AssistantGate.h"
#include "CopyReplyAction.h"
#include "CreatorSession/CreatorSessionService.h"
#include "CreatorSession/CreatorStudio.h"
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

        GameEngine::AgentReplyActions::Register(GameEngine::AgentReplyActions::Variation());
        GameEngine::AgentReplyActions::Register({"copy", "Copy", "Copy the reply text", GameEngine::CopyReply, {}, false, {}});
        GameEngine::RegisterMarkupActions();

        GameEngine::AiAssistantSettings::Register();

        GameEngine::Editor::DebugRequestGateRegistry::Get().Register(
            GameEngine::AssistantGate::Get().AsDebugRequestGate());

        static GameEngine::CreatorSession::CreatorSessionEditorPlugin s_CreatorSessionPlugin;
        s_CreatorSessionPlugin.SetWorkspaceUpdate(GameEngine::CreatorSession::UpdateStudio);
        GameEngine::Editor::EditorPluginRegistry::Get().RegisterPlugin(s_CreatorSessionPlugin);

        GameEngine::Editor::EditorSceneCommands::Get().SetAssetJobEventHandler(
            [](const GameEngine::Editor::AssetJobEvent& ev) {
                GameEngine::CreatorSession::CreatorSessionService::Get().RecordAssetEvent(ev);
            });

        GameEngine::Editor::EditorPanelDescriptor liveTuningPanel;
        liveTuningPanel.PanelId = "LiveTuning";
        liveTuningPanel.Title = "Live Tuning";
        liveTuningPanel.AssetSourceAlias = "ai-assistant";
        liveTuningPanel.LayoutAssetPath = "Editor/UI/panels/LiveTuningPanel.uxml";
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
