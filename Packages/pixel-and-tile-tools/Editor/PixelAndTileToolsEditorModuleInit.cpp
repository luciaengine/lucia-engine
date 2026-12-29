#include "PixelAndTileToolsPanel.h"

#include "Editor/Registries/EditorMenuRegistry.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Types/ScopedSubscription.h"

#include <memory>

namespace GameEngine::PixelAndTileTools
{
namespace
{

std::unique_ptr<UIElement> MakePixelAndTileToolsPanel()
{
    return std::make_unique<PixelAndTileToolsPanel>();
}

struct PixelAndTileToolsEditorRegistrar
{
    ScopedSubscription MenuSubscription;

    PixelAndTileToolsEditorRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {PixelAndTileToolsPanel::kAssetSourceAlias, PixelAndTileToolsPanel::kChromeStyleAssetPath});

        Editor::EditorPanelDescriptor panel;
        panel.PanelId = PixelAndTileToolsPanel::kPanelId;
        panel.Title = "Pixel & Tile Tools";
        panel.TabIconClass = PixelAndTileToolsPanel::kTabIconClass;
        panel.AssetSourceAlias = PixelAndTileToolsPanel::kAssetSourceAlias;
        panel.LayoutAssetPath = PixelAndTileToolsPanel::kLayoutAssetPath;
        panel.StyleAssetPath = PixelAndTileToolsPanel::kStyleAssetPath;
        panel.DefaultDockAnchorPanelId = "Inspector";
        panel.ShowOnTopToolbarByDefault = false;
        panel.Factory = &MakePixelAndTileToolsPanel;
        Editor::EditorPanelRegistry::Get().RegisterPanel(std::move(panel));

        MenuSubscription = Editor::EditorMenuRegistry::Get().RegisterMenuItem({
            "Tools/Pixel & Tile Tools",
            0,
            [] { Editor::EditorPanelRegistry::Get().OpenPanel(PixelAndTileToolsPanel::kPanelId); }
        });
    }
};

PixelAndTileToolsEditorRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::PixelAndTileTools
