#include "Editor/Registries/EditorMenuRegistry.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "FluidPhysicsPanel.h"
#include "Types/ScopedSubscription.h"

#include <memory>

namespace
{

std::unique_ptr<GameEngine::UIElement> MakeFluidPhysicsPanel()
{
    return std::make_unique<GameEngine::FluidPhysics::FluidPhysicsPanel>();
}

struct FluidPhysicsEditorModuleRegistrar
{
    GameEngine::ScopedSubscription MenuSubscription;

    FluidPhysicsEditorModuleRegistrar()
    {
        using GameEngine::FluidPhysics::FluidPhysicsPanel;
        GameEngine::Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {FluidPhysicsPanel::kAssetSourceAlias, FluidPhysicsPanel::kChromeStyleAssetPath});

        GameEngine::Editor::EditorPanelDescriptor panel;
        panel.PanelId = FluidPhysicsPanel::kPanelId;
        panel.Title = "Fluid Physics";
        panel.TabIconClass = FluidPhysicsPanel::kTabIconClass;
        panel.AssetSourceAlias = FluidPhysicsPanel::kAssetSourceAlias;
        panel.LayoutAssetPath = FluidPhysicsPanel::kLayoutAssetPath;
        panel.StyleAssetPath = FluidPhysicsPanel::kStyleAssetPath;
        panel.DefaultDockAnchorPanelId = "SceneView";
        panel.ShowOnTopToolbarByDefault = false;
        panel.Factory = &MakeFluidPhysicsPanel;
        GameEngine::Editor::EditorPanelRegistry::Get().RegisterPanel(std::move(panel));

        MenuSubscription = GameEngine::Editor::EditorMenuRegistry::Get().RegisterMenuItem({
            "Tools/Fluid Physics",
            0,
            [] { GameEngine::Editor::EditorPanelRegistry::Get().OpenPanel(FluidPhysicsPanel::kPanelId); }
        });
    }

    ~FluidPhysicsEditorModuleRegistrar()
    {
        MenuSubscription.Reset();
    }
};

FluidPhysicsEditorModuleRegistrar s_FluidPhysicsEditorModuleRegistrar;

} // namespace
