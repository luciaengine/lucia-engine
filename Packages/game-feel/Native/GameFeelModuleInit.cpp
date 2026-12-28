#include "ECS/Component/ComponentFactory.h"
#include "ECS/Component/ComponentRegistry.h"
#include "ECS/SystemScheduling.h"
#include "ECS/World.h"
#include "GameFeelComponent.h"
#include "GameFeelSceneSchema.h"
#include "GameFeelSystem.h"
#include "PluginAPI/EnginePlugin.h"
#include "Types/FlatMap.h"
#include "Types/ScopedSubscription.h"

#include <type_traits>

namespace GameEngine::GameFeel
{
namespace
{

void ReleaseOnRemove(const ECS::World& world, ECS::EntityHandle entity, Components::GameFeel& /*comp*/)
{
    GameFeelSystem::ReleaseEntity(world.GetWorldId(), entity.Bits());
}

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

    void RegisterWorldHooks(ECS::World& world) override
    {
        m_RemoveHooks.InsertOrAssign(
            world.GetWorldId(),
            world.SubscribeOnRemove<Components::GameFeel>(&ReleaseOnRemove));
    }

    void AddSystemsToSchedule(ECS::SystemScheduleBuilder& builder,
                              Plugins::EnginePluginContext& /*context*/) override
    {
        builder.Add<GameFeelSystem>(
            "GameFeelSystem",
            ECS::SystemPhase::Early,
            15,
            {});
    }

    void OnRuntimeShutdown() override
    {
        m_RemoveHooks.Clear();
        GameFeelSystem::ReleaseAll();
    }

private:
    FlatMap<std::uint64_t, ScopedSubscription> m_RemoveHooks;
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
