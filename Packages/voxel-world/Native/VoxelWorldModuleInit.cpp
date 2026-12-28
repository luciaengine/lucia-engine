#include "VoxelWorldComponent.h"
#include "VoxelWorldExtractionSystem.h"
#include "VoxelWorldSceneSchema.h"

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
#include <vector>

namespace GameEngine::VoxelWorld
{
namespace
{

Engine::Renderer::RenderServices* g_RenderServices = nullptr;

struct WorldHookSubs
{
    ScopedSubscription OnRemove;
};

void ReleaseOnRemove(const ECS::World& world,
                     ECS::EntityHandle entity,
                     Components::VoxelWorldVolume& /*comp*/)
{
    ReleaseVoxelWorldCollider(world.GetWorldId(), entity);
    Engine::Renderer::ProceduralMeshInstanceService::Get().ReleaseEntity(
        kVoxelWorldProviderId, world.GetWorldId(), entity, g_RenderServices);
}

class VoxelWorldEnginePlugin final : public Plugins::IEnginePlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "voxel-world",
            "Voxel World",
            "0.2.0",
            true};
        return kDescriptor;
    }

    void RegisterEngineComponents() override
    {
        ECS::ComponentRegistry::RegisterComponent<Components::VoxelWorldVolume>("VoxelWorldVolume");
        static_assert(std::is_trivially_copyable_v<Components::VoxelWorldVolume>,
                      "VoxelWorldVolume default-bytes creator requires a trivially copyable component");
        const Components::VoxelWorldVolume defaults{};
        ECS::ComponentFactory::RegisterDefaultBytes(
            ECS::GetComponentTypeId<Components::VoxelWorldVolume>(),
            &defaults,
            sizeof(defaults),
            /*addable=*/true);
    }

    void RegisterSceneSchemas() override
    {
        RegisterVoxelWorldSceneSchemas();
    }

    void RegisterWorldHooks(ECS::World& world) override
    {
        WorldHookSubs subs{};
        subs.OnRemove = world.SubscribeOnRemove<Components::VoxelWorldVolume>(&ReleaseOnRemove);
        m_Hooks.InsertOrAssign(world.GetWorldId(), std::move(subs));
    }

    void AddSystemsToSchedule(ECS::SystemScheduleBuilder& builder,
                              Plugins::EnginePluginContext& context) override
    {
        builder.Add<VoxelWorldExtractionSystem>(
            "VoxelWorldExtraction",
            ECS::SystemPhase::Extraction,
            3,
            {"TransformHierarchy", ECS::OptionalDependency("TransformHierarchyLate"), "Camera"},
            context.RenderServices);
    }

    void OnRuntimeInitialized(Plugins::EnginePluginContext& context) override
    {
        g_RenderServices = context.RenderServices;
        m_RenderServices = context.RenderServices;

        Engine::Renderer::RegisterExternalCpuMeshProvider(
            kVoxelWorldProviderId,
            [](ECS::World& world,
               ECS::EntityHandle entity,
               Engine::Renderer::ExternalProceduralMeshInfo& outInfo) -> bool {
                return Engine::Renderer::ProceduralMeshInstanceService::Get().ResolveExternalMesh(
                    kVoxelWorldProviderId, world, entity, outInfo);
            });

        Engine::Renderer::RegisterExternalSurfaceBlendInstanceProvider(
            kVoxelWorldProviderId,
            [](ECS::World& world,
               std::vector<Engine::Renderer::ExternalSurfaceBlendInstance>& outInstances) {
                Engine::Renderer::ProceduralMeshInstanceService::Get().CollectSurfaceBlendInstances(
                    kVoxelWorldProviderId, world, outInstances);
            });
    }

    void OnRuntimeShutdown() override
    {
        Engine::Renderer::UnregisterExternalCpuMeshProvider(kVoxelWorldProviderId);
        Engine::Renderer::UnregisterExternalSurfaceBlendInstanceProvider(kVoxelWorldProviderId);
        m_Hooks.Clear();
        ReleaseAllVoxelWorldColliders();
        Engine::Renderer::ProceduralMeshInstanceService::Get().ReleaseProvider(
            kVoxelWorldProviderId, m_RenderServices);
        m_RenderServices = nullptr;
        g_RenderServices = nullptr;
    }

private:
    FlatMap<uint64_t, WorldHookSubs> m_Hooks;
    Engine::Renderer::RenderServices* m_RenderServices = nullptr;
};

VoxelWorldEnginePlugin& GetPlugin()
{
    static VoxelWorldEnginePlugin plugin;
    return plugin;
}

struct VoxelWorldRuntimeRegistrar
{
    VoxelWorldRuntimeRegistrar()
    {
        Plugins::EnginePluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

VoxelWorldRuntimeRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::VoxelWorld
