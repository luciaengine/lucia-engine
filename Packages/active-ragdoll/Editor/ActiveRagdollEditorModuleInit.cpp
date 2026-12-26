#include "ActiveRagdollPanel.h"

#include "Editor/Registries/EditorMenuRegistry.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Types/ScopedSubscription.h"

#include <memory>

namespace GameEngine::ActiveRagdoll
{
namespace
{

std::unique_ptr<UIElement> MakeActiveRagdollPanel()
{
    return std::make_unique<ActiveRagdollPanel>();
}

struct ActiveRagdollEditorModuleRegistrar
{
    ScopedSubscription MenuSubscription;

    ActiveRagdollEditorModuleRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {ActiveRagdollPanel::kAssetSourceAlias, ActiveRagdollPanel::kChromeStyleAssetPath});

        Editor::EditorPanelDescriptor panel;
        panel.PanelId = ActiveRagdollPanel::kPanelId;
        panel.Title = "Active Ragdoll";
        panel.TabIconClass = ActiveRagdollPanel::kTabIconClass;
        panel.AssetSourceAlias = ActiveRagdollPanel::kAssetSourceAlias;
        panel.LayoutAssetPath = ActiveRagdollPanel::kLayoutAssetPath;
        panel.StyleAssetPath = ActiveRagdollPanel::kStyleAssetPath;
        panel.DefaultDockAnchorPanelId = "Inspector";
        panel.ShowOnTopToolbarByDefault = false;
        panel.Factory = &MakeActiveRagdollPanel;
        Editor::EditorPanelRegistry::Get().RegisterPanel(std::move(panel));

        MenuSubscription = Editor::EditorMenuRegistry::Get().RegisterMenuItem({
            "Tools/Active Ragdoll",
            0,
            [] { Editor::EditorPanelRegistry::Get().OpenPanel(ActiveRagdollPanel::kPanelId); }
        });
    }

    ~ActiveRagdollEditorModuleRegistrar()
    {
        MenuSubscription.Reset();
    }
};

ActiveRagdollEditorModuleRegistrar s_ActiveRagdollEditorModuleRegistrar;

} // namespace
} // namespace GameEngine::ActiveRagdoll
