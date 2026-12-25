#include "PluginAPI/EnginePlugin.h"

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
