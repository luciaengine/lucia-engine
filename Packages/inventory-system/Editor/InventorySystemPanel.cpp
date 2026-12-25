#include "InventorySystemPanel.h"

#include "Inspectors/InspectorUIHelpers.h"
#include "Types/FormatNumber.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/ScrollView.h"
#include "UI/InspectorSection.h"
#include "UI/StyleProperties.h"
#include "UndoRedo/History/EditChangeKind.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace GameEngine::InventorySystem
{
namespace
{

constexpr float kCellPixelSize = 44.0f;
constexpr float kCellGapPixels = 4.0f;
constexpr float kGridPaddingPixels = 6.0f;

std::uint32_t PackSrgbArgb(const ColorLinear& linear, float alphaScale = 1.0f)
{
    const ColorSRGB srgb = linear.ToSRGB();
    const auto toByte = [](float channel) -> std::uint32_t {
        return static_cast<std::uint32_t>(std::clamp(channel, 0.0f, 1.0f) * 255.0f + 0.5f);
    };
    return (toByte(srgb.a * alphaScale) << 24u) |
           (toByte(srgb.r) << 16u) |
           (toByte(srgb.g) << 8u) |
           toByte(srgb.b);
}

void MountScrollContent(ScrollView* scroll, UIElement* content)
{
    if (!scroll)
        return;
    scroll->AddClass("inspector-scrollview");
    if (auto* hbar = scroll->GetHorizontalScrollbar())
        hbar->AddClass("inspector-scroll-horizontal-bar");
    if (content && content->GetParent() == scroll)
    {
        if (auto owned = scroll->TakeChild(content))
            scroll->AddContent(std::move(owned));
    }
}

UIElement& AddSection(UIElement& parent, const std::string& title)
{
    auto section = std::make_unique<InspectorSection>(title);
    section->SetShowEnabledToggle(false);
    section->HideOptions();
    UIElement* body = section->GetContentRoot();
    parent.AddChild(std::move(section));
    return *body;
}

void AddHintLine(UIElement& parent, const std::string& text)
{
    auto label = std::make_unique<Label>();
    label->AddClass("inventory-note");
    label->SetText(text);
    parent.AddChild(std::move(label));
}

std::unique_ptr<Button> MakeActionButton(const std::string& text,
                                         const std::string& tooltip,
                                         std::function<void(UIEvent&)> onClick)
{
    auto button = std::make_unique<Button>();
    button->AddClass("small");
    button->AddClass("secondary");
    button->SetText(text);
    if (!tooltip.empty())
        button->SetTooltip(tooltip);
    button->SetOnClick(std::move(onClick));
    return button;
}

} // namespace

struct InventorySystemPanel::WorkbenchSnapshotState
{
    std::weak_ptr<WorkbenchState> Target;
    std::weak_ptr<bool> Alive;
    const ItemPrototypeRegistry* Registry = nullptr;
    InventorySystemPanel* Panel = nullptr;

    static bool Capture(const WorkbenchSnapshotState& state,
                        Editor::UndoRedoService::SnapshotTarget::Snapshot& outBytes)
    {
        const auto target = state.Target.lock();
        if (!target)
            return false;
        InventoryWorkbenchSnapshot snapshot;
        snapshot.Grid = target->Grid.CaptureSnapshot();
        snapshot.Equipment = target->Equipment.CaptureSnapshot();
        snapshot.SelectedInstanceId = target->SelectedInstanceId;

        const std::vector<std::uint8_t> encoded = snapshot.EncodeBinary();
        outBytes.resize(encoded.size());
        if (!encoded.empty())
            std::memcpy(outBytes.data(), encoded.data(), encoded.size());
        return true;
    }

    static bool Apply(const WorkbenchSnapshotState& state,
                      const Editor::UndoRedoService::SnapshotTarget::Snapshot& bytes)
    {
        const auto target = state.Target.lock();
        if (!target || !state.Registry || bytes.empty())
            return false;

        std::vector<std::uint8_t> buffer(bytes.size());
        std::memcpy(buffer.data(), bytes.data(), bytes.size());

        InventoryWorkbenchSnapshot snapshot;
        if (!InventoryWorkbenchSnapshot::DecodeBinary(buffer, snapshot))
            return false;

        if (target->Grid.RestoreSnapshot(snapshot.Grid, *state.Registry) != InventoryResult::Ok)
            return false;
        if (target->Equipment.RestoreSnapshot(snapshot.Equipment, *state.Registry) != InventoryResult::Ok)
            return false;
        target->SelectedInstanceId = snapshot.SelectedInstanceId;
        if (target->SelectedInstanceId != 0u && !target->Grid.FindItem(target->SelectedInstanceId))
            target->SelectedInstanceId = 0u;
        return true;
    }

    static void Notify(const WorkbenchSnapshotState& state, Editor::EditChangeKind kind)
    {
        if (!state.Alive.lock() || !state.Panel)
            return;
        state.Panel->RefreshMetrics();
        if (kind == Editor::EditChangeKind::UndoRedo)
            state.Panel->ScheduleRebuild();
    }
};

InventorySystemPanel::InventorySystemPanel()
    : AssetBoundDockPanel("Inventory System", kAssetSourceAlias, kLayoutAssetPath, kStyleAssetPath),
      m_State(std::make_shared<WorkbenchState>()),
      m_Alive(std::make_shared<bool>(true))
{
    m_Registry.RegisterDefaults();
    PopulateDefaultLoadout(*m_State);
}

InventorySystemPanel::~InventorySystemPanel()
{
    if (m_Alive)
        *m_Alive = false;
}

void InventorySystemPanel::PopulateDefaultLoadout(WorkbenchState& state) const
{
    state.Grid = GridInventory(8, 5, 25.0f);
    state.Equipment.RegisterDefaultSlots();
    state.SelectedInstanceId = 0u;

    std::uint64_t id = 0u;
    state.Grid.PlaceNewItem(m_Registry, "survey-scanner", 1, {0, 0}, false, id);
    state.SelectedInstanceId = id;
    state.Grid.PlaceNewItem(m_Registry, "field-kit", 1, {3, 0}, false, id);
    state.Grid.PlaceNewItem(m_Registry, "utility-wrench", 1, {5, 0}, false, id);
    state.Grid.PlaceNewItem(m_Registry, "signal-beacon", 1, {6, 0}, false, id);
    state.Grid.PlaceNewItem(m_Registry, "ration-pack", 6, {0, 2}, false, id);
    state.Grid.PlaceNewItem(m_Registry, "energy-cell", 12, {1, 2}, false, id);
    state.Grid.PlaceNewItem(m_Registry, "alloy-plate", 1, {3, 2}, false, id);
    state.Grid.PlaceNewItem(m_Registry, "optical-module", 1, {6, 2}, false, id);

    ItemInstance equippedOptic;
    equippedOptic.InstanceId = 9001u;
    equippedOptic.PrototypeId = "optical-module";
    equippedOptic.Quantity = 1;
    equippedOptic.Overrides.DisplayName = "Calibrated Optic";
    state.Equipment.EquipDirect(m_Registry, "optic", std::move(equippedOptic));
}

void InventorySystemPanel::OnLayoutBound()
{
    MountScrollContent(FindById<ScrollView>("InventoryScroll"_sid).Get(),
                       FindById<UIElement>("InventoryFields"_sid).Get());

    if (auto* resetButton = FindById<Button>("InventoryResetButton"_sid).Get())
    {
        resetButton->SetOnClick([this](UIEvent&) {
            ApplyUndoableEdit("Reset Inventory Loadout", [this](WorkbenchState& state) {
                PopulateDefaultLoadout(state);
                SetStatus("Restored default sample loadout.");
                return true;
            });
        });
    }

    RebuildView();
}

void InventorySystemPanel::OnLayoutReconciled()
{
    OnLayoutBound();
}

void InventorySystemPanel::SetStatus(std::string message)
{
    m_StatusText = std::move(message);
}

void InventorySystemPanel::ScheduleRebuild()
{
    PostSafeAction([alive = m_Alive, this] {
        if (alive && *alive)
            RebuildView();
    });
}

template <typename Fn>
void InventorySystemPanel::ApplyUndoableEdit(const std::string& label, Fn&& mutator)
{
    bool changed = false;
    if (m_Undo)
    {
        WorkbenchSnapshotState snapState{m_State, m_Alive, &m_Registry, this};
        Editor::UndoRedoService::SnapshotTarget target(
            snapState,
            &WorkbenchSnapshotState::Capture,
            &WorkbenchSnapshotState::Apply,
            &WorkbenchSnapshotState::Notify);
        auto edit = m_Undo->BeginInteractiveEdit(label, std::move(target));
        edit.Preview([&] {
            changed = mutator(*m_State);
        });
        if (changed)
            edit.Commit();
        else
            edit.Cancel();
    }
    else
    {
        changed = mutator(*m_State);
    }

    RefreshMetrics();
    if (changed)
        ScheduleRebuild();
}

void InventorySystemPanel::RefreshMetrics()
{
    const std::int32_t occupied = m_State->Grid.GetOccupiedCellCount();
    const std::int32_t total = m_State->Grid.GetTotalCellCount();
    const float currentWeight = m_State->Grid.GetCurrentWeight(m_Registry);
    const float maxWeight = m_State->Grid.GetMaxWeight();

    if (auto* occLabel = FindById<Label>("InventoryMetricsOccupancy"_sid).Get())
    {
        occLabel->SetText("Cells: " + std::to_string(occupied) + " / " + std::to_string(total) +
                          " (" + FormatFixed(m_State->Grid.GetOccupancyRatio() * 100.0f, 0) + "%)");
    }

    if (auto* weightLabel = FindById<Label>("InventoryMetricsWeight"_sid).Get())
    {
        weightLabel->SetText("Weight: " + FormatFixed(currentWeight, 1) + " / " +
                             FormatFixed(maxWeight, 1) + " kg");
    }

    if (auto* weightFill = FindById<UIElement>("InventoryWeightFill"_sid).Get())
    {
        const float ratio = (maxWeight > 0.0f) ? std::clamp(currentWeight / maxWeight, 0.0f, 1.0f) : 0.0f;
        weightFill->Style().Set(Style::Width, StyleLength::Percent(ratio * 100.0f));
    }

    if (auto* statusLabel = FindById<Label>("InventoryMetricsStatus"_sid).Get())
        statusLabel->SetText(m_StatusText);
}

void InventorySystemPanel::RebuildView()
{
    auto* fields = FindById<UIElement>("InventoryFields"_sid).Get();
    if (!fields)
        return;

    if (m_State->SelectedInstanceId != 0u && !m_State->Grid.FindItem(m_State->SelectedInstanceId))
        m_State->SelectedInstanceId = 0u;

    fields->RemoveAllChildren();
    BuildGridSection(*fields);
    BuildControlsSection(*fields);
    BuildEquipmentSection(*fields);
    RefreshMetrics();
}

void InventorySystemPanel::BuildGridSection(UIElement& fields)
{
    const std::int32_t gridW = m_State->Grid.GetWidth();
    const std::int32_t gridH = m_State->Grid.GetHeight();
    UIElement& body = AddSection(fields, "Grid Occupancy (" + std::to_string(gridW) + "x" +
                                             std::to_string(gridH) + ")");

    const float canvasW = kGridPaddingPixels * 2.0f +
                          static_cast<float>(gridW) * kCellPixelSize +
                          static_cast<float>(std::max(0, gridW - 1)) * kCellGapPixels;
    const float canvasH = kGridPaddingPixels * 2.0f +
                          static_cast<float>(gridH) * kCellPixelSize +
                          static_cast<float>(std::max(0, gridH - 1)) * kCellGapPixels;

    auto wrapper = std::make_unique<UIElement>();
    wrapper->AddClass("inventory-grid-wrapper");

    auto canvas = std::make_unique<UIElement>();
    canvas->AddClass("inventory-grid-canvas");
    canvas->Style()
        .Set(Style::Width, StyleLength::Px(canvasW))
        .Set(Style::Height, StyleLength::Px(canvasH));

    // Background grid cells showing free/occupied slots.
    for (std::int32_t y = 0; y < gridH; ++y)
    {
        for (std::int32_t x = 0; x < gridW; ++x)
        {
            auto cell = std::make_unique<UIElement>();
            cell->AddClass("inventory-grid-cell");
            cell->Style()
                .Set(Style::Position, PositionType::Absolute)
                .Set(Style::PositionLeft, StyleLength::Px(kGridPaddingPixels + static_cast<float>(x) * (kCellPixelSize + kCellGapPixels)))
                .Set(Style::PositionTop, StyleLength::Px(kGridPaddingPixels + static_cast<float>(y) * (kCellPixelSize + kCellGapPixels)))
                .Set(Style::Width, StyleLength::Px(kCellPixelSize))
                .Set(Style::Height, StyleLength::Px(kCellPixelSize));
            canvas->AddChild(std::move(cell));
        }
    }

    // Placed item span tiles positioned by grid origin and effective rotated footprint.
    const std::vector<PlacedItem> items = m_State->Grid.ListItemsSorted();
    for (const PlacedItem& placed : items)
    {
        const GridSize size = placed.Item.ResolveEffectiveFootprint(m_Registry);
        const float tileX = kGridPaddingPixels + static_cast<float>(placed.Origin.X) * (kCellPixelSize + kCellGapPixels);
        const float tileY = kGridPaddingPixels + static_cast<float>(placed.Origin.Y) * (kCellPixelSize + kCellGapPixels);
        const float tileW = static_cast<float>(size.Width) * kCellPixelSize +
                            static_cast<float>(std::max(0, size.Width - 1)) * kCellGapPixels;
        const float tileH = static_cast<float>(size.Height) * kCellPixelSize +
                            static_cast<float>(std::max(0, size.Height - 1)) * kCellGapPixels;

        const std::string displayName = placed.Item.ResolveDisplayName(m_Registry);
        std::string caption = displayName;
        if (placed.Item.Quantity > 1)
            caption += " x" + std::to_string(placed.Item.Quantity);
        else if (placed.Item.Rotated)
            caption += " [R]";

        std::string tooltip = displayName + " (" + std::to_string(size.Width) + "x" +
                              std::to_string(size.Height) + ") | Qty " +
                              std::to_string(placed.Item.Quantity) + "/" +
                              std::to_string(placed.Item.ResolveMaxStackSize(m_Registry)) +
                              " | " + FormatFixed(placed.Item.ResolveTotalWeight(m_Registry), 2) + " kg";
        if (placed.Item.Rotated)
            tooltip += " | Rotated 90 deg";

        auto tile = std::make_unique<Button>();
        tile->AddClass("inventory-item-tile");
        if (placed.Item.InstanceId == m_State->SelectedInstanceId)
            tile->AddClass("inventory-item-tile-selected");
        tile->SetText(caption);
        tile->SetTooltip(tooltip);
        tile->Style()
            .Set(Style::Position, PositionType::Absolute)
            .Set(Style::PositionLeft, StyleLength::Px(tileX))
            .Set(Style::PositionTop, StyleLength::Px(tileY))
            .Set(Style::Width, StyleLength::Px(tileW))
            .Set(Style::Height, StyleLength::Px(tileH))
            .Set(Style::BackgroundColor, PackSrgbArgb(placed.Item.ResolveAccentColor(m_Registry), 0.78f));

        const std::uint64_t clickedId = placed.Item.InstanceId;
        tile->SetOnClick([this, clickedId, displayName](UIEvent&) {
            m_State->SelectedInstanceId = clickedId;
            SetStatus("Selected " + displayName + " (#" + std::to_string(clickedId) + ").");
            ScheduleRebuild();
        });
        canvas->AddChild(std::move(tile));
    }

    wrapper->AddChild(std::move(canvas));
    body.AddChild(std::move(wrapper));

    if (const PlacedItem* selected = m_State->Grid.FindItem(m_State->SelectedInstanceId))
    {
        const GridSize size = selected->Item.ResolveEffectiveFootprint(m_Registry);
        std::string info = "Selected: " + selected->Item.ResolveDisplayName(m_Registry) +
                           " at (" + std::to_string(selected->Origin.X) + "," +
                           std::to_string(selected->Origin.Y) + ") · " +
                           std::to_string(size.Width) + "x" + std::to_string(size.Height) +
                           " · Qty " + std::to_string(selected->Item.Quantity) + "/" +
                           std::to_string(selected->Item.ResolveMaxStackSize(m_Registry)) +
                           " · " + FormatFixed(selected->Item.ResolveTotalWeight(m_Registry), 2) + " kg";
        AddHintLine(body, info);
    }
    else
    {
        AddHintLine(body, "Click an item tile in the grid to select it for rotation, splitting, equipping, or removal.");
    }
}

void InventorySystemPanel::BuildControlsSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Operations");

    std::vector<Dropdown::Option> protoOptions;
    const std::vector<const ItemPrototype*> prototypes = m_Registry.ListSorted();
    int selectedIndex = 0;
    for (std::size_t i = 0; i < prototypes.size(); ++i)
    {
        const ItemPrototype* proto = prototypes[i];
        const std::string label = proto->DisplayName + " (" + std::to_string(proto->Footprint.Width) +
                                  "x" + std::to_string(proto->Footprint.Height) + ")";
        protoOptions.push_back({proto->Id, label});
        if (proto->Id == m_AddPrototypeId)
            selectedIndex = static_cast<int>(i);
    }

    if (Dropdown* dropdown = InspectorUI::AddDropdownRow(
            &body, "Prototype", protoOptions, selectedIndex, "Choose a sample item prototype to auto-place."))
    {
        dropdown->SetOnValueChanged([this](const std::string& value) {
            m_AddPrototypeId = value;
        });
    }

    auto actions = std::make_unique<UIElement>();
    actions->AddClass("inventory-actions-row");

    actions->AddChild(MakeActionButton(
        "Add Sample Item",
        "Auto-fit the selected prototype into the first open region (with rotation if needed).",
        [this](UIEvent&) {
            ApplyUndoableEdit("Add Inventory Item", [this](WorkbenchState& state) {
                std::uint64_t newId = 0u;
                const ItemPrototype* proto = m_Registry.Find(m_AddPrototypeId);
                const std::int32_t quantity = (proto && proto->MaxStackSize >= 4) ? 4 : 1;
                const InventoryResult result = state.Grid.AutoPlaceNewItem(
                    m_Registry, m_AddPrototypeId, quantity, true, newId);
                if (result != InventoryResult::Ok)
                {
                    SetStatus(std::string("Add failed: ") + InventoryResultLabel(result));
                    return false;
                }
                state.SelectedInstanceId = newId;
                SetStatus("Added " + (proto ? proto->DisplayName : m_AddPrototypeId) + " (#" + std::to_string(newId) + ").");
                return true;
            });
        }));

    actions->AddChild(MakeActionButton(
        "Rotate Selected",
        "Toggle 90-degree rotation on the selected item if rotatable and collision-free.",
        [this](UIEvent&) {
            ApplyUndoableEdit("Rotate Inventory Item", [this](WorkbenchState& state) {
                const InventoryResult result = state.Grid.RotateItem(m_Registry, state.SelectedInstanceId);
                if (result != InventoryResult::Ok)
                {
                    SetStatus(std::string("Rotate failed: ") + InventoryResultLabel(result));
                    return false;
                }
                SetStatus("Rotated item #" + std::to_string(state.SelectedInstanceId) + " by 90 degrees.");
                return true;
            });
        }));

    actions->AddChild(MakeActionButton(
        "Split Stack",
        "Split half of the selected stack into the first available free cell.",
        [this](UIEvent&) {
            ApplyUndoableEdit("Split Inventory Stack", [this](WorkbenchState& state) {
                const PlacedItem* selected = state.Grid.FindItem(state.SelectedInstanceId);
                if (!selected || selected->Item.Quantity < 2)
                {
                    SetStatus("Select a stack with quantity 2 or more to split.");
                    return false;
                }
                const std::int32_t splitCount = selected->Item.Quantity / 2;
                std::uint64_t newId = 0u;
                const InventoryResult result = state.Grid.AutoSplitStack(
                    m_Registry, state.SelectedInstanceId, splitCount, true, newId);
                if (result != InventoryResult::Ok)
                {
                    SetStatus(std::string("Split failed: ") + InventoryResultLabel(result));
                    return false;
                }
                SetStatus("Split " + std::to_string(splitCount) + " into stack #" + std::to_string(newId) + ".");
                return true;
            });
        }));

    actions->AddChild(MakeActionButton(
        "Auto-Pack",
        "Deterministically pack all items largest-first with optional 90-degree rotation.",
        [this](UIEvent&) {
            ApplyUndoableEdit("Auto-Pack Inventory", [this](WorkbenchState& state) {
                const InventoryResult result = state.Grid.AutoPack(m_Registry, true);
                if (result != InventoryResult::Ok)
                {
                    SetStatus(std::string("Auto-pack failed: ") + InventoryResultLabel(result));
                    return false;
                }
                SetStatus("Packed all items cleanly.");
                return true;
            });
        }));

    actions->AddChild(MakeActionButton(
        "Remove Selected",
        "Remove the currently selected item instance from the grid.",
        [this](UIEvent&) {
            ApplyUndoableEdit("Remove Inventory Item", [this](WorkbenchState& state) {
                const std::uint64_t id = state.SelectedInstanceId;
                const InventoryResult result = state.Grid.RemoveItem(id);
                if (result != InventoryResult::Ok)
                {
                    SetStatus(std::string("Remove failed: ") + InventoryResultLabel(result));
                    return false;
                }
                state.SelectedInstanceId = 0u;
                SetStatus("Removed item #" + std::to_string(id) + ".");
                return true;
            });
        }));

    body.AddChild(std::move(actions));
}

void InventorySystemPanel::BuildEquipmentSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Typed Equipment Slots");
    AddHintLine(body, "Slots enforce tag acceptance masks and atomically swap previous gear back into the grid.");

    const std::vector<EquipmentSlotSnapshot> slots = m_State->Equipment.ListSlots();
    for (const EquipmentSlotSnapshot& slot : slots)
    {
        auto row = std::make_unique<UIElement>();
        row->AddClass("inventory-slot-row");

        auto nameLabel = std::make_unique<Label>();
        nameLabel->AddClass("inventory-slot-name");
        nameLabel->SetText(slot.DisplayName);
        row->AddChild(std::move(nameLabel));

        auto itemLabel = std::make_unique<Label>();
        itemLabel->AddClass("inventory-slot-item");
        if (slot.Equipped.has_value())
            itemLabel->SetText(slot.Equipped->ResolveDisplayName(m_Registry));
        else
            itemLabel->SetText("Empty");
        row->AddChild(std::move(itemLabel));

        const std::string slotId = slot.SlotId;
        if (slot.Equipped.has_value())
        {
            row->AddChild(MakeActionButton(
                "Unequip",
                "Move the equipped item back into the grid with atomic rollback if full.",
                [this, slotId](UIEvent&) {
                    ApplyUndoableEdit("Unequip Item", [this, slotId](WorkbenchState& state) {
                        const InventoryResult result = state.Equipment.UnequipToGrid(m_Registry, slotId, state.Grid, true);
                        if (result != InventoryResult::Ok)
                        {
                            SetStatus(std::string("Unequip failed: ") + InventoryResultLabel(result));
                            return false;
                        }
                        SetStatus("Unequipped slot " + slotId + " to grid.");
                        return true;
                    });
                }));
        }

        row->AddChild(MakeActionButton(
            "Equip Selected",
            "Equip the selected grid item if its tags satisfy this slot mask.",
            [this, slotId](UIEvent&) {
                ApplyUndoableEdit("Equip Item", [this, slotId](WorkbenchState& state) {
                    const InventoryResult result = state.Equipment.EquipFromGrid(
                        m_Registry, slotId, state.Grid, state.SelectedInstanceId);
                    if (result != InventoryResult::Ok)
                    {
                        SetStatus(std::string("Equip failed: ") + InventoryResultLabel(result));
                        return false;
                    }
                    state.SelectedInstanceId = 0u;
                    SetStatus("Equipped item into " + slotId + " slot.");
                    return true;
                });
            }));

        body.AddChild(std::move(row));
    }
}

} // namespace GameEngine::InventorySystem
