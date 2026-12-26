#include "ECS/Component/ComponentFactory.h"
#include "ECS/Component/ComponentRegistry.h"
#include "InventorySystemComponent.h"
#include "InventorySystemSceneSchema.h"
#include "PluginAPI/EnginePlugin.h"

#include <type_traits>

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

    void RegisterEngineComponents() override
    {
        ECS::ComponentRegistry::RegisterComponent<Components::InventorySystem>("InventorySystem");
        static_assert(std::is_trivially_copyable_v<Components::InventorySystem>,
                      "InventorySystem default-bytes creator requires a trivially copyable component");
        const Components::InventorySystem defaults{};
        ECS::ComponentFactory::RegisterDefaultBytes(
            ECS::GetComponentTypeId<Components::InventorySystem>(), &defaults, sizeof(defaults), /*addable=*/true);
    }

    void RegisterSceneSchemas() override
    {
        RegisterInventorySystemSceneSchemas();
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
