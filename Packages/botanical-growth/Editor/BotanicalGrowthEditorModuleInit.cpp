#include "BotanicalGrowthPanel.h"

#include "Editor/Registries/EditorMenuRegistry.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Types/ScopedSubscription.h"

#include <memory>

namespace GameEngine::BotanicalGrowth
{
namespace
{

std::unique_ptr<UIElement> MakeBotanicalGrowthPanel()
{
    return std::make_unique<BotanicalGrowthPanel>();
}

struct BotanicalGrowthEditorRegistrar
{
    ScopedSubscription MenuSubscription;

    BotanicalGrowthEditorRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {BotanicalGrowthPanel::kAssetSourceAlias, BotanicalGrowthPanel::kChromeStyleAssetPath});

        Editor::EditorPanelDescriptor panel;
        panel.PanelId = BotanicalGrowthPanel::kPanelId;
        panel.Title = "Botanical Growth";
        panel.TabIconClass = BotanicalGrowthPanel::kTabIconClass;
        panel.AssetSourceAlias = BotanicalGrowthPanel::kAssetSourceAlias;
        panel.LayoutAssetPath = BotanicalGrowthPanel::kLayoutAssetPath;
        panel.StyleAssetPath = BotanicalGrowthPanel::kStyleAssetPath;
        panel.ShowOnTopToolbarByDefault = false;
        panel.Factory = &MakeBotanicalGrowthPanel;
        Editor::EditorPanelRegistry::Get().RegisterPanel(std::move(panel));

        MenuSubscription = Editor::EditorMenuRegistry::Get().RegisterMenuItem({
            "Tools/Botanical Growth",
            0,
            [] { Editor::EditorPanelRegistry::Get().OpenPanel(BotanicalGrowthPanel::kPanelId); }
        });
    }
};

BotanicalGrowthEditorRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::BotanicalGrowth
