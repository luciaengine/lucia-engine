#include "GameFeelPanel.h"

#include "Editor/Registries/EditorMenuRegistry.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Types/ScopedSubscription.h"

#include <memory>

namespace GameEngine::GameFeel
{
namespace
{

std::unique_ptr<UIElement> MakeGameFeelPanel()
{
    return std::make_unique<GameFeelPanel>();
}

struct GameFeelEditorRegistrar
{
    ScopedSubscription MenuSubscription;

    GameFeelEditorRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {GameFeelPanel::kAssetSourceAlias, GameFeelPanel::kChromeStyleAssetPath});

        Editor::EditorPanelDescriptor panel;
        panel.PanelId = GameFeelPanel::kPanelId;
        panel.Title = "Game Feel";
        panel.TabIconClass = GameFeelPanel::kTabIconClass;
        panel.AssetSourceAlias = GameFeelPanel::kAssetSourceAlias;
        panel.LayoutAssetPath = GameFeelPanel::kLayoutAssetPath;
        panel.StyleAssetPath = GameFeelPanel::kStyleAssetPath;
        panel.ShowOnTopToolbarByDefault = false;
        panel.Factory = &MakeGameFeelPanel;
        Editor::EditorPanelRegistry::Get().RegisterPanel(std::move(panel));

        MenuSubscription = Editor::EditorMenuRegistry::Get().RegisterMenuItem({
            "Tools/Game Feel",
            0,
            [] { Editor::EditorPanelRegistry::Get().OpenPanel(GameFeelPanel::kPanelId); }
        });
    }
};

GameFeelEditorRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::GameFeel
