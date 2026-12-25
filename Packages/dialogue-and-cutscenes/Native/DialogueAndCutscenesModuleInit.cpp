#include "PluginAPI/EnginePlugin.h"

namespace GameEngine::DialogueAndCutscenes
{
namespace
{

class DialogueAndCutscenesEnginePlugin final : public Plugins::IEnginePlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "dialogue-and-cutscenes",
            "Dialogue & Cutscenes",
            "0.1.0",
            true};
        return kDescriptor;
    }
};

DialogueAndCutscenesEnginePlugin& GetPlugin()
{
    static DialogueAndCutscenesEnginePlugin plugin;
    return plugin;
}

struct DialogueAndCutscenesRuntimeRegistrar
{
    DialogueAndCutscenesRuntimeRegistrar()
    {
        Plugins::EnginePluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

DialogueAndCutscenesRuntimeRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::DialogueAndCutscenes
