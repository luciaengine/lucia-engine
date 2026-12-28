#include "ActiveRagdollComponent.h"
#include "ActiveRagdollSceneSchema.h"
#include "ActiveRagdollSystem.h"

#include "ECS/Component/ComponentFactory.h"
#include "ECS/Component/ComponentRegistry.h"
#include "ECS/SystemScheduling.h"
#include "ECS/World.h"
#include "PluginAPI/EnginePlugin.h"
#include "Types/FlatMap.h"
#include "Types/ScopedSubscription.h"

#include <cstdint>
#include <type_traits>

namespace GameEngine::ActiveRagdoll
{
namespace
{

void ReleaseOnRemove(const ECS::World& world, ECS::EntityHandle entity, Components::ActiveRagdoll& /*comp*/)
{
    ActiveRagdollSystem::ReleaseEntity(world.GetWorldId(), entity);
}

class ActiveRagdollEnginePlugin final : public Plugins::IEnginePlugin
{
  public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor descriptor{
            "active-ragdoll", "Active Ragdoll", "0.1.0", true};
        return descriptor;
    }

    void RegisterEngineComponents() override
    {
        ECS::ComponentRegistry::RegisterComponent<Components::ActiveRagdoll>("ActiveRagdoll");
        static_assert(std::is_trivially_copyable_v<Components::ActiveRagdoll>,
                      "ActiveRagdoll default-bytes creator requires a trivially copyable component");
        const Components::ActiveRagdoll defaults{};
        ECS::ComponentFactory::RegisterDefaultBytes(
            ECS::GetComponentTypeId<Components::ActiveRagdoll>(), &defaults, sizeof(defaults), /*addable=*/true);
    }

    void RegisterSceneSchemas() override
    {
        RegisterActiveRagdollSceneSchemas();
    }

    void RegisterWorldHooks(ECS::World& world) override
    {
        m_RemoveHooks.InsertOrAssign(
            world.GetWorldId(),
            world.SubscribeOnRemove<Components::ActiveRagdoll>(&ReleaseOnRemove));
    }

    void AddSystemsToSchedule(ECS::SystemScheduleBuilder& builder,
                              Plugins::EnginePluginContext& /*context*/) override
    {
        // Note: ECS::SystemPhase has no Simulation enumerator; Extraction order 5
        // places ActiveRagdoll after TransformHierarchy + optional PhysicsInit and
        // ahead of PhysicsStep (order 6) so stabilizing forces apply to the step.
        builder.Add<ActiveRagdollSystem>(
            "ActiveRagdollSimulation",
            ECS::SystemPhase::Extraction,
            5,
            {"TransformHierarchy", ECS::OptionalDependency("PhysicsInit")});
    }

    void OnRuntimeShutdown() override
    {
        m_RemoveHooks.Clear();
        ActiveRagdollSystem::ClearAll();
    }

  private:
    FlatMap<std::uint64_t, ScopedSubscription> m_RemoveHooks;
};

ActiveRagdollEnginePlugin& GetPlugin()
{
    static ActiveRagdollEnginePlugin plugin;
    return plugin;
}

struct ActiveRagdollModuleRegistrar
{
    ActiveRagdollModuleRegistrar()
    {
        Plugins::EnginePluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

ActiveRagdollModuleRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::ActiveRagdoll
