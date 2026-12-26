#include "ProcThreeTreePlugin.h"

#include "ECS/Component/ComponentFactory.h"
#include "ECS/Component/ComponentRegistry.h"
#include "ECS/SystemScheduling.h"
#include "ECS/World.h"
#include "Engine/Rendering/ExternalProceduralProviders.h"
#include "ProcThreeTreeComponent.h"
#include "ProcThreeTreeExtractionSystem.h"
#include "ProcThreeTreeRuntime.h"
#include "ProcThreeTreeSceneSchema.h"
#include "ProcThreeTreeService.h"
#include "ProcThreeTreeTypes.h"
#include "Types/FlatMap.h"
#include "Types/ScopedSubscription.h"

#include <type_traits>

namespace GameEngine::ProcThreeTree
{
namespace
{

struct WorldHookSubs
{
    ScopedSubscription OnAdd;
    ScopedSubscription OnRemove;
};

void ResetOnAdd(Components::ProcThreeTree& comp)
{
    ResetComponentRuntimeFields(comp);
}

void ReleaseOnRemove(const ECS::World& world, ECS::EntityHandle entity, Components::ProcThreeTree& comp)
{
    ProcThreeTreeService::Get().ReleaseForEntity(world.GetWorldId(), entity, comp);
}

class ProcThreeTreeEnginePlugin final : public Plugins::IEnginePlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor descriptor{
            kPluginId,
            "Preset Library",
            "2.24.0",
            true,
        };
        return descriptor;
    }

    void RegisterEngineComponents() override
    {
        ECS::ComponentRegistry::RegisterComponent<Components::ProcThreeTree>("ProcThreeTree");
        static_assert(std::is_trivially_copyable_v<Components::ProcThreeTree>,
                      "ProcThreeTree default-bytes creator requires a trivially copyable component");
        const Components::ProcThreeTree defaults{};
        ECS::ComponentFactory::RegisterDefaultBytes(
            ECS::GetComponentTypeId<Components::ProcThreeTree>(), &defaults, sizeof(defaults), /*addable=*/true);
    }

    void RegisterSceneSchemas() override
    {
        RegisterProcThreeTreeSceneSchemas();
    }

    void RegisterWorldHooks(ECS::World& world) override
    {
        WorldHookSubs subs{};
        subs.OnAdd = world.SubscribeOnAdd<Components::ProcThreeTree>(&ResetOnAdd);
        subs.OnRemove = world.SubscribeOnRemove<Components::ProcThreeTree>(&ReleaseOnRemove);
        m_Hooks.InsertOrAssign(world.GetWorldId(), std::move(subs));
    }

    void AddSystemsToSchedule(ECS::SystemScheduleBuilder& builder,
                              Plugins::EnginePluginContext& context) override
    {
        builder.Add<ProcThreeTreeExtractionSystem>(
            "ProcThreeTreeExtraction",
            ECS::SystemPhase::Extraction,
            2,
            {"TransformHierarchy", ECS::OptionalDependency("TransformHierarchyLate"), "Camera"},
            context.RenderServices);
    }

    void OnRuntimeInitialized(Plugins::EnginePluginContext& context) override
    {
        ProcThreeTreeService::Get().Initialize(context.RenderServices);
        Engine::Renderer::RegisterExternalCpuMeshProvider(
            "ProcThreeTree",
            [](ECS::World& world, ECS::EntityHandle entity,
               Engine::Renderer::ExternalProceduralMeshInfo& outInfo) -> bool {
                std::shared_ptr<const Mesh> mesh;
                if (!ProcThreeTreeService::Get().ResolveExternalMesh(
                        world, entity, mesh, outInfo.MeshGuid, outInfo.GeometryRevision,
                        outInfo.IsTreeOrFoliage, outInfo.LocalBoundingRadiusMeters)
                    || !mesh)
                {
                    return false;
                }
                outInfo.CpuMesh = std::move(mesh);
                return true;
            });
        Engine::Renderer::RegisterExternalSurfaceBlendInstanceProvider(
            "ProcThreeTree",
            [](ECS::World& world,
               std::vector<Engine::Renderer::ExternalSurfaceBlendInstance>& outInstances) {
                std::vector<std::tuple<ECS::EntityHandle, uint32_t, bool, float>> raw;
                ProcThreeTreeService::Get().CollectSurfaceBlendInstances(world, raw);
                outInstances.reserve(outInstances.size() + raw.size());
                for (const auto& [entity, idx, isTree, radius] : raw)
                    outInstances.push_back({entity, idx, isTree, radius});
            });
    }

    void OnRuntimeShutdown() override
    {
        Engine::Renderer::UnregisterExternalCpuMeshProvider("ProcThreeTree");
        Engine::Renderer::UnregisterExternalSurfaceBlendInstanceProvider("ProcThreeTree");
        m_Hooks.Clear();
        ProcThreeTreeService::Get().Shutdown();
        ProcThreeTreeRuntime::Get().Shutdown();
    }

private:
    FlatMap<uint64_t, WorldHookSubs> m_Hooks;
};

ProcThreeTreeEnginePlugin& GetPlugin()
{
    static ProcThreeTreeEnginePlugin plugin;
    return plugin;
}

} // namespace

void RegisterProcThreeTreeEnginePlugin()
{
    Plugins::EnginePluginRegistry::Get().RegisterPlugin(GetPlugin());
}

} // namespace GameEngine::ProcThreeTree
