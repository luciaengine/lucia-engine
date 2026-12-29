#include "ECS/Component/ComponentFactory.h"
#include "ECS/Component/ComponentRegistry.h"
#include "ECS/SystemScheduling.h"
#include "ECS/World.h"
#include "Engine/Rendering/ExternalProceduralProviders.h"
#include "Engine/Rendering/ProceduralMeshInstanceService.h"
#include "Engine/Rendering/RenderServices.h"
#include "FireyJsComponent.h"
#include "FireyJsExtractionSystem.h"
#include "FireyJsMeshBuilder.h"
#include "FireyJsSceneSchema.h"
#include "PluginAPI/EnginePlugin.h"
#include "Types/FlatMap.h"
#include "Types/ScopedSubscription.h"

#include <type_traits>

namespace GameEngine::FireyJs
{
namespace
{

struct WorldHookSubs
{
    ScopedSubscription OnRemove;
};

Engine::Renderer::RenderServices* g_RenderServices = nullptr;

void ReleaseOnRemove(const ECS::World& world, ECS::EntityHandle entity, Components::FireyEffect& /*comp*/)
{
    Engine::Renderer::ProceduralMeshInstanceService::Get().ReleaseEntity(
        kFireyJsProviderId, world.GetWorldId(), entity, g_RenderServices);
}

class FireyJsEnginePlugin final : public Plugins::IEnginePlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "firey-js",
            "Fire, Molten & Exhaust (FireyJS)",
            "0.2.0",
            true};
        return kDescriptor;
    }

    void RegisterEngineComponents() override
    {
        ECS::ComponentRegistry::RegisterComponent<Components::FireyEffect>("FireyEffect");
        static_assert(std::is_trivially_copyable_v<Components::FireyEffect>,
                      "FireyEffect default-bytes creator requires a trivially copyable component");
        const Components::FireyEffect defaults{};
        ECS::ComponentFactory::RegisterDefaultBytes(
            ECS::GetComponentTypeId<Components::FireyEffect>(), &defaults, sizeof(defaults), /*addable=*/true);
    }

    void RegisterSceneSchemas() override
    {
        RegisterFireyJsSceneSchemas();
    }

    void RegisterWorldHooks(ECS::World& world) override
    {
        WorldHookSubs subs{};
        subs.OnRemove = world.SubscribeOnRemove<Components::FireyEffect>(&ReleaseOnRemove);
        m_Hooks.InsertOrAssign(world.GetWorldId(), std::move(subs));
    }

    void AddSystemsToSchedule(ECS::SystemScheduleBuilder& builder,
                              Plugins::EnginePluginContext& context) override
    {
        builder.Add<FireyJsExtractionSystem>(
            "FireyJsExtraction",
            ECS::SystemPhase::Extraction,
            3,
            {"TransformHierarchy", ECS::OptionalDependency("TransformHierarchyLate"), "Camera"},
            context.RenderServices);
    }

    void OnRuntimeInitialized(Plugins::EnginePluginContext& context) override
    {
        g_RenderServices = context.RenderServices;
        Engine::Renderer::RegisterExternalCpuMeshProvider(
            kFireyJsProviderId,
            [](ECS::World& world, ECS::EntityHandle entity,
               Engine::Renderer::ExternalProceduralMeshInfo& outInfo) -> bool {
                return Engine::Renderer::ProceduralMeshInstanceService::Get().ResolveExternalMesh(
                    kFireyJsProviderId, world, entity, outInfo);
            });
        Engine::Renderer::RegisterExternalSurfaceBlendInstanceProvider(
            kFireyJsProviderId,
            [](ECS::World& world,
               std::vector<Engine::Renderer::ExternalSurfaceBlendInstance>& outInstances) {
                Engine::Renderer::ProceduralMeshInstanceService::Get().CollectSurfaceBlendInstances(
                    kFireyJsProviderId, world, outInstances);
            });
    }

    void OnRuntimeShutdown() override
    {
        Engine::Renderer::UnregisterExternalCpuMeshProvider(kFireyJsProviderId);
        Engine::Renderer::UnregisterExternalSurfaceBlendInstanceProvider(kFireyJsProviderId);
        m_Hooks.Clear();
        Engine::Renderer::ProceduralMeshInstanceService::Get().ReleaseProvider(
            kFireyJsProviderId, g_RenderServices);
        g_RenderServices = nullptr;
    }

private:
    FlatMap<uint64_t, WorldHookSubs> m_Hooks;
};

FireyJsEnginePlugin& GetPlugin()
{
    static FireyJsEnginePlugin plugin;
    return plugin;
}

struct FireyJsRuntimeRegistrar
{
    FireyJsRuntimeRegistrar()
    {
        Plugins::EnginePluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

FireyJsRuntimeRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::FireyJs
