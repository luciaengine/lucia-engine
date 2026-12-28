#include "FireSimulationComponent.h"
#include "FireSimulationSceneSchema.h"
#include "FireSimulationSystem.h"

#include "ECS/Component/ComponentFactory.h"
#include "ECS/Component/ComponentRegistry.h"
#include "ECS/SystemScheduling.h"
#include "ECS/World.h"
#include "Engine/Rendering/ExternalProceduralProviders.h"
#include "Engine/Rendering/ProceduralMeshInstanceService.h"
#include "PluginAPI/EnginePlugin.h"
#include "Types/FlatMap.h"
#include "Types/ScopedSubscription.h"

#include <type_traits>

namespace GameEngine::FireSimulation
{
namespace
{

Engine::Renderer::RenderServices* g_RenderServices = nullptr;

void ReleaseOnRemove(const ECS::World& world, ECS::EntityHandle entity, Components::FireSimulation& /*comp*/)
{
    Engine::Renderer::ProceduralMeshInstanceService::Get().ReleaseEntity(
        kProceduralProviderId, world.GetWorldId(), entity, g_RenderServices);
    FireSimulationSystem::ReleaseActiveFireStats(world.GetWorldId(), entity);
}

class FireSimulationEnginePlugin final : public Plugins::IEnginePlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor descriptor{
            "fire-simulation",
            "Fire Simulation",
            "0.1.0",
            true
        };
        return descriptor;
    }

    void RegisterEngineComponents() override
    {
        ECS::ComponentRegistry::RegisterComponent<Components::FireSimulation>("FireSimulation");
        static_assert(std::is_trivially_copyable_v<Components::FireSimulation>,
                      "FireSimulation default-bytes creator requires a trivially copyable component");
        const Components::FireSimulation defaults{};
        ECS::ComponentFactory::RegisterDefaultBytes(
            ECS::GetComponentTypeId<Components::FireSimulation>(), &defaults, sizeof(defaults), /*addable=*/true);
    }

    void RegisterSceneSchemas() override
    {
        RegisterFireSimulationSceneSchemas();
    }

    void RegisterWorldHooks(ECS::World& world) override
    {
        m_RemoveHooks.InsertOrAssign(
            world.GetWorldId(),
            world.SubscribeOnRemove<Components::FireSimulation>(&ReleaseOnRemove));
    }

    void AddSystemsToSchedule(ECS::SystemScheduleBuilder& builder,
                              Plugins::EnginePluginContext& context) override
    {
        builder.Add<FireSimulationSystem>(
            "FireSimulationExtraction",
            ECS::SystemPhase::Extraction,
            3,
            {"TransformHierarchy", ECS::OptionalDependency("TransformHierarchyLate"), "Camera"},
            context.RenderServices);
    }

    void OnRuntimeInitialized(Plugins::EnginePluginContext& context) override
    {
        g_RenderServices = context.RenderServices;
        Engine::Renderer::RegisterExternalCpuMeshProvider(
            kProceduralProviderId,
            [](ECS::World& world,
               ECS::EntityHandle entity,
               Engine::Renderer::ExternalProceduralMeshInfo& outInfo) -> bool {
                return Engine::Renderer::ProceduralMeshInstanceService::Get().ResolveExternalMesh(
                    kProceduralProviderId, world, entity, outInfo);
            });
        Engine::Renderer::RegisterExternalSurfaceBlendInstanceProvider(
            kProceduralProviderId,
            [](ECS::World& world,
               std::vector<Engine::Renderer::ExternalSurfaceBlendInstance>& outInstances) {
                Engine::Renderer::ProceduralMeshInstanceService::Get().CollectSurfaceBlendInstances(
                    kProceduralProviderId, world, outInstances);
            });
    }

    void OnRuntimeShutdown() override
    {
        Engine::Renderer::UnregisterExternalCpuMeshProvider(kProceduralProviderId);
        Engine::Renderer::UnregisterExternalSurfaceBlendInstanceProvider(kProceduralProviderId);
        m_RemoveHooks.Clear();
        Engine::Renderer::ProceduralMeshInstanceService::Get().ReleaseProvider(
            kProceduralProviderId, g_RenderServices);
        FireSimulationSystem::ClearActiveFireStats();
        g_RenderServices = nullptr;
    }

private:
    FlatMap<std::uint64_t, ScopedSubscription> m_RemoveHooks;
};

FireSimulationEnginePlugin& GetFireSimulationPlugin()
{
    static FireSimulationEnginePlugin plugin;
    return plugin;
}

struct FireSimulationModuleRegistrar
{
    FireSimulationModuleRegistrar()
    {
        Plugins::EnginePluginRegistry::Get().RegisterPlugin(GetFireSimulationPlugin());
    }
};

FireSimulationModuleRegistrar s_FireSimulationRegistrar;

} // namespace
} // namespace GameEngine::FireSimulation
