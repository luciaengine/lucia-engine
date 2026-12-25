#include "PluginAPI/EnginePlugin.h"

namespace GameEngine::GameplayAbilities
{
namespace
{

class GameplayAbilitiesEnginePlugin final : public Plugins::IEnginePlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "gameplay-abilities",
            "Gameplay Abilities",
            "0.1.0",
            true};
        return kDescriptor;
    }
};

GameplayAbilitiesEnginePlugin& GetPlugin()
{
    static GameplayAbilitiesEnginePlugin plugin;
    return plugin;
}

struct GameplayAbilitiesRuntimeRegistrar
{
    GameplayAbilitiesRuntimeRegistrar()
    {
        Plugins::EnginePluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

GameplayAbilitiesRuntimeRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::GameplayAbilities
