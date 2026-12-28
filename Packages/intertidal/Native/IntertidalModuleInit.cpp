#include "IntertidalComponent.h"
#include "IntertidalSceneSchema.h"
#include "IntertidalSystem.h"

#include "ECS/Component/ComponentFactory.h"
#include "ECS/Component/ComponentRegistry.h"
#include "ECS/SystemScheduling.h"
#include "PluginAPI/EnginePlugin.h"

#include <type_traits>

namespace GameEngine::Intertidal
{
namespace
{

class IntertidalEnginePlugin final : public Plugins::IEnginePlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "intertidal",
            "Intertidal Water",
            "0.1.0",
            true};
        return kDescriptor;
    }

    void RegisterEngineComponents() override
    {
        ECS::ComponentRegistry::RegisterComponent<Components::IntertidalWater>("IntertidalWater");
        static_assert(std::is_trivially_copyable_v<Components::IntertidalWater>,
                      "IntertidalWater default-bytes creator requires a trivially copyable component");
        const Components::IntertidalWater defaults{};
        ECS::ComponentFactory::RegisterDefaultBytes(
            ECS::GetComponentTypeId<Components::IntertidalWater>(),
            &defaults,
            sizeof(defaults),
            /*addable=*/true);
    }

    void RegisterSceneSchemas() override
    {
        RegisterIntertidalSceneSchemas();
    }

    void AddSystemsToSchedule(ECS::SystemScheduleBuilder& builder,
                              Plugins::EnginePluginContext& context) override
    {
        builder.Add<IntertidalSystem>("IntertidalWater", ECS::SystemPhase::Extraction, 0,
                                      {"TransformHierarchy"}, context.RenderServices);
    }
};

IntertidalEnginePlugin& GetPlugin()
{
    static IntertidalEnginePlugin plugin;
    return plugin;
}

struct IntertidalModuleRegistrar
{
    IntertidalModuleRegistrar()
    {
        Plugins::EnginePluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

IntertidalModuleRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::Intertidal
