#include "PluginAPI/EnginePlugin.h"

namespace GameEngine::BotanicalGrowth
{
namespace
{

class BotanicalGrowthEnginePlugin final : public Plugins::IEnginePlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "botanical-growth",
            "Botanical Growth",
            "0.1.0",
            true};
        return kDescriptor;
    }
};

BotanicalGrowthEnginePlugin& GetPlugin()
{
    static BotanicalGrowthEnginePlugin plugin;
    return plugin;
}

struct BotanicalGrowthRuntimeRegistrar
{
    BotanicalGrowthRuntimeRegistrar()
    {
        Plugins::EnginePluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

BotanicalGrowthRuntimeRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::BotanicalGrowth
