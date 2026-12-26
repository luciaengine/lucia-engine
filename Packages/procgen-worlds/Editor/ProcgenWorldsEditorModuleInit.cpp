#include "ProcgenWorldsPanel.h"

#include "Editor/Registries/EditorMenuRegistry.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Types/ScopedSubscription.h"

#include <memory>

namespace GameEngine::ProcgenWorlds
{
namespace
{

std::unique_ptr<UIElement> MakeProcgenWorldsPanel()
{
    return std::make_unique<ProcgenWorldsPanel>();
}

struct ProcgenWorldsEditorRegistrar
{
    ScopedSubscription MenuSubscription;

    ProcgenWorldsEditorRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {ProcgenWorldsPanel::kAssetSourceAlias, ProcgenWorldsPanel::kChromeStyleAssetPath});

        Editor::EditorPanelDescriptor panel;
        panel.PanelId = ProcgenWorldsPanel::kPanelId;
        panel.Title = "Procgen Worlds";
        panel.TabIconClass = ProcgenWorldsPanel::kTabIconClass;
        panel.AssetSourceAlias = ProcgenWorldsPanel::kAssetSourceAlias;
        panel.LayoutAssetPath = ProcgenWorldsPanel::kLayoutAssetPath;
        panel.StyleAssetPath = ProcgenWorldsPanel::kStyleAssetPath;
        panel.DefaultDockAnchorPanelId = "Inspector";
        panel.ShowOnTopToolbarByDefault = false;
        panel.Factory = &MakeProcgenWorldsPanel;
        Editor::EditorPanelRegistry::Get().RegisterPanel(std::move(panel));

        MenuSubscription = Editor::EditorMenuRegistry::Get().RegisterMenuItem({
            "Tools/Procgen Worlds",
            0,
            [] { Editor::EditorPanelRegistry::Get().OpenPanel(ProcgenWorldsPanel::kPanelId); }
        });
    }
};

ProcgenWorldsEditorRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::ProcgenWorlds
