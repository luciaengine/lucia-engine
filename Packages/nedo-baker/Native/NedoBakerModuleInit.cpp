#include "NedoBakerComponent.h"
#include "NedoBakerExtractionSystem.h"
#include "NedoBakerSceneSchema.h"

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

namespace GameEngine::NedoBaker
{
namespace
{

struct WorldHookSubs
{
    ScopedSubscription OnRemove;
};

Engine::Renderer::RenderServices* g_RenderServices = nullptr;

void ReleaseOnRemove(const ECS::World& world, ECS::EntityHandle entity, Components::NedoBaker& /*comp*/)
{
    Engine::Renderer::ProceduralMeshInstanceService::Get().ReleaseEntity(
        kNedoBakerProviderId, world.GetWorldId(), entity, g_RenderServices);
}

class NedoBakerEnginePlugin final : public Plugins::IEnginePlugin
{
  public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDesc{
            "com.lucia.nedo-baker",
            "NeDO Cloth Baker",
            "0.7.1",
            true};
        return kDesc;
    }

    void RegisterEngineComponents() override
    {
        ECS::ComponentRegistry::RegisterComponent<Components::NedoBaker>("NedoBaker");
        static_assert(std::is_trivially_copyable_v<Components::NedoBaker>,
                      "NedoBaker default-bytes creator requires a trivially copyable component");
        const Components::NedoBaker defaults{};
        ECS::ComponentFactory::RegisterDefaultBytes(
            ECS::GetComponentTypeId<Components::NedoBaker>(),
            &defaults,
            sizeof(defaults),
            /*addable=*/true);
    }

    void RegisterSceneSchemas() override
    {
        RegisterNedoBakerSceneSchema();
    }

    void RegisterWorldHooks(ECS::World& world) override
    {
        WorldHookSubs subs{};
        subs.OnRemove = world.SubscribeOnRemove<Components::NedoBaker>(&ReleaseOnRemove);
        m_Hooks.InsertOrAssign(world.GetWorldId(), std::move(subs));
    }

    void AddSystemsToSchedule(ECS::SystemScheduleBuilder& builder,
                              Plugins::EnginePluginContext& context) override
    {
        builder.Add<NedoBakerExtractionSystem>(
            "NedoBakerExtraction",
            ECS::SystemPhase::Extraction,
            4,
            {"TransformHierarchy", ECS::OptionalDependency("TransformHierarchyLate"), "Camera"},
            context.RenderServices);
    }

    void OnRuntimeInitialized(Plugins::EnginePluginContext& context) override
    {
        g_RenderServices = context.RenderServices;
        Engine::Renderer::RegisterExternalCpuMeshProvider(
            kNedoBakerProviderId,
            [](ECS::World& world, ECS::EntityHandle entity,
               Engine::Renderer::ExternalProceduralMeshInfo& outInfo) -> bool {
                return Engine::Renderer::ProceduralMeshInstanceService::Get().ResolveExternalMesh(
                    kNedoBakerProviderId, world, entity, outInfo);
            });
        Engine::Renderer::RegisterExternalSurfaceBlendInstanceProvider(
            kNedoBakerProviderId,
            [](ECS::World& world,
               std::vector<Engine::Renderer::ExternalSurfaceBlendInstance>& outInstances) {
                Engine::Renderer::ProceduralMeshInstanceService::Get().CollectSurfaceBlendInstances(
                    kNedoBakerProviderId, world, outInstances);
            });
    }

    void OnRuntimeShutdown() override
    {
        Engine::Renderer::UnregisterExternalCpuMeshProvider(kNedoBakerProviderId);
        Engine::Renderer::UnregisterExternalSurfaceBlendInstanceProvider(kNedoBakerProviderId);
        m_Hooks.Clear();
        Engine::Renderer::ProceduralMeshInstanceService::Get().ReleaseProvider(
            kNedoBakerProviderId, g_RenderServices);
        g_RenderServices = nullptr;
    }

  private:
    FlatMap<uint64_t, WorldHookSubs> m_Hooks;
};

NedoBakerEnginePlugin& GetPlugin()
{
    static NedoBakerEnginePlugin plugin;
    return plugin;
}

struct NedoBakerModuleRegistrar
{
    NedoBakerModuleRegistrar()
    {
        Plugins::EnginePluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

NedoBakerModuleRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::NedoBaker
