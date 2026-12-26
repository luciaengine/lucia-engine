#include "ECS/Component/ComponentRegistry.h"
#include "Editor/Entities/EditorComponentTraits.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Editor/Registries/EditorPluginRegistry.h"
#include "FluidPhysicsComponent.h"
#include "FluidPhysicsInspector.h"
#include "InspectorRegistry.h"
#include "PluginAPI/EnginePlugin.h"

namespace GameEngine::FluidPhysics
{
namespace
{

constexpr const char* kAssetSourceAlias = "fluid-physics";
constexpr const char* kChromeStyleAssetPath = "UI/FluidPhysicsPanelChrome.css";

class FluidPhysicsEditorPlugin final : public Editor::IEditorPlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "com.lucia.fluid-physics.editor",
            "Fluid Physics Editor",
            "0.1.0",
            true};
        return kDescriptor;
    }

    void RegisterInspectors() override
    {
        InspectorRegistry::Get().RegisterComponentInspector<Components::FluidPhysics>(
            [](const InspectorContext& ctx) { BuildFluidPhysicsInspector(ctx); });
    }
};

FluidPhysicsEditorPlugin& GetPlugin()
{
    static FluidPhysicsEditorPlugin s_Plugin;
    return s_Plugin;
}

struct FluidPhysicsEditorModuleRegistrar
{
    FluidPhysicsEditorModuleRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {kAssetSourceAlias, kChromeStyleAssetPath});

        Editor::EditorComponentTraits traits;
        traits.DisplayName = "Fluid Physics";
        traits.InspectorCategory = "Physics";
        traits.InspectorIconClass = "fluid-physics-inspector-icon";
        traits.InspectorTooltip = "SPH liquid, FLIP/PIC grid, granular soil deposition, and stiff rod solver settings.";
        Editor::EditorComponentTraitsRegistry::Get().Register(
            ECS::GetComponentTypeId<Components::FluidPhysics>(), std::move(traits));

        Editor::EditorPluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

FluidPhysicsEditorModuleRegistrar s_FluidPhysicsEditorModuleRegistrar;

} // namespace
} // namespace GameEngine::FluidPhysics
