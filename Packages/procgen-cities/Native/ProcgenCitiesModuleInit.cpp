#include "ECS/Component/ComponentFactory.h"
#include "ECS/Component/ComponentRegistry.h"
#include "ECS/SystemScheduling.h"
#include "ECS/World.h"
#include "Engine/Rendering/ExternalProceduralProviders.h"
#include "Engine/Rendering/ProceduralMeshInstanceService.h"
#include "Engine/Rendering/RenderServices.h"
#include "PluginAPI/EnginePlugin.h"
#include "ProcgenCityComponent.h"
#include "ProcgenCityExtractionSystem.h"
#include "ProcgenCityMeshBuilder.h"
#include "ProcgenCitySceneSchema.h"
#include "Types/FlatMap.h"
#include "Types/ScopedSubscription.h"

#include <type_traits>

namespace GameEngine::ProcgenCities
{
namespace
{

struct WorldHookSubs
{
    ScopedSubscription OnRemove;
};

Engine::Renderer::RenderServices* g_RenderServices = nullptr;

void ReleaseOnRemove(const ECS::World& world, ECS::EntityHandle entity, Components::ProcgenCity& /*comp*/)
{
    Engine::Renderer::ProceduralMeshInstanceService::Get().ReleaseEntity(
        kProcgenCityProviderId, world.GetWorldId(), entity, g_RenderServices);
}

class ProcgenCitiesEnginePlugin final : public Plugins::IEnginePlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "procgen-cities",
            "Procgen Cities",
            "0.1.0",
            true};
        return kDescriptor;
    }

    void RegisterEngineComponents() override
    {
        ECS::ComponentRegistry::RegisterComponent<Components::ProcgenCity>("ProcgenCity");
        static_assert(std::is_trivially_copyable_v<Components::ProcgenCity>,
                      "ProcgenCity default-bytes creator requires a trivially copyable component");
        const Components::ProcgenCity defaults{};
        ECS::ComponentFactory::RegisterDefaultBytes(
            ECS::GetComponentTypeId<Components::ProcgenCity>(), &defaults, sizeof(defaults), /*addable=*/true);
    }

    void RegisterSceneSchemas() override
    {
        RegisterProcgenCitySceneSchemas();
    }

    void RegisterWorldHooks(ECS::World& world) override
    {
        WorldHookSubs subs{};
        subs.OnRemove = world.SubscribeOnRemove<Components::ProcgenCity>(&ReleaseOnRemove);
        m_Hooks.InsertOrAssign(world.GetWorldId(), std::move(subs));
    }

    void AddSystemsToSchedule(ECS::SystemScheduleBuilder& builder,
                              Plugins::EnginePluginContext& context) override
    {
        builder.Add<ProcgenCityExtractionSystem>(
            "ProcgenCityExtraction",
            ECS::SystemPhase::Extraction,
            3,
            {"TransformHierarchy", ECS::OptionalDependency("TransformHierarchyLate"), "Camera"},
            context.RenderServices);
    }

    void OnRuntimeInitialized(Plugins::EnginePluginContext& context) override
    {
        g_RenderServices = context.RenderServices;
        Engine::Renderer::RegisterExternalCpuMeshProvider(
            kProcgenCityProviderId,
            [](ECS::World& world, ECS::EntityHandle entity,
               Engine::Renderer::ExternalProceduralMeshInfo& outInfo) -> bool {
                return Engine::Renderer::ProceduralMeshInstanceService::Get().ResolveExternalMesh(
                    kProcgenCityProviderId, world, entity, outInfo);
            });
        Engine::Renderer::RegisterExternalSurfaceBlendInstanceProvider(
            kProcgenCityProviderId,
            [](ECS::World& world,
               std::vector<Engine::Renderer::ExternalSurfaceBlendInstance>& outInstances) {
                Engine::Renderer::ProceduralMeshInstanceService::Get().CollectSurfaceBlendInstances(
                    kProcgenCityProviderId, world, outInstances);
            });
    }

    void OnRuntimeShutdown() override
    {
        Engine::Renderer::UnregisterExternalCpuMeshProvider(kProcgenCityProviderId);
        Engine::Renderer::UnregisterExternalSurfaceBlendInstanceProvider(kProcgenCityProviderId);
        m_Hooks.Clear();
        Engine::Renderer::ProceduralMeshInstanceService::Get().ReleaseProvider(
            kProcgenCityProviderId, g_RenderServices);
        g_RenderServices = nullptr;
    }

private:
    FlatMap<uint64_t, WorldHookSubs> m_Hooks;
};

ProcgenCitiesEnginePlugin& GetPlugin()
{
    static ProcgenCitiesEnginePlugin plugin;
    return plugin;
}

struct ProcgenCitiesRuntimeRegistrar
{
    ProcgenCitiesRuntimeRegistrar()
    {
        Plugins::EnginePluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

ProcgenCitiesRuntimeRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::ProcgenCities
