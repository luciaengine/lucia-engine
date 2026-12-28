#include "InventoryRuntimeSystem.h"
#include "InventorySystem.h"
#include "InventorySystemComponent.h"
#include "InventorySystemSceneSchema.h"

#include "ECS/Component/ComponentFactory.h"
#include "ECS/Component/ComponentRegistry.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Scene/SceneIOContext.h"
#include "Scene/SceneSchemaRegistry.h"
#include "Types/ScopedSubscription.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <vector>

namespace GameEngine::InventorySystem
{
namespace
{

ItemPrototypeRegistry MakeRegistry()
{
    ItemPrototypeRegistry registry;
    registry.RegisterDefaults();
    return registry;
}

TEST(InventorySystemTests, PrototypeRegistryValidationAndDefaults)
{
    ItemPrototypeRegistry registry;
    registry.RegisterDefaults();
    EXPECT_GE(registry.Size(), 8u);
    EXPECT_NE(registry.Find("field-kit"), nullptr);
    EXPECT_NE(registry.Find("ration-pack"), nullptr);
    EXPECT_EQ(registry.Find("does-not-exist"), nullptr);

    ItemPrototype badEmptyId;
    badEmptyId.DisplayName = "Missing Id";
    EXPECT_FALSE(registry.Register(badEmptyId));

    ItemPrototype badFootprint;
    badFootprint.Id = "bad-footprint";
    badFootprint.Footprint = {0, 2};
    EXPECT_FALSE(registry.Register(badFootprint));

    ItemPrototype badWeight;
    badWeight.Id = "bad-weight";
    badWeight.WeightPerUnit = -1.0f;
    EXPECT_FALSE(registry.Register(badWeight));

    ItemPrototype badNanWeight;
    badNanWeight.Id = "bad-nan-weight";
    badNanWeight.WeightPerUnit = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(registry.Register(badNanWeight));

    ItemPrototype badStack;
    badStack.Id = "bad-stack";
    badStack.MaxStackSize = 0;
    EXPECT_FALSE(registry.Register(badStack));

    const auto sorted = registry.ListSorted();
    ASSERT_EQ(sorted.size(), registry.Size());
    for (std::size_t i = 1; i < sorted.size(); ++i)
        EXPECT_LT(sorted[i - 1]->Id, sorted[i]->Id);
}

TEST(InventorySystemTests, InstanceOverridesInheritAndOverridePrototypeFields)
{
    const ItemPrototypeRegistry registry = MakeRegistry();

    ItemInstance base;
    base.InstanceId = 1u;
    base.PrototypeId = "signal-beacon";
    base.Quantity = 2;

    EXPECT_EQ(base.ResolveDisplayName(registry), "Signal Beacon");
    EXPECT_EQ(base.ResolveEffectiveFootprint(registry), (GridSize{1, 2}));
    EXPECT_TRUE(base.ResolveRotatable(registry));
    EXPECT_FLOAT_EQ(base.ResolveWeightPerUnit(registry), 1.2f);
    EXPECT_FLOAT_EQ(base.ResolveTotalWeight(registry), 2.4f);
    EXPECT_EQ(base.ResolveMaxStackSize(registry), 2);

    ItemInstance overridden = base;
    overridden.Rotated = true;
    overridden.Overrides.DisplayName = "Relay Beacon Mk2";
    overridden.Overrides.Footprint = GridSize{2, 3};
    overridden.Overrides.WeightPerUnit = 0.75f;
    overridden.Overrides.MaxStackSize = 5;

    EXPECT_EQ(overridden.ResolveDisplayName(registry), "Relay Beacon Mk2");
    EXPECT_EQ(overridden.ResolveBaseFootprint(registry), (GridSize{2, 3}));
    EXPECT_EQ(overridden.ResolveEffectiveFootprint(registry), (GridSize{3, 2}));
    EXPECT_FLOAT_EQ(overridden.ResolveTotalWeight(registry), 1.5f);
    EXPECT_EQ(overridden.ResolveMaxStackSize(registry), 5);
    EXPECT_FALSE(base.CanStackWith(overridden, registry));

    // Prototype remains untouched.
    const ItemPrototype* proto = registry.Find("signal-beacon");
    ASSERT_NE(proto, nullptr);
    EXPECT_EQ(proto->DisplayName, "Signal Beacon");
    EXPECT_EQ(proto->Footprint, (GridSize{1, 2}));
}

TEST(InventorySystemTests, InstanceOverridesModifyTagsAndPropertiesWithoutMutatingPrototype)
{
    const ItemPrototypeRegistry registry = MakeRegistry();

    ItemInstance item;
    item.PrototypeId = "field-kit";
    item.Overrides.AddedTags.Insert("priority");
    item.Overrides.RemovedTags.Insert("utility");
    item.Overrides.Properties.InsertOrAssign("charges", ItemPropertyValue::FromInt(9));
    item.Overrides.Properties.InsertOrAssign("sealed", ItemPropertyValue::FromBool(true));
    item.Overrides.RemovedProperties.Insert("tier");

    EXPECT_TRUE(item.HasTag(registry, "priority"));
    EXPECT_TRUE(item.HasTag(registry, "supply"));
    EXPECT_FALSE(item.HasTag(registry, "utility"));

    const auto charges = item.ResolveProperty(registry, "charges");
    ASSERT_TRUE(charges.has_value());
    EXPECT_EQ(charges->Type, ItemPropertyType::Int64);
    EXPECT_EQ(charges->IntValue, 9);

    const auto sealed = item.ResolveProperty(registry, "sealed");
    ASSERT_TRUE(sealed.has_value());
    EXPECT_TRUE(sealed->BoolValue);

    EXPECT_FALSE(item.ResolveProperty(registry, "tier").has_value());

    const ItemPrototype* proto = registry.Find("field-kit");
    ASSERT_NE(proto, nullptr);
    EXPECT_TRUE(proto->Tags.Contains("utility"));
    ASSERT_NE(proto->Properties.Find("tier"), nullptr);
    EXPECT_EQ(proto->Properties.Find("charges")->IntValue, 4);
}

TEST(InventorySystemTests, GridPlacementRejectsOutOfBoundsAndOverlap)
{
    const ItemPrototypeRegistry registry = MakeRegistry();
    GridInventory grid(4, 3, 50.0f);

    std::uint64_t id = 0u;
    EXPECT_EQ(grid.PlaceNewItem(registry, "field-kit", 1, {-1, 0}, false, id),
              InventoryResult::OutOfBounds);
    EXPECT_EQ(grid.PlaceNewItem(registry, "field-kit", 1, {3, 0}, false, id),
              InventoryResult::OutOfBounds);
    EXPECT_EQ(grid.PlaceNewItem(registry, "field-kit", 1, {0, 2}, false, id),
              InventoryResult::OutOfBounds);
    EXPECT_EQ(grid.GetItemCount(), 0u);
    EXPECT_EQ(grid.GetOccupiedCellCount(), 0);

    std::uint64_t kitId = 0u;
    ASSERT_EQ(grid.PlaceNewItem(registry, "field-kit", 1, {0, 0}, false, kitId),
              InventoryResult::Ok);
    EXPECT_EQ(grid.GetOccupiedCellCount(), 4);
    EXPECT_EQ(grid.GetCellOccupant(1, 1), kitId);
    EXPECT_EQ(grid.GetCellOccupant(2, 1), 0u);

    std::uint64_t overlapId = 0u;
    EXPECT_EQ(grid.PlaceNewItem(registry, "ration-pack", 1, {1, 1}, false, overlapId),
              InventoryResult::CellOccupied);
    EXPECT_EQ(grid.GetItemCount(), 1u);

    EXPECT_EQ(grid.MoveItem(registry, kitId, {2, 1}, false), InventoryResult::Ok);
    EXPECT_EQ(grid.GetCellOccupant(0, 0), 0u);
    EXPECT_EQ(grid.GetCellOccupant(3, 2), kitId);
}

TEST(InventorySystemTests, Rotation90DegreesFitsTightGapAndRejectsNonRotatable)
{
    const ItemPrototypeRegistry registry = MakeRegistry();
    GridInventory grid(3, 2, 50.0f);

    // Utility Wrench is 1x3 (tall), does not fit upright in 3x2, fits rotated as 3x1.
    std::uint64_t wrenchId = 0u;
    EXPECT_EQ(grid.PlaceNewItem(registry, "utility-wrench", 1, {0, 0}, false, wrenchId),
              InventoryResult::OutOfBounds);
    ASSERT_EQ(grid.PlaceNewItem(registry, "utility-wrench", 1, {0, 0}, true, wrenchId),
              InventoryResult::Ok);
    EXPECT_EQ(grid.GetCellOccupant(0, 0), wrenchId);
    EXPECT_EQ(grid.GetCellOccupant(2, 0), wrenchId);
    EXPECT_EQ(grid.GetCellOccupant(0, 1), 0u);

    // Rotating back upright fails bounds check and leaves wrench untouched.
    EXPECT_EQ(grid.RotateItem(registry, wrenchId), InventoryResult::OutOfBounds);
    ASSERT_NE(grid.FindItem(wrenchId), nullptr);
    EXPECT_TRUE(grid.FindItem(wrenchId)->Item.Rotated);

    // Alloy Plate is non-rotatable.
    GridInventory plateGrid(4, 4, 50.0f);
    std::uint64_t plateId = 0u;
    EXPECT_EQ(plateGrid.PlaceNewItem(registry, "alloy-plate", 1, {0, 0}, true, plateId),
              InventoryResult::RotationNotAllowed);
    ASSERT_EQ(plateGrid.PlaceNewItem(registry, "alloy-plate", 1, {0, 0}, false, plateId),
              InventoryResult::Ok);
    EXPECT_EQ(plateGrid.RotateItem(registry, plateId), InventoryResult::RotationNotAllowed);
}

TEST(InventorySystemTests, AutoFitFindsFirstFreePositionWithOptionalRotation)
{
    const ItemPrototypeRegistry registry = MakeRegistry();
    GridInventory grid(3, 2, 50.0f);

    std::uint64_t blocker = 0u;
    ASSERT_EQ(grid.PlaceNewItem(registry, "ration-pack", 1, {0, 0}, false, blocker),
              InventoryResult::Ok);
    ASSERT_EQ(grid.PlaceNewItem(registry, "ration-pack", 1, {1, 0}, false, blocker),
              InventoryResult::Ok);
    ASSERT_EQ(grid.PlaceNewItem(registry, "ration-pack", 1, {2, 0}, false, blocker),
              InventoryResult::Ok);

    // Bottom row (0,1)..(2,1) is 3x1 free; wrench (1x3) cannot fit without rotation.
    std::uint64_t wrenchId = 0u;
    EXPECT_EQ(grid.AutoPlaceNewItem(registry, "utility-wrench", 1, false, wrenchId),
              InventoryResult::NoSpaceAvailable);
    ASSERT_EQ(grid.AutoPlaceNewItem(registry, "utility-wrench", 1, true, wrenchId),
              InventoryResult::Ok);

    const PlacedItem* placed = grid.FindItem(wrenchId);
    ASSERT_NE(placed, nullptr);
    EXPECT_EQ(placed->Origin, (GridCoord{0, 1}));
    EXPECT_TRUE(placed->Item.Rotated);
}

TEST(InventorySystemTests, WeightLimitEnforcementBlocksPlacementAndPreservesState)
{
    const ItemPrototypeRegistry registry = MakeRegistry();
    GridInventory grid(6, 4, 5.0f);

    std::uint64_t plateId = 0u;
    ASSERT_EQ(grid.PlaceNewItem(registry, "alloy-plate", 1, {0, 0}, false, plateId),
              InventoryResult::Ok);
    EXPECT_NEAR(grid.GetCurrentWeight(registry), 4.0f, 1e-4f);

    // Signal beacon weighs 1.2 kg -> 4.0 + 1.2 = 5.2 > 5.0.
    std::uint64_t beaconId = 0u;
    EXPECT_EQ(grid.PlaceNewItem(registry, "signal-beacon", 1, {2, 0}, false, beaconId),
              InventoryResult::WeightLimitExceeded);
    EXPECT_EQ(grid.GetItemCount(), 1u);
    EXPECT_NEAR(grid.GetCurrentWeight(registry), 4.0f, 1e-4f);

    // Ration pack x2 weighs 0.8 kg -> fits within 5.0 kg.
    std::uint64_t rationId = 0u;
    ASSERT_EQ(grid.PlaceNewItem(registry, "ration-pack", 2, {2, 0}, false, rationId),
              InventoryResult::Ok);
    EXPECT_NEAR(grid.GetCurrentWeight(registry), 4.8f, 1e-4f);

    // Ration pack x1 weighs 0.4 kg -> 4.8 + 0.4 = 5.2 > 5.0.
    std::uint64_t extraId = 0u;
    EXPECT_EQ(grid.AutoPlaceNewItem(registry, "ration-pack", 1, true, extraId),
              InventoryResult::WeightLimitExceeded);
}

TEST(InventorySystemTests, StackMergeFillsUpToLimitReportsRemainderAndDrainsSource)
{
    const ItemPrototypeRegistry registry = MakeRegistry();
    GridInventory grid(4, 2, 50.0f);

    std::uint64_t targetId = 0u;
    std::uint64_t sourcePartialId = 0u;
    std::uint64_t sourceDrainId = 0u;
    ASSERT_EQ(grid.PlaceNewItem(registry, "ration-pack", 7, {0, 0}, false, targetId),
              InventoryResult::Ok);
    ASSERT_EQ(grid.PlaceNewItem(registry, "ration-pack", 6, {1, 0}, false, sourcePartialId),
              InventoryResult::Ok);
    ASSERT_EQ(grid.PlaceNewItem(registry, "ration-pack", 3, {2, 0}, false, sourceDrainId),
              InventoryResult::Ok);

    std::int32_t moved = 0;
    std::int32_t remainder = 0;
    // Max stack is 10: target 7 accepts 3, leaving 3 in sourcePartial.
    ASSERT_EQ(grid.MergeStacks(registry, sourcePartialId, targetId, moved, remainder),
              InventoryResult::Ok);
    EXPECT_EQ(moved, 3);
    EXPECT_EQ(remainder, 3);
    EXPECT_EQ(grid.FindItem(targetId)->Item.Quantity, 10);
    EXPECT_EQ(grid.FindItem(sourcePartialId)->Item.Quantity, 3);

    // Merging into full target reports StackLimitExceeded with untouched stacks.
    EXPECT_EQ(grid.MergeStacks(registry, sourceDrainId, targetId, moved, remainder),
              InventoryResult::StackLimitExceeded);
    EXPECT_EQ(moved, 0);
    EXPECT_EQ(remainder, 3);

    // Merging sourceDrain (3) into sourcePartial (3) drains sourceDrain completely.
    ASSERT_EQ(grid.MergeStacks(registry, sourceDrainId, sourcePartialId, moved, remainder),
              InventoryResult::Ok);
    EXPECT_EQ(moved, 3);
    EXPECT_EQ(remainder, 0);
    EXPECT_EQ(grid.FindItem(sourcePartialId)->Item.Quantity, 6);
    EXPECT_EQ(grid.FindItem(sourceDrainId), nullptr);
}

TEST(InventorySystemTests, StackSplitCreatesIndependentStackAndValidatesRemainders)
{
    const ItemPrototypeRegistry registry = MakeRegistry();
    GridInventory grid(3, 1, 50.0f);

    std::uint64_t stackId = 0u;
    ASSERT_EQ(grid.PlaceNewItem(registry, "energy-cell", 15, {0, 0}, false, stackId),
              InventoryResult::Ok);

    std::uint64_t splitId = 0u;
    EXPECT_EQ(grid.SplitStack(registry, stackId, 0, {1, 0}, false, splitId),
              InventoryResult::InvalidArgument);
    EXPECT_EQ(grid.SplitStack(registry, stackId, 15, {1, 0}, false, splitId),
              InventoryResult::InvalidArgument);

    ASSERT_EQ(grid.SplitStack(registry, stackId, 6, {1, 0}, false, splitId),
              InventoryResult::Ok);
    EXPECT_EQ(grid.FindItem(stackId)->Item.Quantity, 9);
    EXPECT_EQ(grid.FindItem(splitId)->Item.Quantity, 6);
    EXPECT_NEAR(grid.GetCurrentWeight(registry), 15.0f * 0.25f, 1e-4f);

    std::uint64_t autoSplitId = 0u;
    ASSERT_EQ(grid.AutoSplitStack(registry, stackId, 4, false, autoSplitId),
              InventoryResult::Ok);
    EXPECT_EQ(grid.FindItem(stackId)->Item.Quantity, 5);
    EXPECT_EQ(grid.FindItem(autoSplitId)->Item.Quantity, 4);

    // Grid is now full (3/3 cells).
    std::uint64_t failedSplitId = 0u;
    EXPECT_EQ(grid.AutoSplitStack(registry, stackId, 2, false, failedSplitId),
              InventoryResult::NoSpaceAvailable);
    EXPECT_EQ(grid.FindItem(stackId)->Item.Quantity, 5);
}

TEST(InventorySystemTests, TypedEquipmentSlotsEnforceTagsAndSwapBackAtomically)
{
    const ItemPrototypeRegistry registry = MakeRegistry();
    GridInventory grid(6, 4, 50.0f);
    EquipmentSlots slots;
    slots.RegisterDefaultSlots();

    std::uint64_t scannerId = 0u;
    std::uint64_t opticId = 0u;
    std::uint64_t customScannerId = 0u;
    ASSERT_EQ(grid.PlaceNewItem(registry, "survey-scanner", 1, {0, 0}, false, scannerId),
              InventoryResult::Ok);
    ASSERT_EQ(grid.PlaceNewItem(registry, "optical-module", 1, {3, 0}, false, opticId),
              InventoryResult::Ok);

    ItemInstanceOverrides customOverrides;
    customOverrides.DisplayName = "Long-Range Scanner";
    ASSERT_EQ(grid.PlaceNewItem(registry, "survey-scanner", 1, {0, 2}, false, customScannerId, customOverrides),
              InventoryResult::Ok);

    // Tag mismatch rejected without removing from grid.
    EXPECT_EQ(slots.EquipFromGrid(registry, "optic", grid, scannerId),
              InventoryResult::SlotTagMismatch);
    EXPECT_NE(grid.FindItem(scannerId), nullptr);
    EXPECT_EQ(slots.GetEquipped("optic"), nullptr);

    // Unknown slot rejected.
    EXPECT_EQ(slots.EquipFromGrid(registry, "missing-slot", grid, opticId),
              InventoryResult::SlotNotFound);

    // Valid equip moves scanner into primary slot.
    ASSERT_EQ(slots.EquipFromGrid(registry, "primary", grid, scannerId),
              InventoryResult::Ok);
    ASSERT_NE(slots.GetEquipped("primary"), nullptr);
    EXPECT_EQ(slots.GetEquipped("primary")->InstanceId, scannerId);
    EXPECT_EQ(grid.FindItem(scannerId), nullptr);

    // Equipping second scanner swaps the first back into grid.
    ASSERT_EQ(slots.EquipFromGrid(registry, "primary", grid, customScannerId),
              InventoryResult::Ok);
    ASSERT_NE(slots.GetEquipped("primary"), nullptr);
    EXPECT_EQ(slots.GetEquipped("primary")->ResolveDisplayName(registry), "Long-Range Scanner");
    EXPECT_NE(grid.FindItem(scannerId), nullptr);
    EXPECT_EQ(grid.FindItem(customScannerId), nullptr);

    // Unequip puts it back cleanly.
    ASSERT_EQ(slots.UnequipToGrid(registry, "primary", grid, true), InventoryResult::Ok);
    EXPECT_EQ(slots.GetEquipped("primary"), nullptr);
    EXPECT_NE(grid.FindItem(customScannerId), nullptr);
}

TEST(InventorySystemTests, EquipmentSwapBackRollsBackWhenGridLacksSpaceOrWeight)
{
    const ItemPrototypeRegistry registry = MakeRegistry();
    GridInventory grid(2, 1, 10.0f);
    EquipmentSlots slots;
    slots.RegisterDefaultSlots();

    // Equip a 2x2 alloy plate (4.0 kg) directly into torso slot.
    ItemInstance plate;
    plate.InstanceId = 500u;
    plate.PrototypeId = "alloy-plate";
    plate.Quantity = 1;
    ASSERT_EQ(slots.EquipDirect(registry, "torso", plate), InventoryResult::Ok);

    // Put a lighter 1x1 overridden torso item in the 2x1 grid.
    ItemInstanceOverrides lightVest;
    lightVest.Footprint = GridSize{1, 1};
    lightVest.WeightPerUnit = 1.0f;
    lightVest.AddedTags.Insert("torso");
    std::uint64_t vestId = 0u;
    ASSERT_EQ(grid.PlaceNewItem(registry, "ration-pack", 1, {0, 0}, false, vestId, lightVest),
              InventoryResult::Ok);

    // Swapping 2x2 plate back into 2x1 grid must fail AND roll back both slot and grid!
    const GridInventorySnapshot beforeGrid = grid.CaptureSnapshot();
    const EquipmentSlotsSnapshot beforeSlots = slots.CaptureSnapshot();
    EXPECT_EQ(slots.EquipFromGrid(registry, "torso", grid, vestId),
              InventoryResult::NoSpaceAvailable);
    EXPECT_EQ(grid.CaptureSnapshot(), beforeGrid);
    EXPECT_EQ(slots.CaptureSnapshot(), beforeSlots);

    // Now enlarge grid space but keep tight weight limit so swap-back fails on weight.
    GridInventory heavyGrid(4, 4, 2.0f);
    std::uint64_t lightVestId2 = 0u;
    ASSERT_EQ(heavyGrid.PlaceNewItem(registry, "ration-pack", 1, {0, 0}, false, lightVestId2, lightVest),
              InventoryResult::Ok);
    const GridInventorySnapshot beforeHeavy = heavyGrid.CaptureSnapshot();
    EXPECT_EQ(slots.EquipFromGrid(registry, "torso", heavyGrid, lightVestId2),
              InventoryResult::WeightLimitExceeded);
    EXPECT_EQ(heavyGrid.CaptureSnapshot(), beforeHeavy);
    EXPECT_EQ(slots.CaptureSnapshot(), beforeSlots);
}

TEST(InventorySystemTests, CrossContainerTransferRollsBackAtomicallyOnFailure)
{
    const ItemPrototypeRegistry registry = MakeRegistry();
    GridInventory source(4, 4, 50.0f);
    GridInventory target(2, 2, 3.0f);

    std::uint64_t plateId = 0u;
    ASSERT_EQ(source.PlaceNewItem(registry, "alloy-plate", 1, {1, 1}, false, plateId),
              InventoryResult::Ok);

    const GridInventorySnapshot srcBefore = source.CaptureSnapshot();
    const GridInventorySnapshot dstBefore = target.CaptureSnapshot();

    // Fails on weight limit (4.0 > 3.0) -> exact rollback of both containers.
    EXPECT_EQ(source.TransferItemTo(registry, plateId, target, {0, 0}, false),
              InventoryResult::WeightLimitExceeded);
    EXPECT_EQ(source.CaptureSnapshot(), srcBefore);
    EXPECT_EQ(target.CaptureSnapshot(), dstBefore);

    // Raise weight limit; fail on out-of-bounds -> exact rollback.
    target.SetMaxWeight(20.0f);
    const GridInventorySnapshot dstAfterWeight = target.CaptureSnapshot();
    EXPECT_EQ(source.TransferItemTo(registry, plateId, target, {1, 1}, false),
              InventoryResult::OutOfBounds);
    EXPECT_EQ(source.CaptureSnapshot(), srcBefore);
    EXPECT_EQ(target.CaptureSnapshot(), dstAfterWeight);

    // Valid transfer moves item cleanly.
    ASSERT_EQ(source.TransferItemTo(registry, plateId, target, {0, 0}, false),
              InventoryResult::Ok);
    EXPECT_EQ(source.FindItem(plateId), nullptr);
    EXPECT_NE(target.FindItem(plateId), nullptr);
}

TEST(InventorySystemTests, CrossContainerSwapRollsBackAtomicallyOnWeightOrBoundsFailure)
{
    const ItemPrototypeRegistry registry = MakeRegistry();
    GridInventory bagA(4, 4, 20.0f);
    GridInventory bagB(4, 4, 2.0f);

    std::uint64_t plateId = 0u;
    std::uint64_t rationId = 0u;
    ASSERT_EQ(bagA.PlaceNewItem(registry, "alloy-plate", 1, {0, 0}, false, plateId),
              InventoryResult::Ok);
    ASSERT_EQ(bagB.PlaceNewItem(registry, "ration-pack", 1, {0, 0}, false, rationId),
              InventoryResult::Ok);

    const GridInventorySnapshot aBefore = bagA.CaptureSnapshot();
    const GridInventorySnapshot bBefore = bagB.CaptureSnapshot();

    // bagB max weight is 2.0 kg, so receiving alloy plate (4.0 kg) fails and rolls back both bags.
    EXPECT_EQ(bagA.SwapItemBetween(registry, plateId, bagB, rationId),
              InventoryResult::WeightLimitExceeded);
    EXPECT_EQ(bagA.CaptureSnapshot(), aBefore);
    EXPECT_EQ(bagB.CaptureSnapshot(), bBefore);

    // Raising bagB weight limit lets the atomic swap succeed.
    bagB.SetMaxWeight(10.0f);
    ASSERT_EQ(bagA.SwapItemBetween(registry, plateId, bagB, rationId), InventoryResult::Ok);
    ASSERT_EQ(bagA.GetItemCount(), 1u);
    ASSERT_EQ(bagB.GetItemCount(), 1u);
    const PlacedItem* inBagA = bagA.FindItem(rationId);
    const PlacedItem* inBagB = bagB.FindItem(plateId);
    ASSERT_NE(inBagA, nullptr);
    ASSERT_NE(inBagB, nullptr);
    EXPECT_EQ(inBagA->Item.PrototypeId, "ration-pack");
    EXPECT_EQ(inBagB->Item.PrototypeId, "alloy-plate");
    EXPECT_NEAR(bagA.GetCurrentWeight(registry), 0.4f, 1e-4f);
    EXPECT_NEAR(bagB.GetCurrentWeight(registry), 4.0f, 1e-4f);
}

TEST(InventorySystemTests, AutoPackDeterministicallyCompactsItemsLargestFirst)
{
    const ItemPrototypeRegistry registry = MakeRegistry();
    GridInventory grid(6, 4, 50.0f);

    std::uint64_t id = 0u;
    ASSERT_EQ(grid.PlaceNewItem(registry, "ration-pack", 1, {5, 3}, false, id), InventoryResult::Ok);
    ASSERT_EQ(grid.PlaceNewItem(registry, "energy-cell", 2, {4, 2}, false, id), InventoryResult::Ok);
    ASSERT_EQ(grid.PlaceNewItem(registry, "survey-scanner", 1, {0, 2}, false, id), InventoryResult::Ok);
    ASSERT_EQ(grid.PlaceNewItem(registry, "field-kit", 1, {3, 0}, false, id), InventoryResult::Ok);

    const int occupiedBefore = grid.GetOccupiedCellCount();
    ASSERT_EQ(grid.AutoPack(registry, true), InventoryResult::Ok);
    EXPECT_EQ(grid.GetOccupiedCellCount(), occupiedBefore);

    // Largest item (survey-scanner 3x2) packs at origin (0,0).
    EXPECT_EQ(grid.FindItem(3u)->Origin, (GridCoord{0, 0}));
    // Next largest (field-kit 2x2) packs right beside it at (3,0).
    EXPECT_EQ(grid.FindItem(4u)->Origin, (GridCoord{3, 0}));
}

TEST(InventorySystemTests, SnapshotRoundTripAndBinaryCorruptionRejection)
{
    const ItemPrototypeRegistry registry = MakeRegistry();
    GridInventory original(6, 5, 35.0f);

    ItemInstanceOverrides overrides;
    overrides.DisplayName = "Custom Beacon";
    overrides.AddedTags.Insert("encrypted");
    overrides.Properties.InsertOrAssign("channel", ItemPropertyValue::FromString("alpha-7"));
    overrides.Properties.InsertOrAssign("gain", ItemPropertyValue::FromFloat(2.5f));
    overrides.AccentColor = ColorLinear(0.9f, 0.2f, 0.4f, 1.0f);

    std::uint64_t id = 0u;
    ASSERT_EQ(original.PlaceNewItem(registry, "signal-beacon", 2, {2, 1}, true, id, overrides),
              InventoryResult::Ok);
    ASSERT_EQ(original.PlaceNewItem(registry, "energy-cell", 18, {0, 0}, false, id),
              InventoryResult::Ok);

    const GridInventorySnapshot snapshot = original.CaptureSnapshot();
    const std::vector<std::uint8_t> encoded = snapshot.EncodeBinary();
    ASSERT_FALSE(encoded.empty());

    // Deterministic encoding yields byte-identical output.
    EXPECT_EQ(encoded, snapshot.EncodeBinary());

    GridInventorySnapshot decoded;
    ASSERT_TRUE(GridInventorySnapshot::DecodeBinary(encoded, decoded));
    EXPECT_EQ(decoded, snapshot);

    GridInventory restored(1, 1, 1.0f);
    ASSERT_EQ(restored.RestoreSnapshot(decoded, registry), InventoryResult::Ok);
    EXPECT_EQ(restored.CaptureSnapshot(), snapshot);

    // Truncated or corrupted payloads are rejected safely.
    std::vector<std::uint8_t> truncated(encoded.begin(), encoded.begin() + static_cast<std::ptrdiff_t>(encoded.size() / 2));
    EXPECT_FALSE(GridInventorySnapshot::DecodeBinary(truncated, decoded));

    std::vector<std::uint8_t> badMagic = encoded;
    badMagic[0] ^= 0xFFu;
    EXPECT_FALSE(GridInventorySnapshot::DecodeBinary(badMagic, decoded));
}

TEST(InventorySystemTests, WorkbenchSnapshotRoundTripPreservesGridEquipmentAndSelection)
{
    const ItemPrototypeRegistry registry = MakeRegistry();
    GridInventory grid(8, 5, 25.0f);
    EquipmentSlots slots;
    slots.RegisterDefaultSlots();

    std::uint64_t kitId = 0u;
    std::uint64_t opticId = 0u;
    ASSERT_EQ(grid.PlaceNewItem(registry, "field-kit", 1, {0, 0}, false, kitId), InventoryResult::Ok);
    ASSERT_EQ(grid.PlaceNewItem(registry, "optical-module", 1, {3, 0}, false, opticId), InventoryResult::Ok);
    ASSERT_EQ(slots.EquipFromGrid(registry, "optic", grid, opticId), InventoryResult::Ok);

    InventoryWorkbenchSnapshot snap;
    snap.Grid = grid.CaptureSnapshot();
    snap.Equipment = slots.CaptureSnapshot();
    snap.SelectedInstanceId = kitId;

    const std::vector<std::uint8_t> encoded = snap.EncodeBinary();
    InventoryWorkbenchSnapshot decoded;
    ASSERT_TRUE(InventoryWorkbenchSnapshot::DecodeBinary(encoded, decoded));
    EXPECT_EQ(decoded.Grid, snap.Grid);
    EXPECT_EQ(decoded.Equipment, snap.Equipment);
    EXPECT_EQ(decoded.SelectedInstanceId, kitId);

    GridInventory restoredGrid(1, 1, 1.0f);
    EquipmentSlots restoredSlots;
    ASSERT_EQ(restoredGrid.RestoreSnapshot(decoded.Grid, registry), InventoryResult::Ok);
    ASSERT_EQ(restoredSlots.RestoreSnapshot(decoded.Equipment, registry), InventoryResult::Ok);
    EXPECT_NE(restoredGrid.FindItem(kitId), nullptr);
    ASSERT_NE(restoredSlots.GetEquipped("optic"), nullptr);
    EXPECT_EQ(restoredSlots.GetEquipped("optic")->PrototypeId, "optical-module");
}

TEST(InventorySystemTests, ComponentFactoryAndSceneSchemaRoundTrip)
{
    RegisterInventorySystemSceneSchemas();
    const Components::InventorySystem defaults{};
    const ECS::ComponentTypeId typeId = ECS::GetComponentTypeId<Components::InventorySystem>();
    ECS::ComponentFactory::RegisterDefaultBytes(typeId, &defaults, sizeof(defaults), /*addable=*/true);

    ASSERT_NE(ECS::ComponentRegistry::GetComponentInfo(typeId), nullptr);
    EXPECT_TRUE(ECS::ComponentFactory::Has(typeId));
    EXPECT_EQ(ECS::ComponentFactory::GetDefaultByteSize(typeId), sizeof(Components::InventorySystem));

    const auto* schema = Scene::SceneSchemaRegistry::Find("InventorySystem");
    ASSERT_NE(schema, nullptr);
    EXPECT_EQ(schema->GetOwnedComponentType(), typeId);

    ECS::World world;
    const ECS::EntityHandle entity = world.CreateEntity();
    ASSERT_TRUE(ECS::ComponentFactory::Create(world, entity, typeId));
    ASSERT_TRUE(schema->IsPresent(world, entity));

    auto* comp = world.GetComponentForWrite<Components::InventorySystem>(entity);
    ASSERT_NE(comp, nullptr);
    comp->GridWidth = 12;
    comp->GridHeight = 7;
    comp->MaxWeight = 42.5f;
    comp->MaxStackOverride = 16;
    comp->AllowRotation = false;
    comp->HasOpticSlot = false;
    CopyFixedString(comp->DefaultPrototypeId, "alloy-plate");
    CopyFixedString(comp->TagFilter, "supply");
    CopyFixedString(comp->ContainerLabel, "Cargo Crate");

    std::vector<std::string> lines;
    schema->Serialize(world, entity, Scene::SceneWriteContext::WithoutWorld(), lines);
    ASSERT_FALSE(lines.empty());

    const ECS::EntityHandle loadedEntity = world.CreateEntity();
    const Scene::SceneReadContext readCtx{};
    for (const std::string& line : lines)
    {
        const std::size_t eq = line.find(" = ");
        ASSERT_NE(eq, std::string::npos);
        const std::size_t dot = line.find('.');
        ASSERT_NE(dot, std::string::npos);
        const std::string_view prop = std::string_view(line).substr(dot + 1, eq - (dot + 1));
        const std::string_view val = std::string_view(line).substr(eq + 3);
        std::string err;
        EXPECT_TRUE(schema->ApplyProperty(world, loadedEntity, readCtx, prop, val, &err)) << err;
    }

    const auto* loaded = world.GetComponent<Components::InventorySystem>(loadedEntity);
    ASSERT_NE(loaded, nullptr);
    EXPECT_EQ(loaded->GridWidth, 12);
    EXPECT_EQ(loaded->GridHeight, 7);
    EXPECT_FLOAT_EQ(loaded->MaxWeight, 42.5f);
    EXPECT_EQ(loaded->MaxStackOverride, 16);
    EXPECT_FALSE(loaded->AllowRotation);
    EXPECT_FALSE(loaded->HasOpticSlot);
    EXPECT_EQ(ReadFixedString(loaded->DefaultPrototypeId, sizeof(loaded->DefaultPrototypeId)), "alloy-plate");
    EXPECT_EQ(ReadFixedString(loaded->TagFilter, sizeof(loaded->TagFilter)), "supply");
    EXPECT_EQ(ReadFixedString(loaded->ContainerLabel, sizeof(loaded->ContainerLabel)), "Cargo Crate");

    EXPECT_TRUE(schema->Remove(world, loadedEntity));
    EXPECT_FALSE(schema->IsPresent(world, loadedEntity));
}

TEST(InventorySystemTests, RuntimeSystemHooksEquipTransferWeightAndRelease)
{
    InventoryRuntimeSystem::ReleaseAll();

    ECS::World world;
    InventoryRuntimeSystem::SetActiveHookWorldId(world.GetWorldId());
    const ScopedSubscription addHook = world.SubscribeOnAdd<Components::InventorySystem>(
        &InventoryRuntimeSystem::OnEntityAdded);
    const ScopedSubscription removeHook = world.SubscribeOnRemove<Components::InventorySystem>(
        &InventoryRuntimeSystem::OnEntityRemoved);

    const ECS::EntityHandle actorA = world.CreateEntity();
    Components::InventorySystem compA{};
    compA.GridWidth = 8;
    compA.GridHeight = 6;
    compA.MaxWeight = 40.0f;
    compA.SeedDefaultLoadout = false;
    world.AddComponentImmediate(actorA, compA);

    const ECS::EntityHandle actorB = world.CreateEntity();
    Components::InventorySystem compB{};
    compB.GridWidth = 8;
    compB.GridHeight = 6;
    compB.MaxWeight = 40.0f;
    compB.SeedDefaultLoadout = false;
    world.AddComponentImmediate(actorB, compB);

    EXPECT_TRUE(InventoryRuntimeSystem::HasEntity(world.GetWorldId(), actorA.Bits()));
    EXPECT_TRUE(InventoryRuntimeSystem::HasEntity(world.GetWorldId(), actorB.Bits()));

    std::uint64_t scannerId = 0;
    std::uint64_t rationId = 0;
    ASSERT_EQ(InventoryRuntimeSystem::AddItem(world, actorA, "survey-scanner", 1, scannerId),
              InventoryResult::Ok);
    ASSERT_EQ(InventoryRuntimeSystem::AddItem(world, actorA, "ration-pack", 2, rationId),
              InventoryResult::Ok);

    const float weightBeforeEquip = InventoryRuntimeSystem::GetTotalWeight(world, actorA);
    EXPECT_GT(weightBeforeEquip, 0.8f);

    // Equipping scanner keeps it counted in total carried weight.
    ASSERT_EQ(InventoryRuntimeSystem::EquipItem(world, actorA, "primary", scannerId),
              InventoryResult::Ok);
    EXPECT_TRUE(InventoryRuntimeSystem::HasEquippedItem(world.GetWorldId(), actorA.Bits(), "primary"));
    EXPECT_NEAR(InventoryRuntimeSystem::GetTotalWeight(world, actorA), weightBeforeEquip, 1e-4f);

    // Transfer ration pack to actorB.
    ASSERT_EQ(InventoryRuntimeSystem::TransferItem(world, actorA, actorB, rationId),
              InventoryResult::Ok);
    EXPECT_NEAR(InventoryRuntimeSystem::GetTotalWeight(world, actorB), 0.8f, 1e-4f);

    // Unequip scanner and remove it.
    ASSERT_EQ(InventoryRuntimeSystem::UnequipItem(world, actorA, "primary"),
              InventoryResult::Ok);
    EXPECT_FALSE(InventoryRuntimeSystem::HasEquippedItem(world.GetWorldId(), actorA.Bits(), "primary"));
    ASSERT_EQ(InventoryRuntimeSystem::RemoveItem(world, actorA, scannerId),
              InventoryResult::Ok);
    EXPECT_NEAR(InventoryRuntimeSystem::GetTotalWeight(world, actorA), 0.0f, 1e-4f);

    world.RemoveComponentImmediate<Components::InventorySystem>(actorA);
    EXPECT_FALSE(InventoryRuntimeSystem::HasEntity(world.GetWorldId(), actorA.Bits()));

    InventoryRuntimeSystem::ReleaseAll();
}

} // namespace
} // namespace GameEngine::InventorySystem
