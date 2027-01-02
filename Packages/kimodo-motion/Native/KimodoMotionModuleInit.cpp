#include "KimodoMotionComponent.h"
#include "KimodoMotionSceneSchema.h"
#include "KimodoMotionSystem.h"

#include "ECS/Component/ComponentFactory.h"
#include "ECS/Component/ComponentRegistry.h"
#include "ECS/SystemScheduling.h"
#include "ECS/World.h"
#include "PluginAPI/EnginePlugin.h"
#include "Types/FlatMap.h"
#include "Types/ScopedSubscription.h"

#include <cstdint>
#include <type_traits>

namespace GameEngine::KimodoMotion
{
namespace
{

void ReleaseOnRemove(const ECS::World& world, ECS::EntityHandle entity, Components::KimodoMotion& /*comp*/)
{
    KimodoMotionSystem::ReleaseEntity(world.GetWorldId(), entity);
}

class KimodoMotionEnginePlugin final : public Plugins::IEnginePlugin
{
  public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor descriptor{
            "kimodo-motion", "Kimodo Motion", "0.1.0", true};
        return descriptor;
    }

    void RegisterEngineComponents() override
    {
        ECS::ComponentRegistry::RegisterComponent<Components::KimodoMotion>("KimodoMotion");
        static_assert(std::is_trivially_copyable_v<Components::KimodoMotion>,
                      "KimodoMotion default-bytes creator requires a trivially copyable component");
        const Components::KimodoMotion defaults{};
        ECS::ComponentFactory::RegisterDefaultBytes(
            ECS::GetComponentTypeId<Components::KimodoMotion>(), &defaults, sizeof(defaults), /*addable=*/true);
    }

    void RegisterSceneSchemas() override
    {
        RegisterKimodoMotionSceneSchemas();
    }

    void RegisterWorldHooks(ECS::World& world) override
    {
        m_RemoveHooks.InsertOrAssign(
            world.GetWorldId(),
            world.SubscribeOnRemove<Components::KimodoMotion>(&ReleaseOnRemove));
    }

    void AddSystemsToSchedule(ECS::SystemScheduleBuilder& builder,
                              Plugins::EnginePluginContext& /*context*/) override
    {
        builder.Add<KimodoMotionSystem>(
            "KimodoMotionSynthesis",
            ECS::SystemPhase::Animation,
            5,
            {ECS::OptionalDependency("AnimationGraph"),
             ECS::OptionalDependency("Animation"),
             ECS::OptionalDependency("HumanoidRetarget")});
    }

    void OnRuntimeShutdown() override
    {
        m_RemoveHooks.Clear();
        KimodoMotionSystem::ClearAll();
    }

  private:
    FlatMap<std::uint64_t, ScopedSubscription> m_RemoveHooks;
};

KimodoMotionEnginePlugin& GetPlugin()
{
    static KimodoMotionEnginePlugin plugin;
    return plugin;
}

struct KimodoMotionModuleRegistrar
{
    KimodoMotionModuleRegistrar()
    {
        Plugins::EnginePluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

KimodoMotionModuleRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::KimodoMotion
