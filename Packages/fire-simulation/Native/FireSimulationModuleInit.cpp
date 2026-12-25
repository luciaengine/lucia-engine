#include "PluginAPI/EnginePlugin.h"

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
