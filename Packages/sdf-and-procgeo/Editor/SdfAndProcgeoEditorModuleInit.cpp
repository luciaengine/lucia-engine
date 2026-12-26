#include "SdfAndProcgeoPanel.h"

#include "Editor/Registries/EditorMenuRegistry.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Types/ScopedSubscription.h"

#include <memory>

namespace GameEngine::SdfAndProcgeo
{
namespace
{

std::unique_ptr<UIElement> MakeSdfAndProcgeoPanel()
{
    return std::make_unique<SdfAndProcgeoPanel>();
}

struct SdfAndProcgeoEditorRegistrar
{
    ScopedSubscription MenuSubscription;

    SdfAndProcgeoEditorRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {SdfAndProcgeoPanel::kAssetSourceAlias, SdfAndProcgeoPanel::kChromeStyleAssetPath});

        Editor::EditorPanelDescriptor panel;
        panel.PanelId = SdfAndProcgeoPanel::kPanelId;
        panel.Title = "SDF & ProcGeo";
        panel.TabIconClass = SdfAndProcgeoPanel::kTabIconClass;
        panel.AssetSourceAlias = SdfAndProcgeoPanel::kAssetSourceAlias;
        panel.LayoutAssetPath = SdfAndProcgeoPanel::kLayoutAssetPath;
        panel.StyleAssetPath = SdfAndProcgeoPanel::kStyleAssetPath;
        panel.ShowOnTopToolbarByDefault = false;
        panel.Factory = &MakeSdfAndProcgeoPanel;
        Editor::EditorPanelRegistry::Get().RegisterPanel(std::move(panel));

        MenuSubscription = Editor::EditorMenuRegistry::Get().RegisterMenuItem({
            "Tools/SDF & ProcGeo",
            0,
            [] { Editor::EditorPanelRegistry::Get().OpenPanel(SdfAndProcgeoPanel::kPanelId); }
        });
    }
};

SdfAndProcgeoEditorRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::SdfAndProcgeo
