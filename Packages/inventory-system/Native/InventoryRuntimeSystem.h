#pragma once

#include "InventorySystem.h"

#include <cstdint>
#include <string_view>

namespace GameEngine::Components
{
struct InventorySystem;
}

namespace GameEngine::ECS
{
class World;
struct EntityHandle;
}

namespace GameEngine::InventorySystem
{

// Runtime store maintaining per-entity GridInventory + EquipmentSlots instances
// keyed by (worldId, entityBits) and synchronized via ECS OnAdd/OnRemove hooks.
class InventoryRuntimeSystem
{
public:
    // Shared prototype registry (pre-populated with default item prototypes).
    static ItemPrototypeRegistry& GetPrototypeRegistry();

    // Hook bridge used by InventorySystemModuleInit::RegisterWorldHooks.
    static void SetActiveHookWorldId(std::uint64_t worldId);
    static void ClearActiveHookWorldId(std::uint64_t worldId);
    static void OnEntityAdded(ECS::EntityHandle entity, Components::InventorySystem& comp);
    static void OnEntityRemoved(const ECS::World& world,
                                ECS::EntityHandle entity,
                                Components::InventorySystem& comp);

    // Ensures an entity's GridInventory and EquipmentSlots are initialized from its component.
    static void EnsureInitialized(const ECS::World& world,
                                  ECS::EntityHandle entity,
                                  const Components::InventorySystem& comp);
    static void EnsureInitialized(std::uint64_t worldId,
                                  std::uint64_t entityBits,
                                  const Components::InventorySystem& comp);

    // Runtime API keyed by (worldId, entityBits).
    static InventoryResult AddItem(std::uint64_t worldId,
                                   std::uint64_t entityBits,
                                   std::string_view prototypeId,
                                   std::int32_t quantity,
                                   std::uint64_t& outInstanceId,
                                   const ItemInstanceOverrides& overrides = {});
    static InventoryResult RemoveItem(std::uint64_t worldId,
                                      std::uint64_t entityBits,
                                      std::uint64_t instanceId,
                                      ItemInstance* outRemoved = nullptr);
    static InventoryResult EquipItem(std::uint64_t worldId,
                                     std::uint64_t entityBits,
                                     std::string_view slotId,
                                     std::uint64_t instanceId);
    static InventoryResult UnequipItem(std::uint64_t worldId,
                                       std::uint64_t entityBits,
                                       std::string_view slotId);
    static InventoryResult TransferItem(std::uint64_t worldId,
                                        std::uint64_t sourceEntityBits,
                                        std::uint64_t targetEntityBits,
                                        std::uint64_t instanceId);
    static float GetTotalWeight(std::uint64_t worldId, std::uint64_t entityBits);
    static std::size_t GetGridItemCount(std::uint64_t worldId, std::uint64_t entityBits);
    static bool HasEquippedItem(std::uint64_t worldId, std::uint64_t entityBits, std::string_view slotId);
    static bool HasEntity(std::uint64_t worldId, std::uint64_t entityBits);
    static void ReleaseEntity(std::uint64_t worldId, std::uint64_t entityBits);
    static void ReleaseAll();

    // Convenience ECS handle overloads (auto-initialize from live component if present).
    static InventoryResult AddItem(const ECS::World& world,
                                   ECS::EntityHandle entity,
                                   std::string_view prototypeId,
                                   std::int32_t quantity,
                                   std::uint64_t& outInstanceId,
                                   const ItemInstanceOverrides& overrides = {});
    static InventoryResult RemoveItem(const ECS::World& world,
                                      ECS::EntityHandle entity,
                                      std::uint64_t instanceId,
                                      ItemInstance* outRemoved = nullptr);
    static InventoryResult EquipItem(const ECS::World& world,
                                     ECS::EntityHandle entity,
                                     std::string_view slotId,
                                     std::uint64_t instanceId);
    static InventoryResult UnequipItem(const ECS::World& world,
                                       ECS::EntityHandle entity,
                                       std::string_view slotId);
    static InventoryResult TransferItem(const ECS::World& world,
                                        ECS::EntityHandle sourceEntity,
                                        ECS::EntityHandle targetEntity,
                                        std::uint64_t instanceId);
    static float GetTotalWeight(const ECS::World& world, ECS::EntityHandle entity);
    static void ReleaseEntity(const ECS::World& world, ECS::EntityHandle entity);
};

} // namespace GameEngine::InventorySystem
