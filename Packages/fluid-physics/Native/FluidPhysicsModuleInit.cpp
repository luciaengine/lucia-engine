#include "ECS/Component/ComponentFactory.h"
#include "ECS/Component/ComponentRegistry.h"
#include "FluidPhysicsComponent.h"
#include "FluidPhysicsSceneSchema.h"
#include "PluginAPI/EnginePlugin.h"

#include <type_traits>

namespace GameEngine::FluidPhysics
{
namespace
{

class FluidPhysicsEnginePlugin final : public Plugins::IEnginePlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "fluid-physics",
            "Fluid & Granular Physics",
            "0.1.0",
            true};
        return kDescriptor;
    }

    void RegisterEngineComponents() override
    {
        ECS::ComponentRegistry::RegisterComponent<Components::FluidPhysics>("FluidPhysics");
        static_assert(std::is_trivially_copyable_v<Components::FluidPhysics>,
                      "FluidPhysics default-bytes creator requires a trivially copyable component");
        const Components::FluidPhysics defaults{};
        ECS::ComponentFactory::RegisterDefaultBytes(
            ECS::GetComponentTypeId<Components::FluidPhysics>(), &defaults, sizeof(defaults), /*addable=*/true);
    }

    void RegisterSceneSchemas() override
    {
        RegisterFluidPhysicsSceneSchemas();
    }
};

FluidPhysicsEnginePlugin& GetPlugin()
{
    static FluidPhysicsEnginePlugin s_Plugin;
    return s_Plugin;
}

struct FluidPhysicsModuleRegistrar
{
    FluidPhysicsModuleRegistrar()
    {
        Plugins::EnginePluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

FluidPhysicsModuleRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::FluidPhysics
