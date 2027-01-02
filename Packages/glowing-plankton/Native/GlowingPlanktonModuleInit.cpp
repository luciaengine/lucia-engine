#include "GlowingPlanktonComponent.h"
#include "GlowingPlanktonSceneSchema.h"
#include "GlowingPlanktonService.h"
#include "GlowingPlanktonSystem.h"

#include "ECS/Component/ComponentFactory.h"
#include "ECS/Component/ComponentRegistry.h"
#include "ECS/SystemScheduling.h"
#include "PluginAPI/EnginePlugin.h"

#include <type_traits>

namespace GameEngine::GlowingPlankton
{
namespace
{

class GlowingPlanktonEnginePlugin final : public IGlowingPlanktonService
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "glowing-plankton",
            "Glowing Plankton",
            "0.1.0",
            true};
        return kDescriptor;
    }

    void RegisterEngineComponents() override
    {
        ECS::ComponentRegistry::RegisterComponent<Components::GlowingPlankton>("GlowingPlankton");
        static_assert(std::is_trivially_copyable_v<Components::GlowingPlankton>,
                      "GlowingPlankton default-bytes creator requires a trivially copyable component");
        const Components::GlowingPlankton defaults{};
        ECS::ComponentFactory::RegisterDefaultBytes(
            ECS::GetComponentTypeId<Components::GlowingPlankton>(),
            &defaults,
            sizeof(defaults),
            /*addable=*/true);
    }

    void RegisterSceneSchemas() override
    {
        RegisterGlowingPlanktonSceneSchemas();
    }

    void AddSystemsToSchedule(ECS::SystemScheduleBuilder& builder,
                              Plugins::EnginePluginContext& context) override
    {
        builder.Add<GlowingPlanktonSystem>("GlowingPlankton", ECS::SystemPhase::Extraction, 0,
                                           {"TransformHierarchy"}, context.RenderServices);
    }

    void SetInteractivePointer(std::uint64_t worldId, std::uint64_t entityKey,
                               std::uint64_t pointerId, float x, float z, float camDist, bool down) override
    {
        RuntimeSetPointer(worldId, entityKey, pointerId, x, z, camDist, down);
    }

    void ReleaseInteractivePointer(std::uint64_t worldId, std::uint64_t entityKey,
                                   std::uint64_t pointerId) override
    {
        RuntimeReleasePointer(worldId, entityKey, pointerId);
    }

    void TriggerSplash(std::uint64_t worldId, std::uint64_t entityKey,
                       float x, float z, float strength) override
    {
        RuntimeTriggerSplash(worldId, entityKey, x, z, strength);
    }

    void TriggerRandomSplash(std::uint64_t worldId, std::uint64_t entityKey) override
    {
        RuntimeTriggerRandomSplash(worldId, entityKey);
    }

    void TriggerDemoSwirl(std::uint64_t worldId, std::uint64_t entityKey) override
    {
        RuntimeTriggerDemoSwirl(worldId, entityKey);
    }

    bool GetTelemetry(std::uint64_t worldId, std::uint64_t entityKey,
                      PlanktonTelemetry& outTelemetry) const override
    {
        return RuntimeGetTelemetry(worldId, entityKey, outTelemetry);
    }
};

GlowingPlanktonEnginePlugin& GetPlugin()
{
    static GlowingPlanktonEnginePlugin plugin;
    return plugin;
}

struct GlowingPlanktonModuleRegistrar
{
    GlowingPlanktonModuleRegistrar()
    {
        Plugins::EnginePluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

GlowingPlanktonModuleRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::GlowingPlankton
