#include "PluginAPI/EnginePlugin.h"

namespace GameEngine::FluidPhysics
{
namespace
{

class FluidPhysicsEnginePlugin final : public Plugins::IEnginePlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "fluid-physics",
            "Fluid & Granular Physics",
            "0.1.0",
            true};
        return kDescriptor;
    }
};

FluidPhysicsEnginePlugin& GetPlugin()
{
    static FluidPhysicsEnginePlugin s_Plugin;
    return s_Plugin;
}

struct FluidPhysicsModuleRegistrar
{
    FluidPhysicsModuleRegistrar()
    {
        Plugins::EnginePluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

FluidPhysicsModuleRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::FluidPhysics
