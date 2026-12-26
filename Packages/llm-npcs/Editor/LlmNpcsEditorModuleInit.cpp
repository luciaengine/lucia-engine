#include "LlmNpcsPanel.h"

#include "Editor/Registries/EditorMenuRegistry.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Types/ScopedSubscription.h"

#include <memory>

namespace GameEngine::LlmNpcs
{
namespace
{

std::unique_ptr<UIElement> MakeLlmNpcsPanel()
{
    return std::make_unique<LlmNpcsPanel>();
}

struct LlmNpcsEditorRegistrar
{
    ScopedSubscription MenuSubscription;

    LlmNpcsEditorRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {LlmNpcsPanel::kAssetSourceAlias, LlmNpcsPanel::kChromeStyleAssetPath});

        Editor::EditorPanelDescriptor panel;
        panel.PanelId = LlmNpcsPanel::kPanelId;
        panel.Title = "LLM NPCs";
        panel.TabIconClass = LlmNpcsPanel::kTabIconClass;
        panel.AssetSourceAlias = LlmNpcsPanel::kAssetSourceAlias;
        panel.LayoutAssetPath = LlmNpcsPanel::kLayoutAssetPath;
        panel.StyleAssetPath = LlmNpcsPanel::kStyleAssetPath;
        panel.ShowOnTopToolbarByDefault = false;
        panel.Factory = &MakeLlmNpcsPanel;
        Editor::EditorPanelRegistry::Get().RegisterPanel(std::move(panel));

        MenuSubscription = Editor::EditorMenuRegistry::Get().RegisterMenuItem({
            "Tools/LLM NPCs",
            0,
            [] { Editor::EditorPanelRegistry::Get().OpenPanel(LlmNpcsPanel::kPanelId); }
        });
    }
};

LlmNpcsEditorRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::LlmNpcs
