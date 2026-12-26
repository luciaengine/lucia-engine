#include "HydrologyRiversPanel.h"

#include "Editor/Registries/EditorMenuRegistry.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Types/ScopedSubscription.h"

#include <memory>

namespace GameEngine::HydrologyRivers
{
namespace
{

std::unique_ptr<UIElement> MakeHydrologyRiversPanel()
{
    return std::make_unique<HydrologyRiversPanel>();
}

struct HydrologyRiversEditorRegistrar
{
    ScopedSubscription MenuSubscription;

    HydrologyRiversEditorRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {HydrologyRiversPanel::kAssetSourceAlias, HydrologyRiversPanel::kChromeStyleAssetPath});

        Editor::EditorPanelDescriptor panel;
        panel.PanelId = HydrologyRiversPanel::kPanelId;
        panel.Title = "Hydrology & Rivers";
        panel.TabIconClass = HydrologyRiversPanel::kTabIconClass;
        panel.AssetSourceAlias = HydrologyRiversPanel::kAssetSourceAlias;
        panel.LayoutAssetPath = HydrologyRiversPanel::kLayoutAssetPath;
        panel.StyleAssetPath = HydrologyRiversPanel::kStyleAssetPath;
        panel.ShowOnTopToolbarByDefault = false;
        panel.Factory = &MakeHydrologyRiversPanel;
        Editor::EditorPanelRegistry::Get().RegisterPanel(std::move(panel));

        MenuSubscription = Editor::EditorMenuRegistry::Get().RegisterMenuItem({
            "Tools/Hydrology & Rivers",
            0,
            [] { Editor::EditorPanelRegistry::Get().OpenPanel(HydrologyRiversPanel::kPanelId); }
        });
    }
};

HydrologyRiversEditorRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::HydrologyRivers
