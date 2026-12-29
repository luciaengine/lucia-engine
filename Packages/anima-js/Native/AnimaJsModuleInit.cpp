#include "AnimaJsCatalog.h"
#include "AnimaJsComponent.h"
#include "AnimaJsExtractionSystem.h"
#include "AnimaJsMeshBuilder.h"
#include "AnimaJsSceneSchema.h"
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

#include <type_traits>

namespace GameEngine::AnimaJs
{
namespace
{

struct WorldHookSubs
{
    ScopedSubscription OnRemove;
};

Engine::Renderer::RenderServices* g_RenderServices = nullptr;

void ReleaseOnRemove(const ECS::World& world, ECS::EntityHandle entity, Components::AnimaCreature& /*comp*/)
{
    Engine::Renderer::ProceduralMeshInstanceService::Get().ReleaseEntity(
        kAnimaJsProviderId, world.GetWorldId(), entity, g_RenderServices);
}

class AnimaJsEnginePlugin final : public Plugins::IEnginePlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "anima-js",
            "AnimaJS Wildlife",
            "0.1.0",
            true};
        return kDescriptor;
    }

    void RegisterEngineComponents() override
    {
        ECS::ComponentRegistry::RegisterComponent<Components::AnimaCreature>("AnimaCreature");
        static_assert(std::is_trivially_copyable_v<Components::AnimaCreature>,
                      "AnimaCreature default-bytes creator requires a trivially copyable component");
        Components::AnimaCreature defaults{};
        const int32_t robinIdx = FindSpeciesIndexByKey("robin");
        if (robinIdx >= 0) defaults.SpeciesIndex = static_cast<uint16_t>(robinIdx);
        ECS::ComponentFactory::RegisterDefaultBytes(
            ECS::GetComponentTypeId<Components::AnimaCreature>(), &defaults, sizeof(defaults), /*addable=*/true);
    }

    void RegisterSceneSchemas() override
    {
        RegisterAnimaJsSceneSchemas();
    }

    void RegisterWorldHooks(ECS::World& world) override
    {
        WorldHookSubs subs{};
        subs.OnRemove = world.SubscribeOnRemove<Components::AnimaCreature>(&ReleaseOnRemove);
        m_Hooks.InsertOrAssign(world.GetWorldId(), std::move(subs));
    }

    void AddSystemsToSchedule(ECS::SystemScheduleBuilder& builder,
                              Plugins::EnginePluginContext& context) override
    {
        builder.Add<AnimaJsExtractionSystem>(
            "AnimaJsExtraction",
            ECS::SystemPhase::Extraction,
            3,
            {"TransformHierarchy", ECS::OptionalDependency("TransformHierarchyLate"), "Camera"},
            context.RenderServices);
    }

    void OnRuntimeInitialized(Plugins::EnginePluginContext& context) override
    {
        g_RenderServices = context.RenderServices;
        Engine::Renderer::RegisterExternalCpuMeshProvider(
            kAnimaJsProviderId,
            [](ECS::World& world, ECS::EntityHandle entity,
               Engine::Renderer::ExternalProceduralMeshInfo& outInfo) -> bool {
                return Engine::Renderer::ProceduralMeshInstanceService::Get().ResolveExternalMesh(
                    kAnimaJsProviderId, world, entity, outInfo);
            });
        Engine::Renderer::RegisterExternalSurfaceBlendInstanceProvider(
            kAnimaJsProviderId,
            [](ECS::World& world,
               std::vector<Engine::Renderer::ExternalSurfaceBlendInstance>& outInstances) {
                Engine::Renderer::ProceduralMeshInstanceService::Get().CollectSurfaceBlendInstances(
                    kAnimaJsProviderId, world, outInstances);
            });
    }

    void OnRuntimeShutdown() override
    {
        Engine::Renderer::UnregisterExternalCpuMeshProvider(kAnimaJsProviderId);
        Engine::Renderer::UnregisterExternalSurfaceBlendInstanceProvider(kAnimaJsProviderId);
        m_Hooks.Clear();
        Engine::Renderer::ProceduralMeshInstanceService::Get().ReleaseProvider(
            kAnimaJsProviderId, g_RenderServices);
        g_RenderServices = nullptr;
    }

private:
    FlatMap<uint64_t, WorldHookSubs> m_Hooks;
};

AnimaJsEnginePlugin& GetPlugin()
{
    static AnimaJsEnginePlugin plugin;
    return plugin;
}

struct AnimaJsRuntimeRegistrar
{
    AnimaJsRuntimeRegistrar()
    {
        Plugins::EnginePluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

AnimaJsRuntimeRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::AnimaJs
