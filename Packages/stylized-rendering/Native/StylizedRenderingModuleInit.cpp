#include "ECS/Component/ComponentFactory.h"
#include "ECS/Component/ComponentRegistry.h"
#include "ECS/SystemScheduling.h"
#include "ECS/World.h"
#include "PluginAPI/EnginePlugin.h"
#include "StylizedRenderingComponent.h"
#include "StylizedRenderingRuntime.h"
#include "StylizedRenderingSceneSchema.h"
#include "Types/FlatMap.h"
#include "Types/ScopedSubscription.h"

#include <type_traits>

namespace GameEngine::StylizedRendering
{
namespace
{

void ClearOnRemove(const ECS::World& world, ECS::EntityHandle entity, Components::StylizedRendering& /*comp*/)
{
    StylizedRenderingProfileService::Get().ClearIfEntity(world.GetWorldId(), entity);
}

class StylizedRenderingEnginePlugin final : public Plugins::IEnginePlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "stylized-rendering",
            "Stylized Rendering",
            "0.1.0",
            true};
        return kDescriptor;
    }

    void RegisterEngineComponents() override
    {
        ECS::ComponentRegistry::RegisterComponent<Components::StylizedRendering>("StylizedRendering");
        static_assert(std::is_trivially_copyable_v<Components::StylizedRendering>,
                      "StylizedRendering default-bytes creator requires a trivially copyable component");
        const Components::StylizedRendering defaults{};
        ECS::ComponentFactory::RegisterDefaultBytes(
            ECS::GetComponentTypeId<Components::StylizedRendering>(), &defaults, sizeof(defaults), /*addable=*/true);
    }

    void RegisterSceneSchemas() override
    {
        RegisterStylizedRenderingSceneSchemas();
    }

    void RegisterWorldHooks(ECS::World& world) override
    {
        m_RemoveHooks.InsertOrAssign(
            world.GetWorldId(),
            world.SubscribeOnRemove<Components::StylizedRendering>(&ClearOnRemove));
    }

    void AddSystemsToSchedule(ECS::SystemScheduleBuilder& builder,
                              Plugins::EnginePluginContext& /*context*/) override
    {
        builder.Add<StylizedRenderingExtractionSystem>(
            "StylizedRenderingExtraction",
            ECS::SystemPhase::Extraction,
            4);
    }

    void OnRuntimeShutdown() override
    {
        m_RemoveHooks.Clear();
        StylizedRenderingProfileService::Get().Clear();
    }

private:
    FlatMap<std::uint64_t, ScopedSubscription> m_RemoveHooks;
};

StylizedRenderingEnginePlugin& GetPlugin()
{
    static StylizedRenderingEnginePlugin plugin;
    return plugin;
}

struct StylizedRenderingRuntimeRegistrar
{
    StylizedRenderingRuntimeRegistrar()
    {
        Plugins::EnginePluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

StylizedRenderingRuntimeRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::StylizedRendering
