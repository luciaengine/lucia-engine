#include "ECS/Component/ComponentFactory.h"
#include "ECS/Component/ComponentRegistry.h"
#include "PluginAPI/EnginePlugin.h"
#include "StylizedRenderingComponent.h"
#include "StylizedRenderingSceneSchema.h"

#include <type_traits>

namespace GameEngine::StylizedRendering
{
namespace
{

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
