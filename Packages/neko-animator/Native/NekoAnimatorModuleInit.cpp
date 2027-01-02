#include "NekoAnimatorComponent.h"
#include "NekoAnimatorSceneSchema.h"
#include "NekoAnimatorSystem.h"

#include "ECS/Component/ComponentFactory.h"
#include "ECS/Component/ComponentRegistry.h"
#include "ECS/SystemScheduling.h"
#include "ECS/World.h"
#include "PluginAPI/EnginePlugin.h"
#include "Types/FlatMap.h"
#include "Types/ScopedSubscription.h"

#include <cstdint>
#include <type_traits>

namespace GameEngine::NekoAnimator
{
namespace
{

void ReleaseOnRemove(const ECS::World& world, ECS::EntityHandle entity, Components::NekoAnimator& /*comp*/)
{
    NekoAnimatorSystem::ReleaseEntity(world.GetWorldId(), entity);
}

class NekoAnimatorEnginePlugin final : public Plugins::IEnginePlugin
{
  public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor descriptor{
            "neko-animator", "Neko Animator", "0.3.0", true};
        return descriptor;
    }

    void RegisterEngineComponents() override
    {
        ECS::ComponentRegistry::RegisterComponent<Components::NekoAnimator>("NekoAnimator");
        static_assert(std::is_trivially_copyable_v<Components::NekoAnimator>,
                      "NekoAnimator default-bytes creator requires a trivially copyable component");
        const Components::NekoAnimator defaults{};
        ECS::ComponentFactory::RegisterDefaultBytes(
            ECS::GetComponentTypeId<Components::NekoAnimator>(), &defaults, sizeof(defaults), /*addable=*/true);

        ECS::ComponentRegistry::RegisterComponent<Components::NekoAnimatorRuntimeBridge>("NekoAnimatorRuntimeBridge");
        static_assert(std::is_trivially_copyable_v<Components::NekoAnimatorRuntimeBridge>,
                      "NekoAnimatorRuntimeBridge requires a trivially copyable component");
        const Components::NekoAnimatorRuntimeBridge bridgeDefaults{};
        ECS::ComponentFactory::RegisterDefaultBytes(
            ECS::GetComponentTypeId<Components::NekoAnimatorRuntimeBridge>(),
            &bridgeDefaults, sizeof(bridgeDefaults), /*addable=*/false);
    }

    void RegisterSceneSchemas() override
    {
        RegisterNekoAnimatorSceneSchemas();
    }

    void RegisterWorldHooks(ECS::World& world) override
    {
        m_RemoveHooks.InsertOrAssign(
            world.GetWorldId(),
            world.SubscribeOnRemove<Components::NekoAnimator>(&ReleaseOnRemove));
    }

    void AddSystemsToSchedule(ECS::SystemScheduleBuilder& builder,
                              Plugins::EnginePluginContext& context) override
    {
        builder.Add<NekoAnimatorSystem>(
            "NekoAnimatorSystem",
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
        NekoAnimatorSystem::ClearAll();
    }

  private:
    FlatMap<std::uint64_t, ScopedSubscription> m_RemoveHooks;
};

NekoAnimatorEnginePlugin& GetPlugin()
{
    static NekoAnimatorEnginePlugin plugin;
    return plugin;
}

struct NekoAnimatorModuleRegistrar
{
    NekoAnimatorModuleRegistrar()
    {
        Plugins::EnginePluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

NekoAnimatorModuleRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::NekoAnimator
