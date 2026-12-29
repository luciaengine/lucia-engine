#include "PluginAPI/EnginePlugin.h"

namespace GameEngine::Afntc
{
namespace
{

class AfntcEnginePlugin final : public Plugins::IEnginePlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "afntc",
            "AF-NTC Neural Texture Compression",
            "0.1.0",
            true};
        return kDescriptor;
    }
};

AfntcEnginePlugin& GetPlugin()
{
    static AfntcEnginePlugin plugin;
    return plugin;
}

struct AfntcRuntimeRegistrar
{
    AfntcRuntimeRegistrar()
    {
        Plugins::EnginePluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

AfntcRuntimeRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::Afntc
