#include "GarmentClothPanel.h"

#include "Editor/Registries/EditorMenuRegistry.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Types/ScopedSubscription.h"

#include <memory>

namespace GameEngine::GarmentCloth
{
namespace
{

std::unique_ptr<UIElement> MakeGarmentClothPanel()
{
    return std::make_unique<GarmentClothPanel>();
}

struct GarmentClothEditorRegistrar
{
    ScopedSubscription MenuSubscription;

    GarmentClothEditorRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {GarmentClothPanel::kAssetSourceAlias, GarmentClothPanel::kChromeStyleAssetPath});

        Editor::EditorPanelDescriptor panel;
        panel.PanelId = GarmentClothPanel::kPanelId;
        panel.Title = "Garment Cloth";
        panel.TabIconClass = GarmentClothPanel::kTabIconClass;
        panel.AssetSourceAlias = GarmentClothPanel::kAssetSourceAlias;
        panel.LayoutAssetPath = GarmentClothPanel::kLayoutAssetPath;
        panel.StyleAssetPath = GarmentClothPanel::kStyleAssetPath;
        panel.ShowOnTopToolbarByDefault = false;
        panel.Factory = &MakeGarmentClothPanel;
        Editor::EditorPanelRegistry::Get().RegisterPanel(std::move(panel));

        MenuSubscription = Editor::EditorMenuRegistry::Get().RegisterMenuItem({
            "Tools/Garment Cloth",
            0,
            [] { Editor::EditorPanelRegistry::Get().OpenPanel(GarmentClothPanel::kPanelId); }
        });
    }
};

GarmentClothEditorRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::GarmentCloth
