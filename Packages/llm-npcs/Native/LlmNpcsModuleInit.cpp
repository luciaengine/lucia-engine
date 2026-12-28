#include "ECS/Component/ComponentFactory.h"
#include "ECS/Component/ComponentRegistry.h"
#include "ECS/SystemScheduling.h"
#include "ECS/World.h"
#include "LlmNpcComponent.h"
#include "LlmNpcSceneSchema.h"
#include "LlmNpcSystem.h"
#include "PluginAPI/EnginePlugin.h"
#include "Types/FlatMap.h"
#include "Types/ScopedSubscription.h"

#include <type_traits>

namespace GameEngine::LlmNpcs
{
namespace
{

void ReleaseOnRemove(const ECS::World& world, ECS::EntityHandle entity, Components::LlmNpc& /*comp*/)
{
    LlmNpcSystem::ReleaseEntity(world.GetWorldId(), entity.Bits());
}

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

    void RegisterEngineComponents() override
    {
        ECS::ComponentRegistry::RegisterComponent<Components::LlmNpc>("LlmNpc");
        static_assert(std::is_trivially_copyable_v<Components::LlmNpc>,
                      "LlmNpc default-bytes creator requires a trivially copyable component");
        const Components::LlmNpc defaults{};
        ECS::ComponentFactory::RegisterDefaultBytes(
            ECS::GetComponentTypeId<Components::LlmNpc>(), &defaults, sizeof(defaults), /*addable=*/true);
    }

    void RegisterSceneSchemas() override
    {
        RegisterLlmNpcSceneSchemas();
    }

    void RegisterWorldHooks(ECS::World& world) override
    {
        m_RemoveHooks.InsertOrAssign(
            world.GetWorldId(),
            world.SubscribeOnRemove<Components::LlmNpc>(&ReleaseOnRemove));
    }

    void AddSystemsToSchedule(ECS::SystemScheduleBuilder& builder,
                              Plugins::EnginePluginContext& /*context*/) override
    {
        builder.Add<LlmNpcSystem>(
            "LlmNpcSystem",
            ECS::SystemPhase::Early,
            18,
            {});
    }

    void OnRuntimeShutdown() override
    {
        m_RemoveHooks.Clear();
        LlmNpcSystem::ReleaseAll();
    }

private:
    FlatMap<std::uint64_t, ScopedSubscription> m_RemoveHooks;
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
