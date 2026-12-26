#include "VoxelWorldPanel.h"

#include "Editor/Registries/EditorMenuRegistry.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Types/ScopedSubscription.h"

#include <memory>

namespace GameEngine::VoxelWorld
{
namespace
{

std::unique_ptr<UIElement> MakeVoxelWorldPanel()
{
    return std::make_unique<VoxelWorldPanel>();
}

struct VoxelWorldEditorRegistrar
{
    ScopedSubscription MenuSubscription;

    VoxelWorldEditorRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {VoxelWorldPanel::kAssetSourceAlias, VoxelWorldPanel::kChromeStyleAssetPath});

        Editor::EditorPanelDescriptor panel;
        panel.PanelId = VoxelWorldPanel::kPanelId;
        panel.Title = "Voxel World";
        panel.TabIconClass = VoxelWorldPanel::kTabIconClass;
        panel.AssetSourceAlias = VoxelWorldPanel::kAssetSourceAlias;
        panel.LayoutAssetPath = VoxelWorldPanel::kLayoutAssetPath;
        panel.StyleAssetPath = VoxelWorldPanel::kStyleAssetPath;
        panel.ShowOnTopToolbarByDefault = false;
        panel.Factory = &MakeVoxelWorldPanel;
        Editor::EditorPanelRegistry::Get().RegisterPanel(std::move(panel));

        MenuSubscription = Editor::EditorMenuRegistry::Get().RegisterMenuItem({
            "Tools/Voxel World",
            0,
            [] { Editor::EditorPanelRegistry::Get().OpenPanel(VoxelWorldPanel::kPanelId); }
        });
    }
};

VoxelWorldEditorRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::VoxelWorld
