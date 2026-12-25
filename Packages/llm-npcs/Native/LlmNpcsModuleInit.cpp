#include "PluginAPI/EnginePlugin.h"

namespace GameEngine::LlmNpcs
{
namespace
{

class LlmNpcsEnginePlugin final : public Plugins::IEnginePlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "llm-npcs",
            "LLM NPCs",
            "0.1.0",
            true};
        return kDescriptor;
    }
};

LlmNpcsEnginePlugin& GetPlugin()
{
    static LlmNpcsEnginePlugin plugin;
    return plugin;
}

struct LlmNpcsRuntimeRegistrar
{
    LlmNpcsRuntimeRegistrar()
    {
        Plugins::EnginePluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

LlmNpcsRuntimeRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::LlmNpcs
