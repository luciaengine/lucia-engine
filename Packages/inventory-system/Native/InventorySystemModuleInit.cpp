#include "PluginAPI/EnginePlugin.h"

namespace GameEngine::InventorySystem
{
namespace
{

class InventorySystemEnginePlugin final : public Plugins::IEnginePlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "inventory-system",
            "Inventory System",
            "0.1.0",
            true};
        return kDescriptor;
    }
};

InventorySystemEnginePlugin& GetPlugin()
{
    static InventorySystemEnginePlugin plugin;
    return plugin;
}

struct InventorySystemRuntimeRegistrar
{
    InventorySystemRuntimeRegistrar()
    {
        Plugins::EnginePluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

InventorySystemRuntimeRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::InventorySystem
