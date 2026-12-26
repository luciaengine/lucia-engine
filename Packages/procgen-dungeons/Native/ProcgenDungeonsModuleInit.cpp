#include "PluginAPI/EnginePlugin.h"

namespace GameEngine::ProcgenDungeons
{
namespace
{

class ProcgenDungeonsEnginePlugin final : public Plugins::IEnginePlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "procgen-dungeons",
            "Procgen Dungeons",
            "0.1.0",
            true};
        return kDescriptor;
    }
};

ProcgenDungeonsEnginePlugin& GetPlugin()
{
    static ProcgenDungeonsEnginePlugin plugin;
    return plugin;
}

struct ProcgenDungeonsRuntimeRegistrar
{
    ProcgenDungeonsRuntimeRegistrar()
    {
        Plugins::EnginePluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

ProcgenDungeonsRuntimeRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::ProcgenDungeons
