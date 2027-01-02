#include "KimodoMotionComponent.h"
#include "KimodoMotionInspector.h"
#include "KimodoMotionPanel.h"

#include "ECS/ECS.h"
#include "Editor/Entities/EditorComponentTraits.h"
#include "Editor/Registries/EditorMenuRegistry.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Editor/Registries/EditorPluginRegistry.h"
#include "InspectorRegistry.h"
#include "PluginAPI/EnginePlugin.h"
#include "Types/ScopedSubscription.h"

#include <memory>

namespace GameEngine::KimodoMotion
{
namespace
{

std::unique_ptr<UIElement> MakeKimodoMotionPanel()
{
    return std::make_unique<KimodoMotionPanel>();
}

class KimodoMotionEditorPlugin final : public Editor::IEditorPlugin
{
  public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor descriptor{
            "com.lucia.kimodo-motion.editor",
            "Kimodo Motion Editor",
            "0.1.0",
            true,
        };
        return descriptor;
    }

    void RegisterInspectors() override
    {
        InspectorRegistry::Get().RegisterComponentInspector<Components::KimodoMotion>(
            [](const InspectorContext& ctx) { BuildKimodoMotionInspector(ctx); });
    }
};

KimodoMotionEditorPlugin& GetPlugin()
{
    static KimodoMotionEditorPlugin plugin;
    return plugin;
}

struct KimodoMotionEditorRegistrar
{
    ScopedSubscription MenuSubscription;

    KimodoMotionEditorRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {KimodoMotionPanel::kAssetSourceAlias, KimodoMotionPanel::kChromeStyleAssetPath});

        Editor::EditorComponentTraits traits;
        traits.DisplayName = "Kimodo Motion";
        traits.InspectorCategory = "Animation";
        traits.InspectorIconClass = "kimodo-motion-inspector-icon";
        traits.InspectorTooltip =
            "Two-stage clean-room kinematic motion synthesis for SOMA (77/30-joint) and G1 (34-joint) skeletons.";
        Editor::EditorComponentTraitsRegistry::Get().Register(
            ECS::GetComponentTypeId<Components::KimodoMotion>(), std::move(traits));

        Editor::EditorPanelDescriptor panel;
        panel.PanelId = KimodoMotionPanel::kPanelId;
        panel.Title = "Kimodo Motion";
        panel.TabIconClass = KimodoMotionPanel::kTabIconClass;
        panel.AssetSourceAlias = KimodoMotionPanel::kAssetSourceAlias;
        panel.LayoutAssetPath = KimodoMotionPanel::kLayoutAssetPath;
        panel.StyleAssetPath = KimodoMotionPanel::kStyleAssetPath;
        panel.DefaultDockAnchorPanelId = "Inspector";
        panel.ShowOnTopToolbarByDefault = false;
        panel.Factory = &MakeKimodoMotionPanel;
        Editor::EditorPanelRegistry::Get().RegisterPanel(std::move(panel));

        MenuSubscription = Editor::EditorMenuRegistry::Get().RegisterMenuItem({
            "Tools/Animation/Kimodo Motion",
            0,
            [] { Editor::EditorPanelRegistry::Get().OpenPanel(KimodoMotionPanel::kPanelId); }
        });

        Editor::EditorPluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

KimodoMotionEditorRegistrar s_KimodoMotionEditorRegistrar;

} // namespace
} // namespace GameEngine::KimodoMotion
