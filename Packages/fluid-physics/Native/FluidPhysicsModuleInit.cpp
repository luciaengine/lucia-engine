#include "ECS/Component/ComponentFactory.h"
#include "ECS/Component/ComponentRegistry.h"
#include "ECS/SystemScheduling.h"
#include "ECS/World.h"
#include "Engine/Rendering/ExternalProceduralProviders.h"
#include "Engine/Rendering/ProceduralMeshInstanceService.h"
#include "FluidPhysicsComponent.h"
#include "FluidPhysicsSceneSchema.h"
#include "FluidPhysicsSystem.h"
#include "PluginAPI/EnginePlugin.h"
#include "Types/FlatMap.h"
#include "Types/ScopedSubscription.h"

#include <cstdint>
#include <type_traits>
#include <vector>

namespace GameEngine::FluidPhysics
{
namespace
{

Engine::Renderer::RenderServices* g_RenderServices = nullptr;

void ReleaseOnRemove(const ECS::World& world, ECS::EntityHandle entity, Components::FluidPhysics& /*comp*/)
{
    FluidPhysicsSystem::ReleaseEntity(world.GetWorldId(), entity);
    Engine::Renderer::ProceduralMeshInstanceService::Get().ReleaseEntity(
        kProceduralProviderId, world.GetWorldId(), entity, g_RenderServices);
}

class FluidPhysicsEnginePlugin final : public Plugins::IEnginePlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "fluid-physics",
            "Fluid & Granular Physics",
            "0.1.0",
            true};
        return kDescriptor;
    }

    void RegisterEngineComponents() override
    {
        ECS::ComponentRegistry::RegisterComponent<Components::FluidPhysics>("FluidPhysics");
        static_assert(std::is_trivially_copyable_v<Components::FluidPhysics>,
                      "FluidPhysics default-bytes creator requires a trivially copyable component");
        const Components::FluidPhysics defaults{};
        ECS::ComponentFactory::RegisterDefaultBytes(
            ECS::GetComponentTypeId<Components::FluidPhysics>(), &defaults, sizeof(defaults), /*addable=*/true);
    }

    void RegisterSceneSchemas() override
    {
        RegisterFluidPhysicsSceneSchemas();
    }

    void RegisterWorldHooks(ECS::World& world) override
    {
        m_RemoveHooks.InsertOrAssign(
            world.GetWorldId(),
            world.SubscribeOnRemove<Components::FluidPhysics>(&ReleaseOnRemove));
    }

    void AddSystemsToSchedule(ECS::SystemScheduleBuilder& builder,
                              Plugins::EnginePluginContext& context) override
    {
        builder.Add<FluidPhysicsSystem>(
            "FluidPhysicsExtraction",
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
        FluidPhysicsSystem::ClearAll();
        Engine::Renderer::ProceduralMeshInstanceService::Get().ReleaseProvider(
            kProceduralProviderId, g_RenderServices);
        g_RenderServices = nullptr;
    }

private:
    FlatMap<std::uint64_t, ScopedSubscription> m_RemoveHooks;
};

FluidPhysicsEnginePlugin& GetPlugin()
{
    static FluidPhysicsEnginePlugin s_Plugin;
    return s_Plugin;
}

struct FluidPhysicsModuleRegistrar
{
    FluidPhysicsModuleRegistrar()
    {
        Plugins::EnginePluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

FluidPhysicsModuleRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::FluidPhysics
