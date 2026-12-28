#include "ECS/Component/ComponentFactory.h"
#include "ECS/Component/ComponentRegistry.h"
#include "ECS/SystemScheduling.h"
#include "ECS/World.h"
#include "Engine/Rendering/ExternalProceduralProviders.h"
#include "Engine/Rendering/ProceduralMeshInstanceService.h"
#include "PluginAPI/EnginePlugin.h"
#include "SdfAndProcgeoComponent.h"
#include "SdfAndProcgeoExtractionSystem.h"
#include "SdfAndProcgeoMeshBuilder.h"
#include "SdfAndProcgeoSceneSchema.h"
#include "Types/FlatMap.h"
#include "Types/ScopedSubscription.h"

#include <cstdint>
#include <type_traits>
#include <vector>

namespace GameEngine::SdfAndProcgeo
{
namespace
{

Engine::Renderer::RenderServices* s_RenderServices = nullptr;

void ReleaseOnRemove(const ECS::World& world,
                     ECS::EntityHandle entity,
                     Components::SdfProceduralGeometry& /*comp*/)
{
    Engine::Renderer::ProceduralMeshInstanceService::Get().ReleaseEntity(
        kSdfAndProcgeoProviderId, world.GetWorldId(), entity, s_RenderServices);
}

class SdfAndProcgeoEnginePlugin final : public Plugins::IEnginePlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "sdf-and-procgeo",
            "SDF & ProcGeo",
            "0.1.0",
            true};
        return kDescriptor;
    }

    void RegisterEngineComponents() override
    {
        ECS::ComponentRegistry::RegisterComponent<Components::SdfProceduralGeometry>("SdfProceduralGeometry");
        static_assert(std::is_trivially_copyable_v<Components::SdfProceduralGeometry>,
                      "SdfProceduralGeometry default-bytes creator requires a trivially copyable component");
        const Components::SdfProceduralGeometry defaults{};
        ECS::ComponentFactory::RegisterDefaultBytes(
            ECS::GetComponentTypeId<Components::SdfProceduralGeometry>(),
            &defaults,
            sizeof(defaults),
            /*addable=*/true);
    }

    void RegisterSceneSchemas() override
    {
        RegisterSdfAndProcgeoSceneSchemas();
    }

    void RegisterWorldHooks(ECS::World& world) override
    {
        ScopedSubscription sub =
            world.SubscribeOnRemove<Components::SdfProceduralGeometry>(&ReleaseOnRemove);
        m_Hooks.InsertOrAssign(world.GetWorldId(), std::move(sub));
    }

    void AddSystemsToSchedule(ECS::SystemScheduleBuilder& builder,
                              Plugins::EnginePluginContext& context) override
    {
        builder.Add<SdfAndProcgeoExtractionSystem>(
            "SdfAndProcgeoExtraction",
            ECS::SystemPhase::Extraction,
            3,
            {"TransformHierarchy", ECS::OptionalDependency("TransformHierarchyLate"), "Camera"},
            context.RenderServices);
    }

    void OnRuntimeInitialized(Plugins::EnginePluginContext& context) override
    {
        s_RenderServices = context.RenderServices;
        Engine::Renderer::RegisterExternalCpuMeshProvider(
            kSdfAndProcgeoProviderId,
            [](ECS::World& world,
               ECS::EntityHandle entity,
               Engine::Renderer::ExternalProceduralMeshInfo& outInfo) -> bool
            {
                return Engine::Renderer::ProceduralMeshInstanceService::Get().ResolveExternalMesh(
                    kSdfAndProcgeoProviderId, world, entity, outInfo);
            });
        Engine::Renderer::RegisterExternalSurfaceBlendInstanceProvider(
            kSdfAndProcgeoProviderId,
            [](ECS::World& world,
               std::vector<Engine::Renderer::ExternalSurfaceBlendInstance>& outInstances)
            {
                Engine::Renderer::ProceduralMeshInstanceService::Get().CollectSurfaceBlendInstances(
                    kSdfAndProcgeoProviderId, world, outInstances);
            });
    }

    void OnRuntimeShutdown() override
    {
        Engine::Renderer::UnregisterExternalCpuMeshProvider(kSdfAndProcgeoProviderId);
        Engine::Renderer::UnregisterExternalSurfaceBlendInstanceProvider(kSdfAndProcgeoProviderId);
        m_Hooks.Clear();
        Engine::Renderer::RenderServices* rs = s_RenderServices;
        s_RenderServices = nullptr;
        Engine::Renderer::ProceduralMeshInstanceService::Get().ReleaseProvider(
            kSdfAndProcgeoProviderId, rs);
    }

private:
    FlatMap<uint64_t, ScopedSubscription> m_Hooks;
};

SdfAndProcgeoEnginePlugin& GetPlugin()
{
    static SdfAndProcgeoEnginePlugin plugin;
    return plugin;
}

struct SdfAndProcgeoRuntimeRegistrar
{
    SdfAndProcgeoRuntimeRegistrar()
    {
        Plugins::EnginePluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

SdfAndProcgeoRuntimeRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::SdfAndProcgeo
