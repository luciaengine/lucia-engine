#include "IntertidalComponent.h"
#include "IntertidalInspector.h"

#include "Editor/Entities/EditorComponentTraits.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Editor/Registries/EditorPluginRegistry.h"
#include "InspectorRegistry.h"
#include "PluginAPI/EnginePlugin.h"

namespace GameEngine::IntertidalEditor
{
namespace
{

class IntertidalEditorPlugin final : public Editor::IEditorPlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "com.lucia.intertidal.editor",
            "Intertidal Water Editor",
            "0.2.0",
            true};
        return kDescriptor;
    }

    void RegisterInspectors() override
    {
        InspectorRegistry::Get().RegisterComponentInspector<Components::IntertidalWater>(
            [](const InspectorContext& ctx) { BuildIntertidalInspector(ctx); });
    }
};

IntertidalEditorPlugin& GetPlugin()
{
    static IntertidalEditorPlugin plugin;
    return plugin;
}

struct IntertidalEditorRegistrar
{
    IntertidalEditorRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {"intertidal", "UI/IntertidalChrome.css"});

        Editor::EditorComponentTraits traits;
        traits.DisplayName = "Intertidal Water";
        traits.InspectorCategory = "Environment";
        traits.InspectorIconClass = "intertidal-inspector-icon";
        traits.HierarchyRowClass = "hierarchy-entity-intertidal";
        traits.InspectorTooltip =
            "Standalone WebGPU breaking-wave simulation with scene-intersection SDF baking, foam, bubbles, and spray.";
        Editor::EditorComponentTraitsRegistry::Get().Register(
            ECS::GetComponentTypeId<Components::IntertidalWater>(),
            std::move(traits));

        Editor::EditorPluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

IntertidalEditorRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::IntertidalEditor
