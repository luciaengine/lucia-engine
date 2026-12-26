#include "ECS/Component/ComponentFactory.h"
#include "ECS/Component/ComponentRegistry.h"
#include "HydrologyRiversComponent.h"
#include "HydrologyRiversSceneSchema.h"
#include "PluginAPI/EnginePlugin.h"

#include <type_traits>

namespace GameEngine::HydrologyRivers
{
namespace
{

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
