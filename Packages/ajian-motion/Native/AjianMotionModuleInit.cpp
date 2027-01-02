#include "AjianMotionComponent.h"
#include "AjianMotionSceneSchema.h"
#include "AjianMotionSystem.h"

#include "ECS/Component/ComponentFactory.h"
#include "ECS/Component/ComponentRegistry.h"
#include "ECS/SystemScheduling.h"
#include "ECS/World.h"
#include "PluginAPI/EnginePlugin.h"
#include "Types/FlatMap.h"
#include "Types/ScopedSubscription.h"

#include <cstdint>
#include <type_traits>

namespace GameEngine::AjianMotion
{
namespace
{

void ReleaseOnRemove(const ECS::World& world, ECS::EntityHandle entity, Components::AjianMotion& /*comp*/)
{
    AjianMotionSystem::ReleaseEntity(world.GetWorldId(), entity);
}

class AjianMotionEnginePlugin final : public Plugins::IEnginePlugin
{
  public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor descriptor{
            "ajian-motion", "Ajian Motion", "0.2.0", true};
        return descriptor;
    }

    void RegisterEngineComponents() override
    {
        ECS::ComponentRegistry::RegisterComponent<Components::AjianMotion>("AjianMotion");
        static_assert(std::is_trivially_copyable_v<Components::AjianMotion>,
                      "AjianMotion default-bytes creator requires a trivially copyable component");
        const Components::AjianMotion defaults{};
        ECS::ComponentFactory::RegisterDefaultBytes(
            ECS::GetComponentTypeId<Components::AjianMotion>(), &defaults, sizeof(defaults), /*addable=*/true);
    }

    void RegisterSceneSchemas() override
    {
        RegisterAjianMotionSceneSchemas();
    }

    void RegisterWorldHooks(ECS::World& world) override
    {
        m_RemoveHooks.InsertOrAssign(
            world.GetWorldId(),
            world.SubscribeOnRemove<Components::AjianMotion>(&ReleaseOnRemove));
    }

    void AddSystemsToSchedule(ECS::SystemScheduleBuilder& builder,
                              Plugins::EnginePluginContext& context) override
    {
        builder.Add<AjianMotionSystem>(
            "AjianMotionSystem",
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
        AjianMotionSystem::ClearAll();
    }

  private:
    FlatMap<std::uint64_t, ScopedSubscription> m_RemoveHooks;
};

AjianMotionEnginePlugin& GetPlugin()
{
    static AjianMotionEnginePlugin plugin;
    return plugin;
}

struct AjianMotionModuleRegistrar
{
    AjianMotionModuleRegistrar()
    {
        Plugins::EnginePluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

AjianMotionModuleRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::AjianMotion
