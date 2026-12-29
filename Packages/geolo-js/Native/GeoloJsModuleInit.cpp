#include "ECS/Component/ComponentFactory.h"
#include "ECS/Component/ComponentRegistry.h"
#include "ECS/SystemScheduling.h"
#include "ECS/World.h"
#include "Engine/Rendering/ExternalProceduralProviders.h"
#include "Engine/Rendering/ProceduralMeshInstanceService.h"
#include "GeoloJsComponent.h"
#include "GeoloJsExtractionSystem.h"
#include "GeoloJsMeshBuilder.h"
#include "GeoloJsSceneSchema.h"
#include "PluginAPI/EnginePlugin.h"
#include "Types/FlatMap.h"
#include "Types/ScopedSubscription.h"

#include <cstdint>
#include <type_traits>
#include <vector>

namespace GameEngine::GeoloJs
{
namespace
{

Engine::Renderer::RenderServices* g_RenderServices = nullptr;

void ReleaseOnRemove(const ECS::World& world,
                     ECS::EntityHandle entity,
                     Components::GeoloFormation& /*comp*/)
{
    Engine::Renderer::ProceduralMeshInstanceService::Get().ReleaseEntity(
        kGeoloJsProviderId, world.GetWorldId(), entity, g_RenderServices);
}

class GeoloJsEnginePlugin final : public Plugins::IEnginePlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "geolo-js",
            "GeoloJS Formations & Stone",
            "0.1.0",
            true};
        return kDescriptor;
    }

    void RegisterEngineComponents() override
    {
        ECS::ComponentRegistry::RegisterComponent<Components::GeoloFormation>("GeoloFormation");
        static_assert(std::is_trivially_copyable_v<Components::GeoloFormation>,
                      "GeoloFormation default-bytes creator requires a trivially copyable component");
        const Components::GeoloFormation defaults{};
        ECS::ComponentFactory::RegisterDefaultBytes(
            ECS::GetComponentTypeId<Components::GeoloFormation>(),
            &defaults,
            sizeof(defaults),
            /*addable=*/true);
    }

    void RegisterSceneSchemas() override
    {
        RegisterGeoloJsSceneSchemas();
    }

    void RegisterWorldHooks(ECS::World& world) override
    {
        ScopedSubscription sub =
            world.SubscribeOnRemove<Components::GeoloFormation>(&ReleaseOnRemove);
        m_Hooks.InsertOrAssign(world.GetWorldId(), std::move(sub));
    }

    void AddSystemsToSchedule(ECS::SystemScheduleBuilder& builder,
                              Plugins::EnginePluginContext& context) override
    {
        builder.Add<GeoloJsExtractionSystem>(
            "GeoloJsExtraction",
            ECS::SystemPhase::Extraction,
            3,
            {"TransformHierarchy", ECS::OptionalDependency("TransformHierarchyLate"), "Camera"},
            context.RenderServices);
    }

    void OnRuntimeInitialized(Plugins::EnginePluginContext& context) override
    {
        g_RenderServices = context.RenderServices;
        Engine::Renderer::RegisterExternalCpuMeshProvider(
            kGeoloJsProviderId,
            [](ECS::World& world,
               ECS::EntityHandle entity,
               Engine::Renderer::ExternalProceduralMeshInfo& outInfo) -> bool
            {
                return Engine::Renderer::ProceduralMeshInstanceService::Get().ResolveExternalMesh(
                    kGeoloJsProviderId, world, entity, outInfo);
            });
        Engine::Renderer::RegisterExternalSurfaceBlendInstanceProvider(
            kGeoloJsProviderId,
            [](ECS::World& world,
               std::vector<Engine::Renderer::ExternalSurfaceBlendInstance>& outInstances)
            {
                Engine::Renderer::ProceduralMeshInstanceService::Get().CollectSurfaceBlendInstances(
                    kGeoloJsProviderId, world, outInstances);
            });
    }

    void OnRuntimeShutdown() override
    {
        Engine::Renderer::UnregisterExternalCpuMeshProvider(kGeoloJsProviderId);
        Engine::Renderer::UnregisterExternalSurfaceBlendInstanceProvider(kGeoloJsProviderId);
        m_Hooks.Clear();
        Engine::Renderer::RenderServices* rs = g_RenderServices;
        g_RenderServices = nullptr;
        Engine::Renderer::ProceduralMeshInstanceService::Get().ReleaseProvider(
            kGeoloJsProviderId, rs);
    }

private:
    FlatMap<uint64_t, ScopedSubscription> m_Hooks;
};

GeoloJsEnginePlugin& GetPlugin()
{
    static GeoloJsEnginePlugin plugin;
    return plugin;
}

struct GeoloJsRuntimeRegistrar
{
    GeoloJsRuntimeRegistrar()
    {
        Plugins::EnginePluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

GeoloJsRuntimeRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::GeoloJs
