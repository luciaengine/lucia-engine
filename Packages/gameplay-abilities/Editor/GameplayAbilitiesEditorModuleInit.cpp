#include "GameplayAbilitiesPanel.h"

#include "Editor/Registries/EditorMenuRegistry.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Types/ScopedSubscription.h"

#include <memory>

namespace GameEngine::GameplayAbilities
{
namespace
{

std::unique_ptr<UIElement> MakeGameplayAbilitiesPanel()
{
    return std::make_unique<GameplayAbilitiesPanel>();
}

struct GameplayAbilitiesEditorRegistrar
{
    ScopedSubscription MenuSubscription;

    GameplayAbilitiesEditorRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {GameplayAbilitiesPanel::kAssetSourceAlias, GameplayAbilitiesPanel::kChromeStyleAssetPath});

        Editor::EditorPanelDescriptor panel;
        panel.PanelId = GameplayAbilitiesPanel::kPanelId;
        panel.Title = "Gameplay Abilities";
        panel.TabIconClass = GameplayAbilitiesPanel::kTabIconClass;
        panel.AssetSourceAlias = GameplayAbilitiesPanel::kAssetSourceAlias;
        panel.LayoutAssetPath = GameplayAbilitiesPanel::kLayoutAssetPath;
        panel.StyleAssetPath = GameplayAbilitiesPanel::kStyleAssetPath;
        panel.ShowOnTopToolbarByDefault = false;
        panel.Factory = &MakeGameplayAbilitiesPanel;
        Editor::EditorPanelRegistry::Get().RegisterPanel(std::move(panel));

        MenuSubscription = Editor::EditorMenuRegistry::Get().RegisterMenuItem({
            "Tools/Gameplay Abilities",
            0,
            [] { Editor::EditorPanelRegistry::Get().OpenPanel(GameplayAbilitiesPanel::kPanelId); }
        });
    }
};

GameplayAbilitiesEditorRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::GameplayAbilities
