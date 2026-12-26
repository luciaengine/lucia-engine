#include "ECS/Component/ComponentFactory.h"
#include "ECS/Component/ComponentRegistry.h"
#include "GameFeelComponent.h"
#include "GameFeelSceneSchema.h"
#include "PluginAPI/EnginePlugin.h"

#include <type_traits>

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

    void RegisterEngineComponents() override
    {
        ECS::ComponentRegistry::RegisterComponent<Components::GameFeel>("GameFeel");
        static_assert(std::is_trivially_copyable_v<Components::GameFeel>,
                      "GameFeel default-bytes creator requires a trivially copyable component");
        const Components::GameFeel defaults{};
        ECS::ComponentFactory::RegisterDefaultBytes(
            ECS::GetComponentTypeId<Components::GameFeel>(), &defaults, sizeof(defaults), /*addable=*/true);
    }

    void RegisterSceneSchemas() override
    {
        RegisterGameFeelSceneSchemas();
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
