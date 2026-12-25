# Inventory System Design References & Clean-Room Provenance

This package is a **100% clean-room original implementation** written from scratch in C++20 under the Lucia Engine MIT license. **Zero GPL, AGPL, proprietary, or external third-party source code, shaders, or assets were copied or adapted.**

## Algorithmic Design References

The architectural specifications implemented cleanly in this package correspond to the following BlueprintBin catalog reference:

| BlueprintBin Reference | URL | Package Capability | Clean-Room Status |
| --- | --- | --- | --- |
| Grid Inventory | `https://blueprintbin.com/grid-inventory` | Constraint-based 2D spatial grid inventory with prototype registry, per-instance overrides, 90-degree rotation, auto-fit search, weight enforcement, stack merging/splitting, typed equipment slots, atomic cross-container transfers with rollback, and deterministic snapshot serialization | 100% clean-room MIT original |

## Module Layout

- `Native/InventorySystem.h` / `Native/InventorySystem.cpp`: Pure C++20 implementation of `ItemPrototypeRegistry`, `ItemInstance`, `GridInventory`, `EquipmentSlots`, and binary snapshot encoding/decoding using Lucia `FlatMap`, `FlatSet`, and `ColorLinear` types.
- `Native/InventorySystemModuleInit.cpp`: Runtime plugin registration (`Plugins::IEnginePlugin`).
- `Editor/InventorySystemPanel.h` / `Editor/InventorySystemPanel.cpp`: Native `Editor::AssetBoundDockPanel` with `Editor::IPanelUndoRedo` integration and live visual grid occupancy preview, weight bar, and equipment slots.
- `Editor/InventorySystemEditorModuleInit.cpp`: `Editor::EditorPanelRegistry` and `Editor::EditorMenuRegistry` registration.
- `Assets/UI/InventorySystemPanel.uxml` / `InventorySystemPanel.css` / `InventorySystemChrome.css` / `inventory-system-icon.svg`: Theme-variable-driven editor UI assets using single-selector CSS rules.
- `Tests/InventorySystemTests.cpp`: Google Test suite covering prototype overrides, grid bounds/overlap rejection, 90-degree rotation fitting, auto-fit placement, weight limits, stack merge/split remainders, typed equipment slots, atomic cross-container transfer rollback, and snapshot round-trip.

## License Compliance

Because all data structures and algorithms were written strictly from architectural specifications without copying any external GPL/AGPL/proprietary code or assets, no GPL/AGPL license obligation applies and no third-party license text needs to be vendored.
