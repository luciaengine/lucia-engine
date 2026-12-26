#include "InventorySystemInspector.h"

#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "EditorChangeNotifications.h"
#include "InspectorRegistry.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "InventorySystem.h"
#include "InventorySystemComponent.h"
#include "Types/FormatNumber.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Foldout.h"
#include "UI/Controls/IntField.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/TextField.h"
#include "UI/Controls/Toggle.h"
#include "UndoRedo/UndoRedoService.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::InventorySystem
{
namespace
{

using Comp = Components::InventorySystem;
using History = Editor::UndoRedoService;
using Snapshot = History::SnapshotTarget::Snapshot;

bool& SectionExpandedState(std::string_view key, bool expandedByDefault)
{
    static std::map<std::string, bool, std::less<>> s_Flags;
    if (auto it = s_Flags.find(key); it != s_Flags.end())
        return it->second;
    return s_Flags.emplace(std::string(key), expandedByDefault).first->second;
}

Foldout* AddSection(UIElement* parent, std::string_view key, std::string_view title, bool expandedByDefault)
{
    if (!parent)
        return nullptr;

    const std::string fullKey = "InventorySystem/" + std::string(key);
    bool& expanded = SectionExpandedState(fullKey, expandedByDefault);

    auto section = std::make_unique<Foldout>();
    Foldout* raw = section.get();
    raw->SetTitle(std::string(title));
    raw->AddClass("rp-foldout");
    raw->AddClass("inspector-component-section");
    if (UIElement* titleEl = InspectorDrag::FindChildByClass(raw->GetHeader(), "foldout-title"))
        titleEl->AddClass("inspector-component-section-title");
    raw->SetExpanded(expanded);
    raw->SetOnExpandedChanged([&expanded](Foldout&, bool nowExpanded) { expanded = nowExpanded; });
    parent->AddChild(std::move(section));
    return raw;
}

struct CompEditTarget
{
    ECS::World* World = nullptr;
    ECS::EntityHandle Entity{};
    Editor::EditorChangeNotifications* Notifications = nullptr;

    bool Write(const Comp& value) const
    {
        if (!World || !Entity.IsValid() || !World->IsValid(Entity))
            return false;
        auto* dst = World->GetComponentForWrite<Comp>(Entity);
        if (!dst)
            return false;
        std::memcpy(dst, &value, sizeof(Comp));
        return true;
    }

    static bool Capture(const CompEditTarget& target, Snapshot& bytes)
    {
        if (!target.World || !target.Entity.IsValid() || !target.World->IsValid(target.Entity))
            return false;
        const auto* src = target.World->GetComponent<Comp>(target.Entity);
        if (!src)
            return false;
        bytes.resize(sizeof(Comp));
        std::memcpy(bytes.data(), src, sizeof(Comp));
        return true;
    }

    static bool Restore(const CompEditTarget& target, const Snapshot& bytes)
    {
        if (bytes.size() != sizeof(Comp))
            return false;
        Comp value{};
        std::memcpy(&value, bytes.data(), sizeof(Comp));
        return target.Write(value);
    }

    static void Notify(const CompEditTarget& target, Editor::EditChangeKind kind)
    {
        if (target.Notifications)
            target.Notifications->NotifyComponentChange<Comp>(target.World, target.Entity, kind);
    }
};

CompEditTarget MakeTarget(const InspectorContext& ctx)
{
    ECS::World* world = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
    return CompEditTarget{world, ctx.Entity, ctx.ChangeNotifications};
}

void ExecuteDiscreteEdit(const InspectorContext& ctx,
                         const std::string& label,
                         const std::function<void(Comp&)>& mutate,
                         bool refreshInspector = false)
{
    const CompEditTarget target = MakeTarget(ctx);
    Snapshot before;
    if (!CompEditTarget::Capture(target, before))
        return;
    Comp next{};
    std::memcpy(&next, before.data(), sizeof(Comp));
    mutate(next);
    Snapshot after(sizeof(Comp));
    std::memcpy(after.data(), &next, sizeof(Comp));
    if (before == after)
        return;

    if (ctx.Undo)
    {
        ctx.Undo->Execute(std::make_unique<Editor::HistorySnapshotCommand>(
            label,
            History::SnapshotTarget(target, &CompEditTarget::Capture, &CompEditTarget::Restore, &CompEditTarget::Notify),
            std::move(before),
            std::move(after)));
    }
    else
    {
        if (target.Write(next))
            CompEditTarget::Notify(target, Editor::EditChangeKind::Commit);
    }

    if (refreshInspector && ctx.RequestInspectorRefresh)
        ctx.RequestInspectorRefresh();
}

void AddInteractiveSlider(UIElement* parent,
                          const InspectorContext& ctx,
                          const std::string& label,
                          float initial,
                          float minVal,
                          float maxVal,
                          const std::function<void(Comp&, float)>& setter,
                          const char* tooltip,
                          const char* unit = nullptr)
{
    auto edit = std::make_shared<History::InteractiveEdit>();
    auto apply = [ctx, edit, label, setter](float value, bool commit) {
        const CompEditTarget target = MakeTarget(ctx);
        if (!target.World || !target.Entity.IsValid() || !target.World->IsValid(target.Entity))
            return;
        const auto* current = target.World->GetComponent<Comp>(target.Entity);
        if (!current)
            return;
        Comp updated{};
        std::memcpy(&updated, current, sizeof(Comp));
        setter(updated, value);

        if (!ctx.Undo)
        {
            if (target.Write(updated))
                CompEditTarget::Notify(target, commit ? Editor::EditChangeKind::Commit : Editor::EditChangeKind::Preview);
            return;
        }
        if (!*edit)
        {
            *edit = ctx.Undo->BeginInteractiveEdit(
                "Edit " + label,
                History::SnapshotTarget(target, &CompEditTarget::Capture, &CompEditTarget::Restore, &CompEditTarget::Notify));
        }
        if (!*edit)
            return;
        if (commit)
        {
            target.Write(updated);
            edit->Commit();
        }
        else
        {
            edit->Preview([target, updated] { target.Write(updated); });
        }
    };

    auto row = InspectorDrag::AddFloatSliderRow(
        parent, label, initial, minVal, maxVal,
        [apply](float v) { apply(v, false); },
        [apply](float v) { apply(v, true); },
        tooltip, unit);
    InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, initial);
}

void AddToggleField(UIElement* parent,
                    const InspectorContext& ctx,
                    const std::string& label,
                    bool initial,
                    const std::function<void(Comp&, bool)>& setter,
                    const char* tooltip,
                    bool refresh = false)
{
    InspectorDrag::AddToggleRow(
        parent, label, initial,
        [ctx, label, setter, refresh](const bool& v) {
            ExecuteDiscreteEdit(ctx, "Toggle " + label, [setter, v](Comp& c) { setter(c, v); }, refresh);
        },
        tooltip);
}

void AddPreviewFoldout(UIElement* parent, const Comp& comp)
{
    Foldout* section = AddSection(parent, "preview", "Capacity & Sample Loadout Preview", true);
    if (!section)
        return;
    UIElement* body = section->GetContentContainer();
    if (!body)
        return;

    ItemPrototypeRegistry registry;
    registry.RegisterDefaults();

    const int32_t gridW = std::clamp(comp.GridWidth, 1, 32);
    const int32_t gridH = std::clamp(comp.GridHeight, 1, 32);
    const float maxWeight = std::max(0.0f, comp.MaxWeight);
    const float effectiveMaxWeight = comp.EnforceWeightLimit ? maxWeight : 100000.0f;

    GridInventory grid(gridW, gridH, effectiveMaxWeight);
    int placedCount = 0;
    if (comp.SeedDefaultLoadout)
    {
        const char* sampleIds[] = {
            "survey-scanner", "field-kit", "utility-wrench", "signal-beacon",
            "ration-pack", "energy-cell", "alloy-plate", "optical-module"
        };
        for (const char* protoId : sampleIds)
        {
            std::uint64_t id = 0u;
            const ItemPrototype* proto = registry.Find(protoId);
            int32_t qty = (proto && proto->MaxStackSize >= 6) ? 6 : 1;
            if (comp.MaxStackOverride > 0)
                qty = std::min(qty, comp.MaxStackOverride);
            if (grid.AutoPlaceNewItem(registry, protoId, qty, comp.AllowRotation, id) == InventoryResult::Ok)
                ++placedCount;
        }
    }

    const int enabledSlots =
        (comp.HasPrimarySlot ? 1 : 0) +
        (comp.HasSecondarySlot ? 1 : 0) +
        (comp.HasTorsoSlot ? 1 : 0) +
        (comp.HasUtilitySlot ? 1 : 0) +
        (comp.HasOpticSlot ? 1 : 0);

    InspectorUI::AddReadoutRow(
        body, "Cells", nullptr,
        std::to_string(grid.GetOccupiedCellCount()) + " / " + std::to_string(grid.GetTotalCellCount()) +
            " (" + FormatFixed(grid.GetOccupancyRatio() * 100.0f, 0) + "%)",
        "Occupied cells vs total grid capacity when seeded with default prototypes.");
    InspectorUI::AddReadoutRow(
        body, "Sample Weight", nullptr,
        FormatFixed(grid.GetCurrentWeight(registry), 2) + " / " +
            (comp.EnforceWeightLimit ? (FormatFixed(maxWeight, 1) + " kg") : std::string("Unlimited")),
        "Weight consumed by the sample loadout.");
    InspectorUI::AddReadoutRow(
        body, "Sample Items", nullptr,
        std::to_string(placedCount) + " fitted · " + std::to_string(enabledSlots) + " equipment slots",
        "Number of default sample items fitted into this grid and active typed equipment slots.");

    const std::string_view defaultProto = ReadFixedString(comp.DefaultPrototypeId, sizeof(comp.DefaultPrototypeId));
    if (const ItemPrototype* proto = registry.Find(defaultProto))
    {
        const GridSize size = proto->Footprint;
        InspectorUI::AddReadoutRow(
            body, "Default Item", nullptr,
            proto->DisplayName + " (" + std::to_string(size.Width) + "x" + std::to_string(size.Height) +
                ", " + FormatFixed(proto->WeightPerUnit, 2) + " kg)",
            "Footprint and unit weight of the configured default prototype.");
    }
}

} // namespace

void BuildInventorySystemInspector(const InspectorContext& ctx)
{
    ECS::World* world = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
    if (!ctx.Parent || !world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
        return;
    const auto* comp = world->GetComponent<Comp>(ctx.Entity);
    if (!comp)
        return;

    const Comp snapshot = *comp;

    // General section
    if (Foldout* general = AddSection(ctx.Parent, "general", "Container & Grid", true))
    {
        UIElement* body = general->GetContentContainer();
        if (TextField* labelField = InspectorUI::AddTextRow(
                body, "Container Label",
                std::string(ReadFixedString(snapshot.ContainerLabel, sizeof(snapshot.ContainerLabel))),
                "Display label for this entity's inventory container."))
        {
            labelField->SetOnValueChanged([ctx](const std::string& val) {
                ExecuteDiscreteEdit(ctx, "Edit Container Label",
                                    [val](Comp& c) { CopyFixedString(c.ContainerLabel, val); });
            });
        }

        auto addIntSlider = [&](const std::string& label,
                                int initial,
                                int minVal,
                                int maxVal,
                                const std::function<void(Comp&, int)>& setter,
                                const char* tooltip) {
            auto row = InspectorDrag::AddSliderWithIntValueRow(
                body, label, std::clamp(initial, minVal, maxVal), minVal, maxVal, tooltip);
            if (!row.Slider || !row.ValueField)
                return;
            auto edit = std::make_shared<History::InteractiveEdit>();
            auto apply = [ctx, edit, label, setter, minVal, maxVal](int v, bool commit) {
                const int clamped = std::clamp(v, minVal, maxVal);
                const CompEditTarget target = MakeTarget(ctx);
                if (!target.World || !target.Entity.IsValid() || !target.World->IsValid(target.Entity))
                    return;
                const auto* current = target.World->GetComponent<Comp>(target.Entity);
                if (!current)
                    return;
                Comp updated{};
                std::memcpy(&updated, current, sizeof(Comp));
                setter(updated, clamped);

                if (!ctx.Undo)
                {
                    if (target.Write(updated))
                        CompEditTarget::Notify(target, commit ? Editor::EditChangeKind::Commit : Editor::EditChangeKind::Preview);
                    if (commit && ctx.RequestInspectorRefresh)
                        ctx.RequestInspectorRefresh();
                    return;
                }
                if (!*edit)
                {
                    *edit = ctx.Undo->BeginInteractiveEdit(
                        "Change " + label,
                        History::SnapshotTarget(target, &CompEditTarget::Capture, &CompEditTarget::Restore, &CompEditTarget::Notify));
                }
                if (!*edit)
                    return;
                if (commit)
                {
                    target.Write(updated);
                    edit->Commit();
                    if (ctx.RequestInspectorRefresh)
                        ctx.RequestInspectorRefresh();
                }
                else
                {
                    edit->Preview([target, updated] { target.Write(updated); });
                }
            };
            row.Slider->SetOnValueChanging([field = row.ValueField, apply, minVal, maxVal](const float& v) {
                const int iv = std::clamp(static_cast<int>(std::lround(v)), minVal, maxVal);
                field->SetValueWithoutNotify(iv);
                apply(iv, false);
            });
            row.Slider->SetOnValueChanged([field = row.ValueField, apply, minVal, maxVal](const float& v) {
                const int iv = std::clamp(static_cast<int>(std::lround(v)), minVal, maxVal);
                field->SetValueWithoutNotify(iv);
                apply(iv, true);
            });
            row.ValueField->SetOnValueChanged([slider = row.Slider, field = row.ValueField, apply, minVal, maxVal](const int& v) {
                const int iv = std::clamp(v, minVal, maxVal);
                slider->SetValueWithoutNotify(static_cast<float>(iv));
                field->SetValueWithoutNotify(iv);
                apply(iv, true);
            });
        };

        addIntSlider("Grid Width", snapshot.GridWidth, 1, 32,
                     [](Comp& c, int v) { c.GridWidth = v; },
                     "Number of horizontal cells in the 2D grid inventory.");
        addIntSlider("Grid Height", snapshot.GridHeight, 1, 32,
                     [](Comp& c, int v) { c.GridHeight = v; },
                     "Number of vertical cells in the 2D grid inventory.");

        AddInteractiveSlider(body, ctx, "Max Weight", snapshot.MaxWeight, 0.0f, 500.0f,
                             [](Comp& c, float v) { c.MaxWeight = std::max(0.0f, v); },
                             "Maximum allowed carried weight in kilograms.", "kg");

        InspectorDrag::AddIntRowWithDrag(
            body, "Stack Limit Override", snapshot.MaxStackOverride,
            [](int) {},
            [ctx](int v) {
                const int clamped = std::clamp(v, 0, 9999);
                ExecuteDiscreteEdit(ctx, "Change Stack Limit Override",
                                    [clamped](Comp& c) { c.MaxStackOverride = clamped; }, true);
            },
            0, "0 uses each item prototype's MaxStackSize; positive values cap stack size.");
    }

    // Rules section
    if (Foldout* rules = AddSection(ctx.Parent, "rules", "Placement & Rules", true))
    {
        UIElement* body = rules->GetContentContainer();
        AddToggleField(body, ctx, "Allow 90-deg Rotation", snapshot.AllowRotation,
                       [](Comp& c, bool v) { c.AllowRotation = v; },
                       "Allow auto-placement and players to rotate rotatable items 90 degrees.", true);
        AddToggleField(body, ctx, "Enforce Weight Limit", snapshot.EnforceWeightLimit,
                       [](Comp& c, bool v) { c.EnforceWeightLimit = v; },
                       "Reject additions and swaps that exceed Max Weight.", true);
        AddToggleField(body, ctx, "Auto-Pack Largest First", snapshot.AutoPackLargestFirst,
                       [](Comp& c, bool v) { c.AutoPackLargestFirst = v; },
                       "Sort items largest-footprint-first when running Auto-Pack.");
        AddToggleField(body, ctx, "Seed Default Loadout", snapshot.SeedDefaultLoadout,
                       [](Comp& c, bool v) { c.SeedDefaultLoadout = v; },
                       "Populate initial default sample items in the container preview.", true);

        ItemPrototypeRegistry registry;
        registry.RegisterDefaults();
        const std::vector<const ItemPrototype*> prototypes = registry.ListSorted();
        std::vector<Dropdown::Option> protoOptions;
        int selectedIndex = 0;
        const std::string_view currentProto = ReadFixedString(snapshot.DefaultPrototypeId, sizeof(snapshot.DefaultPrototypeId));
        for (std::size_t i = 0; i < prototypes.size(); ++i)
        {
            const ItemPrototype* proto = prototypes[i];
            protoOptions.push_back({
                proto->Id,
                proto->DisplayName + " (" + std::to_string(proto->Footprint.Width) + "x" + std::to_string(proto->Footprint.Height) + ")"
            });
            if (proto->Id == currentProto)
                selectedIndex = static_cast<int>(i);
        }
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body, "Default Prototype", protoOptions, selectedIndex,
                "Default item prototype used for quick-add and inspection."))
        {
            dd->SetOnValueChanged([ctx](const std::string& val) {
                ExecuteDiscreteEdit(ctx, "Change Default Prototype",
                                    [val](Comp& c) { CopyFixedString(c.DefaultPrototypeId, val); }, true);
            });
        }

        if (TextField* tagField = InspectorUI::AddTextRow(
                body, "Tag Filter",
                std::string(ReadFixedString(snapshot.TagFilter, sizeof(snapshot.TagFilter))),
                "Optional item tag filter (empty accepts all tags)."))
        {
            tagField->SetOnValueChanged([ctx](const std::string& val) {
                ExecuteDiscreteEdit(ctx, "Edit Tag Filter",
                                    [val](Comp& c) { CopyFixedString(c.TagFilter, val); });
            });
        }
    }

    // Typed equipment slots section
    if (Foldout* slots = AddSection(ctx.Parent, "equipment", "Typed Equipment Slots", false))
    {
        UIElement* body = slots->GetContentContainer();
        AddToggleField(body, ctx, "Primary Slot", snapshot.HasPrimarySlot,
                       [](Comp& c, bool v) { c.HasPrimarySlot = v; },
                       "Enable typed equipment slot accepting 'primary' tag.", true);
        AddToggleField(body, ctx, "Secondary Slot", snapshot.HasSecondarySlot,
                       [](Comp& c, bool v) { c.HasSecondarySlot = v; },
                       "Enable typed equipment slot accepting 'secondary' tag.", true);
        AddToggleField(body, ctx, "Torso Slot", snapshot.HasTorsoSlot,
                       [](Comp& c, bool v) { c.HasTorsoSlot = v; },
                       "Enable typed equipment slot accepting 'torso' tag.", true);
        AddToggleField(body, ctx, "Utility Slot", snapshot.HasUtilitySlot,
                       [](Comp& c, bool v) { c.HasUtilitySlot = v; },
                       "Enable typed equipment slot accepting 'utility' tag.", true);
        AddToggleField(body, ctx, "Optic Slot", snapshot.HasOpticSlot,
                       [](Comp& c, bool v) { c.HasOpticSlot = v; },
                       "Enable typed equipment slot accepting 'optic' tag.", true);
    }

    AddPreviewFoldout(ctx.Parent, snapshot);

    InspectorUI::AddActionButton(
        ctx.Parent, "inventory-system-reset-row", "Reset Defaults",
        [ctx]() {
            ExecuteDiscreteEdit(ctx, "Reset Inventory System Defaults",
                                [](Comp& c) { c = Comp{}; }, true);
        },
        "Restore default grid size, weight limit, rules, and equipment slot flags.");
}

} // namespace GameEngine::InventorySystem
