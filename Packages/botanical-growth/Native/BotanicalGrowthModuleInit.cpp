#include "BotanicalGrowthComponent.h"
#include "BotanicalGrowthExtractionSystem.h"
#include "BotanicalGrowthMeshBuilder.h"
#include "BotanicalGrowthSceneSchema.h"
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

namespace GameEngine::BotanicalGrowth
{
namespace
{

Engine::Renderer::RenderServices* g_RenderServices = nullptr;

void ReleaseOnRemove(const ECS::World& world, ECS::EntityHandle entity, Components::BotanicalGrowth& /*comp*/)
{
    Engine::Renderer::ProceduralMeshInstanceService::Get().ReleaseEntity(
        kProceduralProviderId, world.GetWorldId(), entity, g_RenderServices);
}

class BotanicalGrowthEnginePlugin final : public Plugins::IEnginePlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "botanical-growth",
            "Botanical Growth",
            "0.1.0",
            true};
        return kDescriptor;
    }

    void RegisterEngineComponents() override
    {
        ECS::ComponentRegistry::RegisterComponent<Components::BotanicalGrowth>("BotanicalGrowth");
        static_assert(std::is_trivially_copyable_v<Components::BotanicalGrowth>,
                      "BotanicalGrowth default-bytes creator requires a trivially copyable component");
        const Components::BotanicalGrowth defaults{};
        ECS::ComponentFactory::RegisterDefaultBytes(
            ECS::GetComponentTypeId<Components::BotanicalGrowth>(),
            &defaults,
            sizeof(defaults),
            /*addable=*/true);
    }

    void RegisterSceneSchemas() override
    {
        RegisterBotanicalGrowthSceneSchemas();
    }

    void RegisterWorldHooks(ECS::World& world) override
    {
        m_RemoveHooks.InsertOrAssign(
            world.GetWorldId(),
            world.SubscribeOnRemove<Components::BotanicalGrowth>(&ReleaseOnRemove));
    }

    void AddSystemsToSchedule(ECS::SystemScheduleBuilder& builder,
                              Plugins::EnginePluginContext& context) override
    {
        builder.Add<BotanicalGrowthExtractionSystem>(
            "BotanicalGrowthExtraction",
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

BotanicalGrowthEnginePlugin& GetPlugin()
{
    static BotanicalGrowthEnginePlugin plugin;
    return plugin;
}

struct BotanicalGrowthRuntimeRegistrar
{
    BotanicalGrowthRuntimeRegistrar()
    {
        Plugins::EnginePluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

BotanicalGrowthRuntimeRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::BotanicalGrowth
