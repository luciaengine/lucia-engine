#include "AssetBakersPanel.h"

#include "Editor/Registries/EditorMenuRegistry.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Types/ScopedSubscription.h"

#include <memory>

namespace GameEngine::AssetBakers
{
namespace
{

std::unique_ptr<UIElement> MakeAssetBakersPanel()
{
    return std::make_unique<AssetBakersPanel>();
}

struct AssetBakersEditorRegistrar
{
    ScopedSubscription MenuSubscription;

    AssetBakersEditorRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {AssetBakersPanel::kAssetSourceAlias, AssetBakersPanel::kChromeStyleAssetPath});

        Editor::EditorPanelDescriptor panel;
        panel.PanelId = AssetBakersPanel::kPanelId;
        panel.Title = "Asset Bakers";
        panel.TabIconClass = AssetBakersPanel::kTabIconClass;
        panel.AssetSourceAlias = AssetBakersPanel::kAssetSourceAlias;
        panel.LayoutAssetPath = AssetBakersPanel::kLayoutAssetPath;
        panel.StyleAssetPath = AssetBakersPanel::kStyleAssetPath;
        panel.DefaultDockAnchorPanelId = "Inspector";
        panel.ShowOnTopToolbarByDefault = false;
        panel.Factory = &MakeAssetBakersPanel;
        Editor::EditorPanelRegistry::Get().RegisterPanel(std::move(panel));

        MenuSubscription = Editor::EditorMenuRegistry::Get().RegisterMenuItem({
            "Tools/Asset Bakers",
            0,
            [] { Editor::EditorPanelRegistry::Get().OpenPanel(AssetBakersPanel::kPanelId); }
        });
    }
};

AssetBakersEditorRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::AssetBakers
