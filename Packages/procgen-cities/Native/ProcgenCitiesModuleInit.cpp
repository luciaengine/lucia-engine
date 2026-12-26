#include "PluginAPI/EnginePlugin.h"

namespace GameEngine::ProcgenCities
{
namespace
{

class ProcgenCitiesEnginePlugin final : public Plugins::IEnginePlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "procgen-cities",
            "Procgen Cities",
            "0.1.0",
            true};
        return kDescriptor;
    }
};

ProcgenCitiesEnginePlugin& GetPlugin()
{
    static ProcgenCitiesEnginePlugin plugin;
    return plugin;
}

struct ProcgenCitiesRuntimeRegistrar
{
    ProcgenCitiesRuntimeRegistrar()
    {
        Plugins::EnginePluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

ProcgenCitiesRuntimeRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::ProcgenCities
