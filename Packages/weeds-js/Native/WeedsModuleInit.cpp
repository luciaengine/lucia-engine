#include "ECS/Component/ComponentFactory.h"
#include "ECS/Component/ComponentRegistry.h"
#include "ECS/SystemScheduling.h"
#include "ECS/World.h"
#include "Engine/Rendering/ExternalProceduralProviders.h"
#include "Engine/Rendering/ProceduralMeshInstanceService.h"
#include "Engine/Rendering/RenderServices.h"
#include "PluginAPI/EnginePlugin.h"
#include "Types/FlatMap.h"
#include "Types/ScopedSubscription.h"
#include "WeedsComponent.h"
#include "WeedsExtractionSystem.h"
#include "WeedsMeshBuilder.h"
#include "WeedsSceneSchema.h"

#include <type_traits>

namespace GameEngine::WeedsJs
{
namespace
{

struct WorldHookSubs
{
    ScopedSubscription OnRemove;
};

Engine::Renderer::RenderServices* g_RenderServices = nullptr;

void ReleaseOnRemove(const ECS::World& world, ECS::EntityHandle entity, Components::WeedsField& /*comp*/)
{
    Engine::Renderer::ProceduralMeshInstanceService::Get().ReleaseEntity(
        kWeedsProviderId, world.GetWorldId(), entity, g_RenderServices);
}

class WeedsJsEnginePlugin final : public Plugins::IEnginePlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "weeds-js",
            "Procedural Grass & Vegetation",
            "0.1.0",
            true};
        return kDescriptor;
    }

    void RegisterEngineComponents() override
    {
        ECS::ComponentRegistry::RegisterComponent<Components::WeedsField>("WeedsField");
        static_assert(std::is_trivially_copyable_v<Components::WeedsField>,
                      "WeedsField default-bytes creator requires a trivially copyable component");
        const Components::WeedsField defaults{};
        ECS::ComponentFactory::RegisterDefaultBytes(
            ECS::GetComponentTypeId<Components::WeedsField>(), &defaults, sizeof(defaults), /*addable=*/true);
    }

    void RegisterSceneSchemas() override
    {
        RegisterWeedsSceneSchemas();
    }

    void RegisterWorldHooks(ECS::World& world) override
    {
        WorldHookSubs subs{};
        subs.OnRemove = world.SubscribeOnRemove<Components::WeedsField>(&ReleaseOnRemove);
        m_Hooks.InsertOrAssign(world.GetWorldId(), std::move(subs));
    }

    void AddSystemsToSchedule(ECS::SystemScheduleBuilder& builder,
                              Plugins::EnginePluginContext& context) override
    {
        builder.Add<WeedsExtractionSystem>(
            "WeedsExtraction",
            ECS::SystemPhase::Extraction,
            3,
            {"TransformHierarchy", ECS::OptionalDependency("TransformHierarchyLate"), "Camera"},
            context.RenderServices);
    }

    void OnRuntimeInitialized(Plugins::EnginePluginContext& context) override
    {
        g_RenderServices = context.RenderServices;
        Engine::Renderer::RegisterExternalCpuMeshProvider(
            kWeedsProviderId,
            [](ECS::World& world, ECS::EntityHandle entity,
               Engine::Renderer::ExternalProceduralMeshInfo& outInfo) -> bool {
                return Engine::Renderer::ProceduralMeshInstanceService::Get().ResolveExternalMesh(
                    kWeedsProviderId, world, entity, outInfo);
            });
        Engine::Renderer::RegisterExternalSurfaceBlendInstanceProvider(
            kWeedsProviderId,
            [](ECS::World& world,
               std::vector<Engine::Renderer::ExternalSurfaceBlendInstance>& outInstances) {
                Engine::Renderer::ProceduralMeshInstanceService::Get().CollectSurfaceBlendInstances(
                    kWeedsProviderId, world, outInstances);
            });
    }

    void OnRuntimeShutdown() override
    {
        Engine::Renderer::UnregisterExternalCpuMeshProvider(kWeedsProviderId);
        Engine::Renderer::UnregisterExternalSurfaceBlendInstanceProvider(kWeedsProviderId);
        m_Hooks.Clear();
        Engine::Renderer::ProceduralMeshInstanceService::Get().ReleaseProvider(
            kWeedsProviderId, g_RenderServices);
        g_RenderServices = nullptr;
    }

private:
    FlatMap<uint64_t, WorldHookSubs> m_Hooks;
};

WeedsJsEnginePlugin& GetPlugin()
{
    static WeedsJsEnginePlugin plugin;
    return plugin;
}

struct WeedsJsRuntimeRegistrar
{
    WeedsJsRuntimeRegistrar()
    {
        Plugins::EnginePluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

WeedsJsRuntimeRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::WeedsJs
