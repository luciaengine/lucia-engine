#include "StylizedRenderingPanel.h"

#include "Editor/Registries/EditorMenuRegistry.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Types/ScopedSubscription.h"

#include <memory>

namespace GameEngine::StylizedRendering
{
namespace
{

std::unique_ptr<UIElement> MakeStylizedRenderingPanel()
{
    return std::make_unique<StylizedRenderingPanel>();
}

struct StylizedRenderingEditorRegistrar
{
    ScopedSubscription MenuSubscription;

    StylizedRenderingEditorRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {StylizedRenderingPanel::kAssetSourceAlias, StylizedRenderingPanel::kChromeStyleAssetPath});

        Editor::EditorPanelDescriptor panel;
        panel.PanelId = StylizedRenderingPanel::kPanelId;
        panel.Title = "Stylized Rendering";
        panel.TabIconClass = StylizedRenderingPanel::kTabIconClass;
        panel.AssetSourceAlias = StylizedRenderingPanel::kAssetSourceAlias;
        panel.LayoutAssetPath = StylizedRenderingPanel::kLayoutAssetPath;
        panel.StyleAssetPath = StylizedRenderingPanel::kStyleAssetPath;
        panel.ShowOnTopToolbarByDefault = false;
        panel.Factory = &MakeStylizedRenderingPanel;
        Editor::EditorPanelRegistry::Get().RegisterPanel(std::move(panel));

        MenuSubscription = Editor::EditorMenuRegistry::Get().RegisterMenuItem({
            "Tools/Stylized Rendering",
            0,
            [] { Editor::EditorPanelRegistry::Get().OpenPanel(StylizedRenderingPanel::kPanelId); }
        });
    }
};

StylizedRenderingEditorRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::StylizedRendering
