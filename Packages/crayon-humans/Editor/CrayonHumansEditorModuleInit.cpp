#include "CrayonCharacterComponent.h"
#include "CrayonHumansInspector.h"
#include "CrayonHumansPanel.h"

#include "ECS/ECS.h"
#include "Editor/Entities/EditorComponentTraits.h"
#include "Editor/Registries/EditorMenuRegistry.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Editor/Registries/EditorPluginRegistry.h"
#include "InspectorRegistry.h"
#include "PluginAPI/EnginePlugin.h"
#include "Types/ScopedSubscription.h"

#include <memory>

namespace GameEngine::CrayonHumans
{
namespace
{

std::unique_ptr<UIElement> MakeCrayonHumansPanel()
{
    return std::make_unique<CrayonHumansPanel>();
}

class CrayonHumansEditorPlugin final : public Editor::IEditorPlugin
{
  public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor descriptor{
            "com.lucia.crayon-humans.editor",
            "Crayon Humans Editor",
            "0.2.0",
            true,
        };
        return descriptor;
    }

    void RegisterInspectors() override
    {
        InspectorRegistry::Get().RegisterComponentInspector<Components::CrayonCharacter>(
            [](const InspectorContext& ctx) { BuildCrayonHumansInspector(ctx); });
    }
};

CrayonHumansEditorPlugin& GetPlugin()
{
    static CrayonHumansEditorPlugin plugin;
    return plugin;
}

struct CrayonHumansEditorModuleRegistrar
{
    ScopedSubscription MenuSubscription;

    CrayonHumansEditorModuleRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {CrayonHumansPanel::kAssetSourceAlias, CrayonHumansPanel::kChromeStyleAssetPath});

        Editor::EditorComponentTraits traits;
        traits.DisplayName = "Crayon Character";
        traits.InspectorCategory = "Animation";
        traits.InspectorIconClass = "crayon-humans-inspector-icon";
        traits.InspectorTooltip =
            "Stylized character proportions, A/T rest-pose normalization, shading/cloth presets, and CC BY 4.0 attribution.";
        Editor::EditorComponentTraitsRegistry::Get().Register(
            ECS::GetComponentTypeId<Components::CrayonCharacter>(), std::move(traits));

        Editor::EditorPanelDescriptor panel;
        panel.PanelId = CrayonHumansPanel::kPanelId;
        panel.Title = "Crayon Humans";
        panel.TabIconClass = CrayonHumansPanel::kTabIconClass;
        panel.AssetSourceAlias = CrayonHumansPanel::kAssetSourceAlias;
        panel.LayoutAssetPath = CrayonHumansPanel::kLayoutAssetPath;
        panel.StyleAssetPath = CrayonHumansPanel::kStyleAssetPath;
        panel.DefaultDockAnchorPanelId = "Inspector";
        panel.ShowOnTopToolbarByDefault = false;
        panel.Factory = &MakeCrayonHumansPanel;
        Editor::EditorPanelRegistry::Get().RegisterPanel(std::move(panel));

        MenuSubscription = Editor::EditorMenuRegistry::Get().RegisterMenuItem({
            "Tools/Animation/Crayon Humans",
            0,
            [] { Editor::EditorPanelRegistry::Get().OpenPanel(CrayonHumansPanel::kPanelId); },
        });

        Editor::EditorPluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

CrayonHumansEditorModuleRegistrar s_CrayonHumansEditorRegistrar;

} // namespace
} // namespace GameEngine::CrayonHumans
