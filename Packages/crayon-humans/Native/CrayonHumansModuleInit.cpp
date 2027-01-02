#include "CrayonCharacterComponent.h"
#include "CrayonCharacterSceneSchema.h"
#include "CrayonCharacterSystem.h"

#include "ECS/Component/ComponentFactory.h"
#include "ECS/Component/ComponentRegistry.h"
#include "ECS/SystemScheduling.h"
#include "ECS/World.h"
#include "PluginAPI/EnginePlugin.h"
#include "Types/FlatMap.h"
#include "Types/ScopedSubscription.h"

#include <cstdint>
#include <type_traits>

namespace GameEngine::CrayonHumans
{
namespace
{

void ReleaseOnRemove(const ECS::World& world, ECS::EntityHandle entity, Components::CrayonCharacter& /*comp*/)
{
    CrayonCharacterSystem::ReleaseEntity(world.GetWorldId(), entity);
}

class CrayonHumansEnginePlugin final : public Plugins::IEnginePlugin
{
  public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor descriptor{
            "crayon-humans", "Crayon Humans", "0.2.0", true};
        return descriptor;
    }

    void RegisterEngineComponents() override
    {
        ECS::ComponentRegistry::RegisterComponent<Components::CrayonCharacter>("CrayonCharacter");
        static_assert(std::is_trivially_copyable_v<Components::CrayonCharacter>,
                      "CrayonCharacter default-bytes creator requires a trivially copyable component");
        const Components::CrayonCharacter defaults{};
        ECS::ComponentFactory::RegisterDefaultBytes(
            ECS::GetComponentTypeId<Components::CrayonCharacter>(), &defaults, sizeof(defaults), /*addable=*/true);
    }

    void RegisterSceneSchemas() override
    {
        RegisterCrayonHumansSceneSchemas();
    }

    void RegisterWorldHooks(ECS::World& world) override
    {
        m_RemoveHooks.InsertOrAssign(
            world.GetWorldId(),
            world.SubscribeOnRemove<Components::CrayonCharacter>(&ReleaseOnRemove));
    }

    void AddSystemsToSchedule(ECS::SystemScheduleBuilder& builder,
                              Plugins::EnginePluginContext& context) override
    {
        builder.Add<CrayonCharacterSystem>(
            "CrayonCharacterSystem",
            ECS::SystemPhase::Animation,
            6,
            {ECS::OptionalDependency("AnimationGraph"),
             ECS::OptionalDependency("Animation"),
             ECS::OptionalDependency("HumanoidRetarget")},
            context.RenderServices);
    }

    void OnRuntimeShutdown() override
    {
        m_RemoveHooks.Clear();
        CrayonCharacterSystem::ClearAll();
    }

  private:
    FlatMap<std::uint64_t, ScopedSubscription> m_RemoveHooks;
};

CrayonHumansEnginePlugin& GetPlugin()
{
    static CrayonHumansEnginePlugin plugin;
    return plugin;
}

struct CrayonHumansModuleRegistrar
{
    CrayonHumansModuleRegistrar()
    {
        Plugins::EnginePluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

CrayonHumansModuleRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::CrayonHumans
