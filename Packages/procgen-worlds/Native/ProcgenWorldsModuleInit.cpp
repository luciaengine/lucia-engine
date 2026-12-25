#include "PluginAPI/EnginePlugin.h"

namespace GameEngine::ProcgenWorlds
{
namespace
{

class ProcgenWorldsEnginePlugin final : public Plugins::IEnginePlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "procgen-worlds",
            "Procgen Worlds",
            "0.1.0",
            true};
        return kDescriptor;
    }
};

ProcgenWorldsEnginePlugin& GetPlugin()
{
    static ProcgenWorldsEnginePlugin plugin;
    return plugin;
}

struct ProcgenWorldsRuntimeRegistrar
{
    ProcgenWorldsRuntimeRegistrar()
    {
        Plugins::EnginePluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

ProcgenWorldsRuntimeRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::ProcgenWorlds
