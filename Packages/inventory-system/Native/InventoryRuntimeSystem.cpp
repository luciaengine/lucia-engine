#include "InventoryRuntimeSystem.h"

#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "InventorySystemComponent.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <mutex>
#include <unordered_map>

namespace GameEngine::InventorySystem
{
namespace
{

constexpr float kUnboundedMaxWeight = 1.0e9f;

struct EntityKey
{
    std::uint64_t WorldId = 0;
    std::uint64_t EntityBits = 0;

    bool operator==(const EntityKey& other) const = default;
};

struct EntityKeyHash
{
    std::size_t operator()(const EntityKey& k) const noexcept
    {
        std::uint64_t h = Hashing::HashCombine(Hashing::kFnv1a64OffsetBasis, k.WorldId);
        h = Hashing::HashCombine(h, k.EntityBits);
        return static_cast<std::size_t>(h);
    }
};

struct EntityInventoryState
{
    GridInventory Grid;
    EquipmentSlots Equipment;
    std::int32_t MaxStackOverride = 0;
    bool AllowRotation = true;
    bool EnforceWeightLimit = true;

    EntityInventoryState(std::int32_t width, std::int32_t height, float maxWeight)
        : Grid(width, height, maxWeight)
    {
    }
};

struct RuntimeStore
{
    std::mutex Mutex;
    std::uint64_t ActiveHookWorldId = 0;
    bool PrototypesInitialized = false;
    ItemPrototypeRegistry Prototypes;
    std::unordered_map<EntityKey, std::unique_ptr<EntityInventoryState>, EntityKeyHash> Entities;

    void EnsurePrototypesLocked()
    {
        if (!PrototypesInitialized)
        {
            Prototypes.RegisterDefaults();
            PrototypesInitialized = true;
        }
    }
};

RuntimeStore& GetStore()
{
    static RuntimeStore s_Store;
    return s_Store;
}

void DefineSlotIfEnabled(EquipmentSlots& slots,
                         bool enabled,
                         const char* id,
                         const char* name,
                         const char* tag)
{
    if (!enabled)
        return;
    EquipmentSlotDefinition def;
    def.SlotId = id;
    def.DisplayName = name;
    def.AcceptedTags.Insert(tag);
    slots.DefineSlot(std::move(def));
}

std::unique_ptr<EntityInventoryState> BuildStateFromComponent(
    const Components::InventorySystem& comp,
    const ItemPrototypeRegistry& registry)
{
    const std::int32_t width = std::max<std::int32_t>(1, comp.GridWidth);
    const std::int32_t height = std::max<std::int32_t>(1, comp.GridHeight);
    const float sanitizedWeight = (std::isfinite(comp.MaxWeight) && comp.MaxWeight >= 0.0f)
        ? comp.MaxWeight
        : 25.0f;
    const float maxWeight = comp.EnforceWeightLimit ? sanitizedWeight : kUnboundedMaxWeight;

    auto state = std::make_unique<EntityInventoryState>(width, height, maxWeight);
    state->MaxStackOverride = std::max<std::int32_t>(0, comp.MaxStackOverride);
    state->AllowRotation = comp.AllowRotation;
    state->EnforceWeightLimit = comp.EnforceWeightLimit;

    DefineSlotIfEnabled(state->Equipment, comp.HasPrimarySlot, "primary", "Primary", "primary");
    DefineSlotIfEnabled(state->Equipment, comp.HasSecondarySlot, "secondary", "Secondary", "secondary");
    DefineSlotIfEnabled(state->Equipment, comp.HasTorsoSlot, "torso", "Torso", "torso");
    DefineSlotIfEnabled(state->Equipment, comp.HasUtilitySlot, "utility", "Utility", "utility");
    DefineSlotIfEnabled(state->Equipment, comp.HasOpticSlot, "optic", "Optic", "optic");

    if (comp.SeedDefaultLoadout)
    {
        std::string_view protoId = ReadFixedString(comp.DefaultPrototypeId, sizeof(comp.DefaultPrototypeId));
        if (protoId.empty() || !registry.Find(protoId))
            protoId = "field-kit";
        if (registry.Find(protoId))
        {
            ItemInstanceOverrides overrides;
            if (state->MaxStackOverride > 0)
                overrides.MaxStackSize = state->MaxStackOverride;
            std::uint64_t seededId = 0;
            (void)state->Grid.AutoPlaceNewItem(
                registry, protoId, 1, state->AllowRotation, seededId, overrides);
        }
    }

    return state;
}

void EnsureFromWorldLocked(RuntimeStore& store,
                           const ECS::World& world,
                           ECS::EntityHandle entity)
{
    const EntityKey key{world.GetWorldId(), entity.Bits()};
    if (store.Entities.find(key) != store.Entities.end())
        return;
    if (const auto* comp = world.GetComponent<Components::InventorySystem>(entity))
    {
        store.EnsurePrototypesLocked();
        store.Entities.emplace(key, BuildStateFromComponent(*comp, store.Prototypes));
    }
}

} // namespace

ItemPrototypeRegistry& InventoryRuntimeSystem::GetPrototypeRegistry()
{
    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);
    store.EnsurePrototypesLocked();
    return store.Prototypes;
}

void InventoryRuntimeSystem::SetActiveHookWorldId(std::uint64_t worldId)
{
    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);
    store.ActiveHookWorldId = worldId;
}

void InventoryRuntimeSystem::ClearActiveHookWorldId(std::uint64_t worldId)
{
    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);
    if (store.ActiveHookWorldId == worldId)
        store.ActiveHookWorldId = 0;
}

void InventoryRuntimeSystem::OnEntityAdded(ECS::EntityHandle entity,
                                           Components::InventorySystem& comp)
{
    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);
    if (store.ActiveHookWorldId == 0 || !entity.IsValid())
        return;
    store.EnsurePrototypesLocked();
    const EntityKey key{store.ActiveHookWorldId, entity.Bits()};
    if (store.Entities.find(key) == store.Entities.end())
        store.Entities.emplace(key, BuildStateFromComponent(comp, store.Prototypes));
}

void InventoryRuntimeSystem::OnEntityRemoved(const ECS::World& world,
                                             ECS::EntityHandle entity,
                                             Components::InventorySystem& /*comp*/)
{
    ReleaseEntity(world.GetWorldId(), entity.Bits());
}

void InventoryRuntimeSystem::EnsureInitialized(const ECS::World& world,
                                               ECS::EntityHandle entity,
                                               const Components::InventorySystem& comp)
{
    EnsureInitialized(world.GetWorldId(), entity.Bits(), comp);
}

void InventoryRuntimeSystem::EnsureInitialized(std::uint64_t worldId,
                                               std::uint64_t entityBits,
                                               const Components::InventorySystem& comp)
{
    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);
    store.EnsurePrototypesLocked();
    const EntityKey key{worldId, entityBits};
    if (store.Entities.find(key) == store.Entities.end())
        store.Entities.emplace(key, BuildStateFromComponent(comp, store.Prototypes));
}

InventoryResult InventoryRuntimeSystem::AddItem(std::uint64_t worldId,
                                                std::uint64_t entityBits,
                                                std::string_view prototypeId,
                                                std::int32_t quantity,
                                                std::uint64_t& outInstanceId,
                                                const ItemInstanceOverrides& overrides)
{
    outInstanceId = 0;
    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);
    store.EnsurePrototypesLocked();
    const auto it = store.Entities.find(EntityKey{worldId, entityBits});
    if (it == store.Entities.end())
        return InventoryResult::InvalidArgument;

    ItemInstanceOverrides effectiveOverrides = overrides;
    if (!effectiveOverrides.MaxStackSize.has_value() && it->second->MaxStackOverride > 0)
        effectiveOverrides.MaxStackSize = it->second->MaxStackOverride;

    return it->second->Grid.AutoPlaceNewItem(
        store.Prototypes,
        prototypeId,
        quantity,
        it->second->AllowRotation,
        outInstanceId,
        effectiveOverrides);
}

InventoryResult InventoryRuntimeSystem::RemoveItem(std::uint64_t worldId,
                                                   std::uint64_t entityBits,
                                                   std::uint64_t instanceId,
                                                   ItemInstance* outRemoved)
{
    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);
    const auto it = store.Entities.find(EntityKey{worldId, entityBits});
    if (it == store.Entities.end())
        return InventoryResult::InvalidArgument;
    return it->second->Grid.RemoveItem(instanceId, outRemoved);
}

InventoryResult InventoryRuntimeSystem::EquipItem(std::uint64_t worldId,
                                                  std::uint64_t entityBits,
                                                  std::string_view slotId,
                                                  std::uint64_t instanceId)
{
    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);
    store.EnsurePrototypesLocked();
    const auto it = store.Entities.find(EntityKey{worldId, entityBits});
    if (it == store.Entities.end())
        return InventoryResult::InvalidArgument;
    return it->second->Equipment.EquipFromGrid(
        store.Prototypes, slotId, it->second->Grid, instanceId);
}

InventoryResult InventoryRuntimeSystem::UnequipItem(std::uint64_t worldId,
                                                    std::uint64_t entityBits,
                                                    std::string_view slotId)
{
    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);
    store.EnsurePrototypesLocked();
    const auto it = store.Entities.find(EntityKey{worldId, entityBits});
    if (it == store.Entities.end())
        return InventoryResult::InvalidArgument;
    return it->second->Equipment.UnequipToGrid(
        store.Prototypes, slotId, it->second->Grid, it->second->AllowRotation);
}

InventoryResult InventoryRuntimeSystem::TransferItem(std::uint64_t worldId,
                                                     std::uint64_t sourceEntityBits,
                                                     std::uint64_t targetEntityBits,
                                                     std::uint64_t instanceId)
{
    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);
    store.EnsurePrototypesLocked();
    const auto srcIt = store.Entities.find(EntityKey{worldId, sourceEntityBits});
    const auto dstIt = store.Entities.find(EntityKey{worldId, targetEntityBits});
    if (srcIt == store.Entities.end() || dstIt == store.Entities.end())
        return InventoryResult::InvalidArgument;
    return srcIt->second->Grid.AutoTransferItemTo(
        store.Prototypes,
        instanceId,
        dstIt->second->Grid,
        dstIt->second->AllowRotation);
}

float InventoryRuntimeSystem::GetTotalWeight(std::uint64_t worldId, std::uint64_t entityBits)
{
    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);
    store.EnsurePrototypesLocked();
    const auto it = store.Entities.find(EntityKey{worldId, entityBits});
    if (it == store.Entities.end())
        return 0.0f;

    float total = it->second->Grid.GetCurrentWeight(store.Prototypes);
    for (const EquipmentSlotSnapshot& slot : it->second->Equipment.ListSlots())
    {
        if (slot.Equipped.has_value())
            total += slot.Equipped->ResolveTotalWeight(store.Prototypes);
    }
    return total;
}

std::size_t InventoryRuntimeSystem::GetGridItemCount(std::uint64_t worldId,
                                                     std::uint64_t entityBits)
{
    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);
    const auto it = store.Entities.find(EntityKey{worldId, entityBits});
    if (it == store.Entities.end())
        return 0u;
    return it->second->Grid.GetItemCount();
}

bool InventoryRuntimeSystem::HasEquippedItem(std::uint64_t worldId,
                                             std::uint64_t entityBits,
                                             std::string_view slotId)
{
    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);
    const auto it = store.Entities.find(EntityKey{worldId, entityBits});
    if (it == store.Entities.end())
        return false;
    return it->second->Equipment.GetEquipped(slotId) != nullptr;
}

bool InventoryRuntimeSystem::HasEntity(std::uint64_t worldId, std::uint64_t entityBits)
{
    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);
    return store.Entities.find(EntityKey{worldId, entityBits}) != store.Entities.end();
}

void InventoryRuntimeSystem::ReleaseEntity(std::uint64_t worldId, std::uint64_t entityBits)
{
    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);
    store.Entities.erase(EntityKey{worldId, entityBits});
}

void InventoryRuntimeSystem::ReleaseAll()
{
    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);
    store.Entities.clear();
    store.ActiveHookWorldId = 0;
}

InventoryResult InventoryRuntimeSystem::AddItem(const ECS::World& world,
                                                ECS::EntityHandle entity,
                                                std::string_view prototypeId,
                                                std::int32_t quantity,
                                                std::uint64_t& outInstanceId,
                                                const ItemInstanceOverrides& overrides)
{
    {
        auto& store = GetStore();
        std::lock_guard<std::mutex> lock(store.Mutex);
        EnsureFromWorldLocked(store, world, entity);
    }
    return AddItem(world.GetWorldId(), entity.Bits(), prototypeId, quantity, outInstanceId, overrides);
}

InventoryResult InventoryRuntimeSystem::RemoveItem(const ECS::World& world,
                                                   ECS::EntityHandle entity,
                                                   std::uint64_t instanceId,
                                                   ItemInstance* outRemoved)
{
    return RemoveItem(world.GetWorldId(), entity.Bits(), instanceId, outRemoved);
}

InventoryResult InventoryRuntimeSystem::EquipItem(const ECS::World& world,
                                                  ECS::EntityHandle entity,
                                                  std::string_view slotId,
                                                  std::uint64_t instanceId)
{
    {
        auto& store = GetStore();
        std::lock_guard<std::mutex> lock(store.Mutex);
        EnsureFromWorldLocked(store, world, entity);
    }
    return EquipItem(world.GetWorldId(), entity.Bits(), slotId, instanceId);
}

InventoryResult InventoryRuntimeSystem::UnequipItem(const ECS::World& world,
                                                    ECS::EntityHandle entity,
                                                    std::string_view slotId)
{
    return UnequipItem(world.GetWorldId(), entity.Bits(), slotId);
}

InventoryResult InventoryRuntimeSystem::TransferItem(const ECS::World& world,
                                                     ECS::EntityHandle sourceEntity,
                                                     ECS::EntityHandle targetEntity,
                                                     std::uint64_t instanceId)
{
    {
        auto& store = GetStore();
        std::lock_guard<std::mutex> lock(store.Mutex);
        EnsureFromWorldLocked(store, world, sourceEntity);
        EnsureFromWorldLocked(store, world, targetEntity);
    }
    return TransferItem(world.GetWorldId(), sourceEntity.Bits(), targetEntity.Bits(), instanceId);
}

float InventoryRuntimeSystem::GetTotalWeight(const ECS::World& world, ECS::EntityHandle entity)
{
    {
        auto& store = GetStore();
        std::lock_guard<std::mutex> lock(store.Mutex);
        EnsureFromWorldLocked(store, world, entity);
    }
    return GetTotalWeight(world.GetWorldId(), entity.Bits());
}

void InventoryRuntimeSystem::ReleaseEntity(const ECS::World& world, ECS::EntityHandle entity)
{
    ReleaseEntity(world.GetWorldId(), entity.Bits());
}

} // namespace GameEngine::InventorySystem
