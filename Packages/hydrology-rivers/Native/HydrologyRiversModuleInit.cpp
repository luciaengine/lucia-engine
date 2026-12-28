#include "ECS/Component/ComponentFactory.h"
#include "ECS/Component/ComponentRegistry.h"
#include "ECS/SystemScheduling.h"
#include "ECS/World.h"
#include "Engine/Rendering/ExternalProceduralProviders.h"
#include "Engine/Rendering/ProceduralMeshInstanceService.h"
#include "HydrologyRiversComponent.h"
#include "HydrologyRiversExtractionSystem.h"
#include "HydrologyRiversMeshBuilder.h"
#include "HydrologyRiversSceneSchema.h"
#include "PluginAPI/EnginePlugin.h"
#include "Types/FlatMap.h"
#include "Types/ScopedSubscription.h"

#include <type_traits>

namespace GameEngine::HydrologyRivers
{
namespace
{

Engine::Renderer::RenderServices* g_RenderServices = nullptr;

void ReleaseOnRemove(const ECS::World& world, ECS::EntityHandle entity, Components::HydrologyRiver& /*comp*/)
{
    Engine::Renderer::ProceduralMeshInstanceService::Get().ReleaseEntity(
        kProceduralProviderId, world.GetWorldId(), entity, g_RenderServices);
}

class HydrologyRiversEnginePlugin final : public Plugins::IEnginePlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "hydrology-rivers",
            "Hydrology & Rivers",
            "0.1.0",
            true};
        return kDescriptor;
    }

    void RegisterEngineComponents() override
    {
        ECS::ComponentRegistry::RegisterComponent<Components::HydrologyRiver>("HydrologyRiver");
        static_assert(std::is_trivially_copyable_v<Components::HydrologyRiver>,
                      "HydrologyRiver default-bytes creator requires a trivially copyable component");
        const Components::HydrologyRiver defaults{};
        ECS::ComponentFactory::RegisterDefaultBytes(
            ECS::GetComponentTypeId<Components::HydrologyRiver>(),
            &defaults,
            sizeof(defaults),
            /*addable=*/true);
    }

    void RegisterSceneSchemas() override
    {
        RegisterHydrologyRiversSceneSchemas();
    }

    void RegisterWorldHooks(ECS::World& world) override
    {
        m_RemoveHooks.InsertOrAssign(
            world.GetWorldId(),
            world.SubscribeOnRemove<Components::HydrologyRiver>(&ReleaseOnRemove));
    }

    void AddSystemsToSchedule(ECS::SystemScheduleBuilder& builder,
                              Plugins::EnginePluginContext& context) override
    {
        builder.Add<HydrologyRiversExtractionSystem>(
            "HydrologyRiversExtraction",
            ECS::SystemPhase::Extraction,
            3,
            {"TransformHierarchy", ECS::OptionalDependency("TransformHierarchyLate"), "Camera"},
            context.RenderServices);
    }

    void OnRuntimeInitialized(Plugins::EnginePluginContext& context) override
    {
        g_RenderServices = context.RenderServices;
        Engine::Renderer::RegisterExternalCpuMeshProvider(
            kProceduralProviderId,
            [](ECS::World& world,
               ECS::EntityHandle entity,
               Engine::Renderer::ExternalProceduralMeshInfo& outInfo) -> bool {
                return Engine::Renderer::ProceduralMeshInstanceService::Get().ResolveExternalMesh(
                    kProceduralProviderId, world, entity, outInfo);
            });
        Engine::Renderer::RegisterExternalSurfaceBlendInstanceProvider(
            kProceduralProviderId,
            [](ECS::World& world,
               std::vector<Engine::Renderer::ExternalSurfaceBlendInstance>& outInstances) {
                Engine::Renderer::ProceduralMeshInstanceService::Get().CollectSurfaceBlendInstances(
                    kProceduralProviderId, world, outInstances);
            });
    }

    void OnRuntimeShutdown() override
    {
        Engine::Renderer::UnregisterExternalCpuMeshProvider(kProceduralProviderId);
        Engine::Renderer::UnregisterExternalSurfaceBlendInstanceProvider(kProceduralProviderId);
        m_RemoveHooks.Clear();
        Engine::Renderer::ProceduralMeshInstanceService::Get().ReleaseProvider(
            kProceduralProviderId, g_RenderServices);
        g_RenderServices = nullptr;
    }

private:
    FlatMap<std::uint64_t, ScopedSubscription> m_RemoveHooks;
};

HydrologyRiversEnginePlugin& GetPlugin()
{
    static HydrologyRiversEnginePlugin plugin;
    return plugin;
}

struct HydrologyRiversRuntimeRegistrar
{
    HydrologyRiversRuntimeRegistrar()
    {
        Plugins::EnginePluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

HydrologyRiversRuntimeRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::HydrologyRivers
