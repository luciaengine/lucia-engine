#pragma once

#include "Types/Color.h"
#include "Types/FlatMap.h"
#include "Types/FlatSet.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::InventorySystem
{

enum class InventoryResult : std::uint8_t
{
    Ok = 0,
    InvalidArgument,
    UnknownPrototype,
    ItemNotFound,
    OutOfBounds,
    CellOccupied,
    RotationNotAllowed,
    WeightLimitExceeded,
    StackLimitExceeded,
    SlotNotFound,
    SlotTagMismatch,
    SlotOccupied,
    NoSpaceAvailable,
    SnapshotInvalid
};

const char* InventoryResultLabel(InventoryResult result);

struct GridCoord
{
    std::int32_t X = 0;
    std::int32_t Y = 0;

    bool operator==(const GridCoord&) const = default;
};

struct GridSize
{
    std::int32_t Width = 1;
    std::int32_t Height = 1;

    bool IsValid() const { return Width > 0 && Height > 0; }
    GridSize Rotated(bool rotated) const { return rotated ? GridSize{Height, Width} : *this; }
    bool operator==(const GridSize&) const = default;
};

enum class ItemPropertyType : std::uint8_t
{
    String = 0,
    Int64,
    Float,
    Bool
};

struct ItemPropertyValue
{
    ItemPropertyType Type = ItemPropertyType::String;
    std::string StringValue;
    std::int64_t IntValue = 0;
    float FloatValue = 0.0f;
    bool BoolValue = false;

    static ItemPropertyValue FromString(std::string value);
    static ItemPropertyValue FromInt(std::int64_t value);
    static ItemPropertyValue FromFloat(float value);
    static ItemPropertyValue FromBool(bool value);

    bool operator==(const ItemPropertyValue& other) const;
};

struct ItemPrototype
{
    std::string Id;
    std::string DisplayName;
    GridSize Footprint{1, 1};
    bool Rotatable = true;
    float WeightPerUnit = 1.0f;
    std::int32_t MaxStackSize = 1;
    FlatSet<std::string> Tags;
    FlatMap<std::string, ItemPropertyValue> Properties;
    ColorLinear AccentColor{0.31f, 0.72f, 0.85f, 1.0f};
};

class ItemPrototypeRegistry
{
public:
    bool Register(ItemPrototype prototype);
    bool Unregister(std::string_view id);
    const ItemPrototype* Find(std::string_view id) const;
    std::vector<const ItemPrototype*> ListSorted() const;
    void Clear();
    std::size_t Size() const { return m_Prototypes.Size(); }
    void RegisterDefaults();

private:
    FlatMap<std::string, ItemPrototype> m_Prototypes;
};

struct ItemInstanceOverrides
{
    std::optional<std::string> DisplayName;
    std::optional<GridSize> Footprint;
    std::optional<bool> Rotatable;
    std::optional<float> WeightPerUnit;
    std::optional<std::int32_t> MaxStackSize;
    FlatSet<std::string> AddedTags;
    FlatSet<std::string> RemovedTags;
    FlatMap<std::string, ItemPropertyValue> Properties;
    FlatSet<std::string> RemovedProperties;
    std::optional<ColorLinear> AccentColor;

    bool IsEmpty() const;
    bool operator==(const ItemInstanceOverrides& other) const;
};

struct ItemInstance
{
    std::uint64_t InstanceId = 0;
    std::string PrototypeId;
    std::int32_t Quantity = 1;
    bool Rotated = false;
    ItemInstanceOverrides Overrides;

    std::string ResolveDisplayName(const ItemPrototypeRegistry& registry) const;
    GridSize ResolveBaseFootprint(const ItemPrototypeRegistry& registry) const;
    GridSize ResolveEffectiveFootprint(const ItemPrototypeRegistry& registry) const;
    bool ResolveRotatable(const ItemPrototypeRegistry& registry) const;
    float ResolveWeightPerUnit(const ItemPrototypeRegistry& registry) const;
    float ResolveTotalWeight(const ItemPrototypeRegistry& registry) const;
    std::int32_t ResolveMaxStackSize(const ItemPrototypeRegistry& registry) const;
    ColorLinear ResolveAccentColor(const ItemPrototypeRegistry& registry) const;
    bool HasTag(const ItemPrototypeRegistry& registry, std::string_view tag) const;
    FlatSet<std::string> ResolveTags(const ItemPrototypeRegistry& registry) const;
    std::optional<ItemPropertyValue> ResolveProperty(const ItemPrototypeRegistry& registry, std::string_view key) const;
    FlatMap<std::string, ItemPropertyValue> ResolveProperties(const ItemPrototypeRegistry& registry) const;
    bool CanStackWith(const ItemInstance& other, const ItemPrototypeRegistry& registry) const;

    bool operator==(const ItemInstance& other) const;
};

struct PlacedItem
{
    ItemInstance Item;
    GridCoord Origin{0, 0};

    bool operator==(const PlacedItem& other) const;
};

struct GridInventorySnapshot
{
    std::uint32_t Version = 1u;
    std::int32_t Width = 0;
    std::int32_t Height = 0;
    float MaxWeight = 0.0f;
    std::uint64_t NextInstanceId = 1u;
    std::vector<PlacedItem> Items;

    bool operator==(const GridInventorySnapshot& other) const;

    std::vector<std::uint8_t> EncodeBinary() const;
    static bool DecodeBinary(const std::vector<std::uint8_t>& bytes, GridInventorySnapshot& outSnapshot);
};

class GridInventory
{
public:
    GridInventory(std::int32_t width, std::int32_t height, float maxWeight = 100.0f);

    std::int32_t GetWidth() const { return m_Width; }
    std::int32_t GetHeight() const { return m_Height; }
    float GetMaxWeight() const { return m_MaxWeight; }
    void SetMaxWeight(float maxWeight);

    float GetCurrentWeight(const ItemPrototypeRegistry& registry) const;
    std::int32_t GetOccupiedCellCount() const;
    std::int32_t GetTotalCellCount() const { return m_Width * m_Height; }
    float GetOccupancyRatio() const;
    std::uint64_t GetCellOccupant(std::int32_t x, std::int32_t y) const;

    InventoryResult CanPlaceFootprint(GridCoord origin,
                                      GridSize size,
                                      std::uint64_t ignoreInstanceId = 0u) const;
    bool FindFirstFit(GridSize baseSize,
                      bool allowRotate,
                      GridCoord& outOrigin,
                      bool& outRotated) const;

    InventoryResult PlaceNewItem(const ItemPrototypeRegistry& registry,
                                 std::string_view prototypeId,
                                 std::int32_t quantity,
                                 GridCoord origin,
                                 bool rotated,
                                 std::uint64_t& outInstanceId,
                                 const ItemInstanceOverrides& overrides = {});
    InventoryResult AutoPlaceNewItem(const ItemPrototypeRegistry& registry,
                                     std::string_view prototypeId,
                                     std::int32_t quantity,
                                     bool allowRotate,
                                     std::uint64_t& outInstanceId,
                                     const ItemInstanceOverrides& overrides = {});
    InventoryResult PlaceExistingItem(const ItemPrototypeRegistry& registry,
                                      const ItemInstance& instance,
                                      GridCoord origin);
    InventoryResult AutoPlaceExistingItem(const ItemPrototypeRegistry& registry,
                                          ItemInstance instance,
                                          bool allowRotate,
                                          GridCoord* outOrigin = nullptr,
                                          bool* outRotated = nullptr);

    InventoryResult RemoveItem(std::uint64_t instanceId, ItemInstance* outRemoved = nullptr);
    InventoryResult MoveItem(const ItemPrototypeRegistry& registry,
                             std::uint64_t instanceId,
                             GridCoord newOrigin,
                             bool newRotated);
    InventoryResult RotateItem(const ItemPrototypeRegistry& registry, std::uint64_t instanceId);

    InventoryResult MergeStacks(const ItemPrototypeRegistry& registry,
                                std::uint64_t sourceInstanceId,
                                std::uint64_t targetInstanceId,
                                std::int32_t& outMovedAmount,
                                std::int32_t& outRemainder);
    InventoryResult SplitStack(const ItemPrototypeRegistry& registry,
                               std::uint64_t sourceInstanceId,
                               std::int32_t splitAmount,
                               GridCoord targetOrigin,
                               bool targetRotated,
                               std::uint64_t& outNewInstanceId);
    InventoryResult AutoSplitStack(const ItemPrototypeRegistry& registry,
                                   std::uint64_t sourceInstanceId,
                                   std::int32_t splitAmount,
                                   bool allowRotate,
                                   std::uint64_t& outNewInstanceId);

    InventoryResult SwapWithin(const ItemPrototypeRegistry& registry,
                               std::uint64_t firstInstanceId,
                               std::uint64_t secondInstanceId);
    InventoryResult AutoPack(const ItemPrototypeRegistry& registry, bool allowRotate = true);

    InventoryResult TransferItemTo(const ItemPrototypeRegistry& registry,
                                   std::uint64_t instanceId,
                                   GridInventory& target,
                                   GridCoord targetOrigin,
                                   bool targetRotated);
    InventoryResult AutoTransferItemTo(const ItemPrototypeRegistry& registry,
                                       std::uint64_t instanceId,
                                       GridInventory& target,
                                       bool allowRotate = true);
    InventoryResult SwapItemBetween(const ItemPrototypeRegistry& registry,
                                    std::uint64_t myInstanceId,
                                    GridInventory& other,
                                    std::uint64_t otherInstanceId);

    const PlacedItem* FindItem(std::uint64_t instanceId) const;
    std::vector<PlacedItem> ListItemsSorted() const;
    std::size_t GetItemCount() const { return m_Items.Size(); }
    void Clear();

    GridInventorySnapshot CaptureSnapshot() const;
    InventoryResult RestoreSnapshot(const GridInventorySnapshot& snapshot,
                                    const ItemPrototypeRegistry& registry);

private:
    bool InBounds(std::int32_t x, std::int32_t y) const;
    std::size_t CellIndex(std::int32_t x, std::int32_t y) const;
    void FillCells(GridCoord origin, GridSize size, std::uint64_t instanceId);
    std::uint64_t AllocateInstanceId();
    InventoryResult ValidateInstanceAgainstRegistry(const ItemPrototypeRegistry& registry,
                                                    const ItemInstance& instance) const;
    InventoryResult CheckWeightForAddition(const ItemPrototypeRegistry& registry,
                                           float addedWeight) const;

    std::int32_t m_Width = 0;
    std::int32_t m_Height = 0;
    float m_MaxWeight = 100.0f;
    std::uint64_t m_NextInstanceId = 1u;
    std::vector<std::uint64_t> m_Cells;
    FlatMap<std::uint64_t, PlacedItem> m_Items;
};

struct EquipmentSlotDefinition
{
    std::string SlotId;
    std::string DisplayName;
    FlatSet<std::string> AcceptedTags;
};

struct EquipmentSlotSnapshot
{
    std::string SlotId;
    std::string DisplayName;
    FlatSet<std::string> AcceptedTags;
    std::optional<ItemInstance> Equipped;

    bool operator==(const EquipmentSlotSnapshot& other) const;
};

struct EquipmentSlotsSnapshot
{
    std::uint32_t Version = 1u;
    std::vector<EquipmentSlotSnapshot> Slots;

    bool operator==(const EquipmentSlotsSnapshot& other) const;
};

class EquipmentSlots
{
public:
    bool DefineSlot(EquipmentSlotDefinition definition);
    void RegisterDefaultSlots();
    bool HasSlot(std::string_view slotId) const;
    bool CanEquip(const ItemPrototypeRegistry& registry,
                  std::string_view slotId,
                  const ItemInstance& item) const;
    const ItemInstance* GetEquipped(std::string_view slotId) const;
    std::vector<EquipmentSlotSnapshot> ListSlots() const;
    std::size_t GetSlotCount() const { return m_SlotOrder.size(); }

    InventoryResult EquipDirect(const ItemPrototypeRegistry& registry,
                                std::string_view slotId,
                                ItemInstance item,
                                std::optional<ItemInstance>* outPrevious = nullptr);
    InventoryResult EquipFromGrid(const ItemPrototypeRegistry& registry,
                                  std::string_view slotId,
                                  GridInventory& grid,
                                  std::uint64_t instanceId);
    InventoryResult UnequipToGrid(const ItemPrototypeRegistry& registry,
                                  std::string_view slotId,
                                  GridInventory& grid,
                                  bool allowRotate = true,
                                  std::optional<GridCoord> preferredOrigin = std::nullopt,
                                  bool preferredRotated = false);

    void ClearItems();
    EquipmentSlotsSnapshot CaptureSnapshot() const;
    InventoryResult RestoreSnapshot(const EquipmentSlotsSnapshot& snapshot,
                                    const ItemPrototypeRegistry& registry);

private:
    struct SlotEntry
    {
        EquipmentSlotDefinition Definition;
        std::optional<ItemInstance> Equipped;
    };

    SlotEntry* FindSlot(std::string_view slotId);
    const SlotEntry* FindSlot(std::string_view slotId) const;

    std::vector<std::string> m_SlotOrder;
    FlatMap<std::string, SlotEntry> m_Slots;
};

struct InventoryWorkbenchSnapshot
{
    std::uint32_t Version = 1u;
    GridInventorySnapshot Grid;
    EquipmentSlotsSnapshot Equipment;
    std::uint64_t SelectedInstanceId = 0u;

    std::vector<std::uint8_t> EncodeBinary() const;
    static bool DecodeBinary(const std::vector<std::uint8_t>& bytes,
                             InventoryWorkbenchSnapshot& outSnapshot);
};

} // namespace GameEngine::InventorySystem
