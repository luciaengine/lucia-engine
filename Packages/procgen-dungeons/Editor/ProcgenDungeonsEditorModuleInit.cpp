#include "ProcgenDungeonsPanel.h"

#include "Editor/Registries/EditorMenuRegistry.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Types/ScopedSubscription.h"

#include <memory>

namespace GameEngine::ProcgenDungeons
{
namespace
{

std::unique_ptr<UIElement> MakeProcgenDungeonsPanel()
{
    return std::make_unique<ProcgenDungeonsPanel>();
}

struct ProcgenDungeonsEditorRegistrar
{
    ScopedSubscription MenuSubscription;

    ProcgenDungeonsEditorRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {ProcgenDungeonsPanel::kAssetSourceAlias, ProcgenDungeonsPanel::kChromeStyleAssetPath});

        Editor::EditorPanelDescriptor panel;
        panel.PanelId = ProcgenDungeonsPanel::kPanelId;
        panel.Title = "Procgen Dungeons";
        panel.TabIconClass = ProcgenDungeonsPanel::kTabIconClass;
        panel.AssetSourceAlias = ProcgenDungeonsPanel::kAssetSourceAlias;
        panel.LayoutAssetPath = ProcgenDungeonsPanel::kLayoutAssetPath;
        panel.StyleAssetPath = ProcgenDungeonsPanel::kStyleAssetPath;
        panel.DefaultDockAnchorPanelId = "Inspector";
        panel.ShowOnTopToolbarByDefault = false;
        panel.Factory = &MakeProcgenDungeonsPanel;
        Editor::EditorPanelRegistry::Get().RegisterPanel(std::move(panel));

        MenuSubscription = Editor::EditorMenuRegistry::Get().RegisterMenuItem({
            "Tools/Procgen Dungeons",
            0,
            [] { Editor::EditorPanelRegistry::Get().OpenPanel(ProcgenDungeonsPanel::kPanelId); }
        });
    }
};

ProcgenDungeonsEditorRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::ProcgenDungeons
