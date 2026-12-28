#include "ECS/Component/ComponentFactory.h"
#include "ECS/Component/ComponentRegistry.h"
#include "ECS/SystemScheduling.h"
#include "ECS/World.h"
#include "Engine/Rendering/ExternalProceduralProviders.h"
#include "Engine/Rendering/ProceduralMeshInstanceService.h"
#include "Engine/Rendering/RenderServices.h"
#include "PluginAPI/EnginePlugin.h"
#include "ProcgenDungeonComponent.h"
#include "ProcgenDungeonExtractionSystem.h"
#include "ProcgenDungeonMeshBuilder.h"
#include "ProcgenDungeonSceneSchema.h"
#include "Types/FlatMap.h"
#include "Types/ScopedSubscription.h"

#include <type_traits>

namespace GameEngine::ProcgenDungeons
{
namespace
{

struct WorldHookSubs
{
    ScopedSubscription OnRemove;
};

Engine::Renderer::RenderServices* g_RenderServices = nullptr;

void ReleaseOnRemove(const ECS::World& world, ECS::EntityHandle entity, Components::ProcgenDungeon& /*comp*/)
{
    Engine::Renderer::ProceduralMeshInstanceService::Get().ReleaseEntity(
        kProcgenDungeonProviderId, world.GetWorldId(), entity, g_RenderServices);
}

class ProcgenDungeonsEnginePlugin final : public Plugins::IEnginePlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "procgen-dungeons",
            "Procgen Dungeons",
            "0.1.0",
            true};
        return kDescriptor;
    }

    void RegisterEngineComponents() override
    {
        ECS::ComponentRegistry::RegisterComponent<Components::ProcgenDungeon>("ProcgenDungeon");
        static_assert(std::is_trivially_copyable_v<Components::ProcgenDungeon>,
                      "ProcgenDungeon default-bytes creator requires a trivially copyable component");
        const Components::ProcgenDungeon defaults{};
        ECS::ComponentFactory::RegisterDefaultBytes(
            ECS::GetComponentTypeId<Components::ProcgenDungeon>(), &defaults, sizeof(defaults), /*addable=*/true);
    }

    void RegisterSceneSchemas() override
    {
        RegisterProcgenDungeonSceneSchemas();
    }

    void RegisterWorldHooks(ECS::World& world) override
    {
        WorldHookSubs subs{};
        subs.OnRemove = world.SubscribeOnRemove<Components::ProcgenDungeon>(&ReleaseOnRemove);
        m_Hooks.InsertOrAssign(world.GetWorldId(), std::move(subs));
    }

    void AddSystemsToSchedule(ECS::SystemScheduleBuilder& builder,
                              Plugins::EnginePluginContext& context) override
    {
        builder.Add<ProcgenDungeonExtractionSystem>(
            "ProcgenDungeonExtraction",
            ECS::SystemPhase::Extraction,
            3,
            {"TransformHierarchy", ECS::OptionalDependency("TransformHierarchyLate"), "Camera"},
            context.RenderServices);
    }

    void OnRuntimeInitialized(Plugins::EnginePluginContext& context) override
    {
        g_RenderServices = context.RenderServices;
        Engine::Renderer::RegisterExternalCpuMeshProvider(
            kProcgenDungeonProviderId,
            [](ECS::World& world, ECS::EntityHandle entity,
               Engine::Renderer::ExternalProceduralMeshInfo& outInfo) -> bool {
                return Engine::Renderer::ProceduralMeshInstanceService::Get().ResolveExternalMesh(
                    kProcgenDungeonProviderId, world, entity, outInfo);
            });
        Engine::Renderer::RegisterExternalSurfaceBlendInstanceProvider(
            kProcgenDungeonProviderId,
            [](ECS::World& world,
               std::vector<Engine::Renderer::ExternalSurfaceBlendInstance>& outInstances) {
                Engine::Renderer::ProceduralMeshInstanceService::Get().CollectSurfaceBlendInstances(
                    kProcgenDungeonProviderId, world, outInstances);
            });
    }

    void OnRuntimeShutdown() override
    {
        Engine::Renderer::UnregisterExternalCpuMeshProvider(kProcgenDungeonProviderId);
        Engine::Renderer::UnregisterExternalSurfaceBlendInstanceProvider(kProcgenDungeonProviderId);
        m_Hooks.Clear();
        Engine::Renderer::ProceduralMeshInstanceService::Get().ReleaseProvider(
            kProcgenDungeonProviderId, g_RenderServices);
        g_RenderServices = nullptr;
    }

private:
    FlatMap<uint64_t, WorldHookSubs> m_Hooks;
};

ProcgenDungeonsEnginePlugin& GetPlugin()
{
    static ProcgenDungeonsEnginePlugin plugin;
    return plugin;
}

struct ProcgenDungeonsRuntimeRegistrar
{
    ProcgenDungeonsRuntimeRegistrar()
    {
        Plugins::EnginePluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

ProcgenDungeonsRuntimeRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::ProcgenDungeons
