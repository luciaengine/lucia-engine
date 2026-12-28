#include "ECS/Component/ComponentFactory.h"
#include "ECS/Component/ComponentRegistry.h"
#include "ECS/World.h"
#include "ECS/World.h"
#include "ECS/ECSTemplates.h"
#include "InventoryRuntimeSystem.h"
#include "InventorySystemComponent.h"
#include "InventorySystemSceneSchema.h"
#include "PluginAPI/EnginePlugin.h"
#include "Types/FlatMap.h"
#include "Types/ScopedSubscription.h"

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

    void RegisterWorldHooks(ECS::World& world) override
    {
        const std::uint64_t worldId = world.GetWorldId();
        InventoryRuntimeSystem::SetActiveHookWorldId(worldId);
        m_AddHooks.InsertOrAssign(
            worldId,
            world.SubscribeOnAdd<Components::InventorySystem>(&InventoryRuntimeSystem::OnEntityAdded));
        m_RemoveHooks.InsertOrAssign(
            worldId,
            world.SubscribeOnRemove<Components::InventorySystem>(&InventoryRuntimeSystem::OnEntityRemoved));
    }

    void OnRuntimeShutdown() override
    {
        m_AddHooks.Clear();
        m_RemoveHooks.Clear();
        InventoryRuntimeSystem::ReleaseAll();
    }

private:
    FlatMap<std::uint64_t, ScopedSubscription> m_AddHooks;
    FlatMap<std::uint64_t, ScopedSubscription> m_RemoveHooks;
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
