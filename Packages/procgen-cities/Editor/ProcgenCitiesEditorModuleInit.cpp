#include "ProcgenCitiesPanel.h"

#include "Editor/Registries/EditorMenuRegistry.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Types/ScopedSubscription.h"

#include <memory>

namespace GameEngine::ProcgenCities
{
namespace
{

std::unique_ptr<UIElement> MakeProcgenCitiesPanel()
{
    return std::make_unique<ProcgenCitiesPanel>();
}

struct ProcgenCitiesEditorRegistrar
{
    ScopedSubscription MenuSubscription;

    ProcgenCitiesEditorRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {ProcgenCitiesPanel::kAssetSourceAlias, ProcgenCitiesPanel::kChromeStyleAssetPath});

        Editor::EditorPanelDescriptor panel;
        panel.PanelId = ProcgenCitiesPanel::kPanelId;
        panel.Title = "Procgen Cities";
        panel.TabIconClass = ProcgenCitiesPanel::kTabIconClass;
        panel.AssetSourceAlias = ProcgenCitiesPanel::kAssetSourceAlias;
        panel.LayoutAssetPath = ProcgenCitiesPanel::kLayoutAssetPath;
        panel.StyleAssetPath = ProcgenCitiesPanel::kStyleAssetPath;
        panel.DefaultDockAnchorPanelId = "Inspector";
        panel.ShowOnTopToolbarByDefault = false;
        panel.Factory = &MakeProcgenCitiesPanel;
        Editor::EditorPanelRegistry::Get().RegisterPanel(std::move(panel));

        MenuSubscription = Editor::EditorMenuRegistry::Get().RegisterMenuItem({
            "Tools/Procgen Cities",
            0,
            [] { Editor::EditorPanelRegistry::Get().OpenPanel(ProcgenCitiesPanel::kPanelId); }
        });
    }
};

ProcgenCitiesEditorRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::ProcgenCities
