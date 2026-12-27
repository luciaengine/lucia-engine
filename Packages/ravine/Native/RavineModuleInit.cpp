#include "RavineComponent.h"
#include "RavineSceneSchema.h"
#include "RavineSystem.h"

#include "ECS/Component/ComponentFactory.h"
#include "ECS/Component/ComponentRegistry.h"
#include "ECS/SystemScheduling.h"
#include "PluginAPI/EnginePlugin.h"

#include <type_traits>

namespace GameEngine::Ravine
{
namespace
{

class RavineEnginePlugin final : public Plugins::IEnginePlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "ravine",
            "Ravine Procedural Gorge",
            "0.1.0",
            true};
        return kDescriptor;
    }

    void RegisterEngineComponents() override
    {
        ECS::ComponentRegistry::RegisterComponent<Components::RavineGorge>("RavineGorge");
        static_assert(std::is_trivially_copyable_v<Components::RavineGorge>,
                      "RavineGorge default-bytes creator requires a trivially copyable component");
        const Components::RavineGorge defaults{};
        ECS::ComponentFactory::RegisterDefaultBytes(
            ECS::GetComponentTypeId<Components::RavineGorge>(),
            &defaults,
            sizeof(defaults),
            /*addable=*/true);

        ECS::ComponentRegistry::RegisterComponent<Components::RavineGorgeStatus>("RavineGorgeStatus");
        static_assert(std::is_trivially_copyable_v<Components::RavineGorgeStatus>,
                      "RavineGorgeStatus default-bytes creator requires a trivially copyable component");
        const Components::RavineGorgeStatus statusDefaults{};
        ECS::ComponentFactory::RegisterDefaultBytes(
            ECS::GetComponentTypeId<Components::RavineGorgeStatus>(),
            &statusDefaults,
            sizeof(statusDefaults),
            /*addable=*/false);
    }

    void RegisterSceneSchemas() override
    {
        RegisterRavineSceneSchemas();
    }

    void AddSystemsToSchedule(ECS::SystemScheduleBuilder& builder,
                              Plugins::EnginePluginContext& context) override
    {
        builder.Add<RavineSystem>("RavineGorge", ECS::SystemPhase::Early, 0, {},
                                  context.RenderServices);
    }
};

RavineEnginePlugin& GetPlugin()
{
    static RavineEnginePlugin plugin;
    return plugin;
}

struct RavineModuleRegistrar
{
    RavineModuleRegistrar()
    {
        Plugins::EnginePluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

RavineModuleRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::Ravine
