#include "PluginAPI/EnginePlugin.h"

namespace GameEngine::HydrologyRivers
{
namespace
{

class HydrologyRiversEnginePlugin final : public Plugins::IEnginePlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "hydrology-rivers",
            "Hydrology & Rivers",
            "0.1.0",
            true};
        return kDescriptor;
    }
};

HydrologyRiversEnginePlugin& GetPlugin()
{
    static HydrologyRiversEnginePlugin plugin;
    return plugin;
}

struct HydrologyRiversRuntimeRegistrar
{
    HydrologyRiversRuntimeRegistrar()
    {
        Plugins::EnginePluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

HydrologyRiversRuntimeRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::HydrologyRivers
