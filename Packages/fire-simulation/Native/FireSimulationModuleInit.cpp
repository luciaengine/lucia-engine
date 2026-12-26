#include "FireSimulationComponent.h"
#include "FireSimulationSceneSchema.h"

#include "ECS/Component/ComponentFactory.h"
#include "ECS/Component/ComponentRegistry.h"
#include "PluginAPI/EnginePlugin.h"

#include <type_traits>

namespace GameEngine::FireSimulation
{
namespace
{

class FireSimulationEnginePlugin final : public Plugins::IEnginePlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor descriptor{
            "fire-simulation",
            "Fire Simulation",
            "0.1.0",
            true
        };
        return descriptor;
    }

    void RegisterEngineComponents() override
    {
        ECS::ComponentRegistry::RegisterComponent<Components::FireSimulation>("FireSimulation");
        static_assert(std::is_trivially_copyable_v<Components::FireSimulation>,
                      "FireSimulation default-bytes creator requires a trivially copyable component");
        const Components::FireSimulation defaults{};
        ECS::ComponentFactory::RegisterDefaultBytes(
            ECS::GetComponentTypeId<Components::FireSimulation>(), &defaults, sizeof(defaults), /*addable=*/true);
    }

    void RegisterSceneSchemas() override
    {
        RegisterFireSimulationSceneSchemas();
    }
};

FireSimulationEnginePlugin& GetFireSimulationPlugin()
{
    static FireSimulationEnginePlugin plugin;
    return plugin;
}

struct FireSimulationModuleRegistrar
{
    FireSimulationModuleRegistrar()
    {
        Plugins::EnginePluginRegistry::Get().RegisterPlugin(GetFireSimulationPlugin());
    }
};

FireSimulationModuleRegistrar s_FireSimulationRegistrar;

} // namespace
} // namespace GameEngine::FireSimulation
