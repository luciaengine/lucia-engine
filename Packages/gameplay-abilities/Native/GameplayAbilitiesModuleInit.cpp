#include "ECS/Component/ComponentFactory.h"
#include "ECS/Component/ComponentRegistry.h"
#include "ECS/SystemScheduling.h"
#include "ECS/World.h"
#include "GameplayAbilitiesComponent.h"
#include "GameplayAbilitiesSceneSchema.h"
#include "GameplayAbilitiesSystem.h"
#include "PluginAPI/EnginePlugin.h"
#include "Types/FlatMap.h"
#include "Types/ScopedSubscription.h"

#include <type_traits>

namespace GameEngine::GameplayAbilities
{
namespace
{

void ReleaseOnRemove(const ECS::World& world,
                     ECS::EntityHandle entity,
                     Components::GameplayAbilities& /*comp*/)
{
    GameplayAbilitiesSystem::ReleaseEntity(world.GetWorldId(), entity.Bits());
}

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

    void RegisterWorldHooks(ECS::World& world) override
    {
        m_RemoveHooks.InsertOrAssign(
            world.GetWorldId(),
            world.SubscribeOnRemove<Components::GameplayAbilities>(&ReleaseOnRemove));
    }

    void AddSystemsToSchedule(ECS::SystemScheduleBuilder& builder,
                              Plugins::EnginePluginContext& /*context*/) override
    {
        builder.Add<GameplayAbilitiesSystem>(
            "GameplayAbilitiesSystem",
            ECS::SystemPhase::Early,
            16,
            {});
    }

    void OnRuntimeShutdown() override
    {
        m_RemoveHooks.Clear();
        GameplayAbilitiesSystem::ReleaseAll();
    }

private:
    FlatMap<std::uint64_t, ScopedSubscription> m_RemoveHooks;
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
