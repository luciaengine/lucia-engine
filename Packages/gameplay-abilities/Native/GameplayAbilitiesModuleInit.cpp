#include "ECS/Component/ComponentFactory.h"
#include "ECS/Component/ComponentRegistry.h"
#include "GameplayAbilitiesComponent.h"
#include "GameplayAbilitiesSceneSchema.h"
#include "PluginAPI/EnginePlugin.h"

#include <type_traits>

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

    void RegisterEngineComponents() override
    {
        ECS::ComponentRegistry::RegisterComponent<Components::GameplayAbilities>("GameplayAbilities");
        static_assert(std::is_trivially_copyable_v<Components::GameplayAbilities>,
                      "GameplayAbilities default-bytes creator requires a trivially copyable component");
        const Components::GameplayAbilities defaults{};
        ECS::ComponentFactory::RegisterDefaultBytes(
            ECS::GetComponentTypeId<Components::GameplayAbilities>(), &defaults, sizeof(defaults), /*addable=*/true);
    }

    void RegisterSceneSchemas() override
    {
        RegisterGameplayAbilitiesSceneSchemas();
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
