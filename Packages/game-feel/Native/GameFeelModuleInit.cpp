#include "PluginAPI/EnginePlugin.h"

namespace GameEngine::GameFeel
{
namespace
{

class GameFeelEnginePlugin final : public Plugins::IEnginePlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "game-feel",
            "Game Feel",
            "0.1.0",
            true};
        return kDescriptor;
    }
};

GameFeelEnginePlugin& GetPlugin()
{
    static GameFeelEnginePlugin plugin;
    return plugin;
}

struct GameFeelRuntimeRegistrar
{
    GameFeelRuntimeRegistrar()
    {
        Plugins::EnginePluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

GameFeelRuntimeRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::GameFeel
