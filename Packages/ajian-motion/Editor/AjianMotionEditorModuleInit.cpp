#include "AjianMotionComponent.h"
#include "AjianMotionInspector.h"
#include "AjianMotionPanel.h"

#include "ECS/ECS.h"
#include "Editor/Entities/EditorComponentTraits.h"
#include "Editor/Registries/EditorMenuRegistry.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Editor/Registries/EditorPluginRegistry.h"
#include "InspectorRegistry.h"
#include "PluginAPI/EnginePlugin.h"
#include "Types/ScopedSubscription.h"

#include <memory>

namespace GameEngine::AjianMotion
{
namespace
{

std::unique_ptr<UIElement> MakeAjianMotionPanel()
{
    return std::make_unique<AjianMotionPanel>();
}

class AjianMotionEditorPlugin final : public Editor::IEditorPlugin
{
  public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor descriptor{
            "com.lucia.ajian-motion.editor",
            "Ajian Motion Editor",
            "0.2.0",
            true,
        };
        return descriptor;
    }

    void RegisterInspectors() override
    {
        InspectorRegistry::Get().RegisterComponentInspector<Components::AjianMotion>(
            [](const InspectorContext& ctx) { BuildAjianMotionInspector(ctx); });
    }
};

AjianMotionEditorPlugin& GetPlugin()
{
    static AjianMotionEditorPlugin plugin;
    return plugin;
}

struct AjianMotionEditorModuleRegistrar
{
    ScopedSubscription MenuSubscription;

    AjianMotionEditorModuleRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {AjianMotionPanel::kAssetSourceAlias, AjianMotionPanel::kChromeStyleAssetPath});

        Editor::EditorComponentTraits traits;
        traits.DisplayName = "Ajian Motion";
        traits.InspectorCategory = "Animation";
        traits.InspectorIconClass = "ajian-motion-inspector-icon";
        traits.InspectorTooltip =
            "Procedural human locomotion, gesture overlay, sparse pose reconstruction, and 51-joint export.";
        Editor::EditorComponentTraitsRegistry::Get().Register(
            ECS::GetComponentTypeId<Components::AjianMotion>(), std::move(traits));

        Editor::EditorPanelDescriptor panel;
        panel.PanelId = AjianMotionPanel::kPanelId;
        panel.Title = "Ajian Motion";
        panel.TabIconClass = AjianMotionPanel::kTabIconClass;
        panel.AssetSourceAlias = AjianMotionPanel::kAssetSourceAlias;
        panel.LayoutAssetPath = AjianMotionPanel::kLayoutAssetPath;
        panel.StyleAssetPath = AjianMotionPanel::kStyleAssetPath;
        panel.DefaultDockAnchorPanelId = "Inspector";
        panel.ShowOnTopToolbarByDefault = false;
        panel.Factory = &MakeAjianMotionPanel;
        Editor::EditorPanelRegistry::Get().RegisterPanel(std::move(panel));

        MenuSubscription = Editor::EditorMenuRegistry::Get().RegisterMenuItem({
            "Tools/Animation/Ajian Motion",
            0,
            [] { Editor::EditorPanelRegistry::Get().OpenPanel(AjianMotionPanel::kPanelId); },
        });

        Editor::EditorPluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

AjianMotionEditorModuleRegistrar s_AjianMotionEditorRegistrar;

} // namespace
} // namespace GameEngine::AjianMotion
