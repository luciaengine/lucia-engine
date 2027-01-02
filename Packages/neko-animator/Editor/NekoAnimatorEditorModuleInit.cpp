#include "NekoAnimatorComponent.h"
#include "NekoAnimatorInspector.h"
#include "NekoAnimatorPanel.h"

#include "ECS/ECS.h"
#include "Editor/Entities/EditorComponentTraits.h"
#include "Editor/Registries/EditorMenuRegistry.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Editor/Registries/EditorPluginRegistry.h"
#include "InspectorRegistry.h"
#include "PluginAPI/EnginePlugin.h"
#include "Types/ScopedSubscription.h"

#include <memory>

namespace GameEngine::NekoAnimator
{
namespace
{

std::unique_ptr<UIElement> MakeNekoAnimatorPanel()
{
    return std::make_unique<NekoAnimatorPanel>();
}

class NekoAnimatorEditorPlugin final : public Editor::IEditorPlugin
{
  public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor descriptor{
            "com.lucia.neko-animator.editor",
            "Neko Animator Editor",
            "0.2.0",
            true,
        };
        return descriptor;
    }

    void RegisterInspectors() override
    {
        InspectorRegistry::Get().RegisterComponentInspector<Components::NekoAnimator>(
            [](const InspectorContext& ctx) { BuildNekoAnimatorInspector(ctx); });
    }
};

NekoAnimatorEditorPlugin& GetPlugin()
{
    static NekoAnimatorEditorPlugin plugin;
    return plugin;
}

struct NekoAnimatorEditorModuleRegistrar
{
    ScopedSubscription MenuSubscription;

    NekoAnimatorEditorModuleRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {NekoAnimatorPanel::kAssetSourceAlias, NekoAnimatorPanel::kChromeStyleAssetPath});

        Editor::EditorComponentTraits traits;
        traits.DisplayName = "Neko Animator";
        traits.InspectorCategory = "Animation";
        traits.InspectorIconClass = "neko-animator-inspector-icon";
        traits.InspectorTooltip =
            "Multi-keyframe pose timeline, analytical 2-bone limb IK, world-space pinning, breathing, and head-look.";
        Editor::EditorComponentTraitsRegistry::Get().Register(
            ECS::GetComponentTypeId<Components::NekoAnimator>(), std::move(traits));

        Editor::EditorPanelDescriptor panel;
        panel.PanelId = NekoAnimatorPanel::kPanelId;
        panel.Title = "Neko Animator";
        panel.TabIconClass = NekoAnimatorPanel::kTabIconClass;
        panel.AssetSourceAlias = NekoAnimatorPanel::kAssetSourceAlias;
        panel.LayoutAssetPath = NekoAnimatorPanel::kLayoutAssetPath;
        panel.StyleAssetPath = NekoAnimatorPanel::kStyleAssetPath;
        panel.DefaultDockAnchorPanelId = "Inspector";
        panel.ShowOnTopToolbarByDefault = false;
        panel.Factory = &MakeNekoAnimatorPanel;
        Editor::EditorPanelRegistry::Get().RegisterPanel(std::move(panel));

        MenuSubscription = Editor::EditorMenuRegistry::Get().RegisterMenuItem({
            "Tools/Animation/Neko Animator",
            0,
            [] { Editor::EditorPanelRegistry::Get().OpenPanel(NekoAnimatorPanel::kPanelId); },
        });

        Editor::EditorPluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

NekoAnimatorEditorModuleRegistrar s_NekoAnimatorEditorRegistrar;

} // namespace
} // namespace GameEngine::NekoAnimator
