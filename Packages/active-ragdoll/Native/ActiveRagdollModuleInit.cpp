#include "ActiveRagdollComponent.h"
#include "ActiveRagdollSceneSchema.h"

#include "ECS/Component/ComponentFactory.h"
#include "ECS/Component/ComponentRegistry.h"
#include "PluginAPI/EnginePlugin.h"

#include <type_traits>

namespace GameEngine::ActiveRagdoll
{
namespace
{

class ActiveRagdollEnginePlugin final : public Plugins::IEnginePlugin
{
  public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor descriptor{
            "active-ragdoll", "Active Ragdoll", "0.1.0", true};
        return descriptor;
    }

    void RegisterEngineComponents() override
    {
        ECS::ComponentRegistry::RegisterComponent<Components::ActiveRagdoll>("ActiveRagdoll");
        static_assert(std::is_trivially_copyable_v<Components::ActiveRagdoll>,
                      "ActiveRagdoll default-bytes creator requires a trivially copyable component");
        const Components::ActiveRagdoll defaults{};
        ECS::ComponentFactory::RegisterDefaultBytes(
            ECS::GetComponentTypeId<Components::ActiveRagdoll>(), &defaults, sizeof(defaults), /*addable=*/true);
    }

    void RegisterSceneSchemas() override
    {
        RegisterActiveRagdollSceneSchemas();
    }
};

ActiveRagdollEnginePlugin& GetPlugin()
{
    static ActiveRagdollEnginePlugin plugin;
    return plugin;
}

struct ActiveRagdollModuleRegistrar
{
    ActiveRagdollModuleRegistrar()
    {
        Plugins::EnginePluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

ActiveRagdollModuleRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::ActiveRagdoll
