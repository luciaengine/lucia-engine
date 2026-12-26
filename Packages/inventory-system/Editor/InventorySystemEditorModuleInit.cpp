#include "InventorySystemPanel.h"

#include "Editor/Registries/EditorMenuRegistry.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Types/ScopedSubscription.h"

#include <memory>

namespace GameEngine::InventorySystem
{
namespace
{

std::unique_ptr<UIElement> MakeInventorySystemPanel()
{
    return std::make_unique<InventorySystemPanel>();
}

struct InventorySystemEditorRegistrar
{
    ScopedSubscription MenuSubscription;

    InventorySystemEditorRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {InventorySystemPanel::kAssetSourceAlias, InventorySystemPanel::kChromeStyleAssetPath});

        Editor::EditorPanelDescriptor panel;
        panel.PanelId = InventorySystemPanel::kPanelId;
        panel.Title = "Inventory System";
        panel.TabIconClass = InventorySystemPanel::kTabIconClass;
        panel.AssetSourceAlias = InventorySystemPanel::kAssetSourceAlias;
        panel.LayoutAssetPath = InventorySystemPanel::kLayoutAssetPath;
        panel.StyleAssetPath = InventorySystemPanel::kStyleAssetPath;
        panel.ShowOnTopToolbarByDefault = false;
        panel.Factory = &MakeInventorySystemPanel;
        Editor::EditorPanelRegistry::Get().RegisterPanel(std::move(panel));

        MenuSubscription = Editor::EditorMenuRegistry::Get().RegisterMenuItem({
            "Tools/Inventory System",
            0,
            [] { Editor::EditorPanelRegistry::Get().OpenPanel(InventorySystemPanel::kPanelId); }
        });
    }
};

InventorySystemEditorRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::InventorySystem
