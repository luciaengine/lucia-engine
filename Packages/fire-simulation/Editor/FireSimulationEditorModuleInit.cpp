#include "FireSimulationComponent.h"
#include "FireSimulationInspector.h"

#include "ECS/ECS.h"
#include "Editor/Entities/EditorComponentTraits.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Editor/Registries/EditorPluginRegistry.h"
#include "InspectorRegistry.h"
#include "PluginAPI/EnginePlugin.h"

namespace GameEngine::FireSimulationEditor
{
namespace
{

constexpr const char* kAssetAlias = "fire-simulation";
constexpr const char* kChromeStyleAssetPath = "UI/FireSimulationChrome.css";

class FireSimulationEditorPlugin final : public Editor::IEditorPlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor descriptor{
            "com.lucia.fire-simulation.editor",
            "Fire Simulation Editor",
            "0.1.0",
            true
        };
        return descriptor;
    }

    void RegisterInspectors() override
    {
        InspectorRegistry::Get().RegisterComponentInspector<Components::FireSimulation>(
            [](const InspectorContext& ctx) { BuildFireSimulationInspector(ctx); });
    }
};

FireSimulationEditorPlugin& GetPlugin()
{
    static FireSimulationEditorPlugin plugin;
    return plugin;
}

struct FireSimulationEditorModuleRegistrar
{
    FireSimulationEditorModuleRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {kAssetAlias, kChromeStyleAssetPath});

        Editor::EditorComponentTraits traits;
        traits.DisplayName = "Fire Simulation";
        traits.InspectorCategory = "Rendering";
        traits.InspectorIconClass = "fire-simulation-inspector-icon";
        traits.InspectorTooltip =
            "60 Hz double-buffered cellular fire spread and volumetric blackbody flame rendering.";
        Editor::EditorComponentTraitsRegistry::Get().Register(
            ECS::GetComponentTypeId<Components::FireSimulation>(), std::move(traits));

        Editor::EditorPluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

FireSimulationEditorModuleRegistrar s_FireSimulationEditorRegistrar;

} // namespace
} // namespace GameEngine::FireSimulationEditor
