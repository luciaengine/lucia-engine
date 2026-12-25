#include "PluginAPI/EnginePlugin.h"

namespace GameEngine::StylizedRendering
{
namespace
{

class StylizedRenderingEnginePlugin final : public Plugins::IEnginePlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "stylized-rendering",
            "Stylized Rendering",
            "0.1.0",
            true};
        return kDescriptor;
    }
};

StylizedRenderingEnginePlugin& GetPlugin()
{
    static StylizedRenderingEnginePlugin plugin;
    return plugin;
}

struct StylizedRenderingRuntimeRegistrar
{
    StylizedRenderingRuntimeRegistrar()
    {
        Plugins::EnginePluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

StylizedRenderingRuntimeRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::StylizedRendering
