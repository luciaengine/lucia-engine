#include "KonstruktStructureInspector.h"

#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "EditorChangeNotifications.h"
#include "InspectorRegistry.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "KonstruktCatalog.h"
#include "KonstruktComponent.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/FloatField.h"
#include "UI/Controls/IntField.h"
#include "UI/Controls/Slider.h"
#include "UI/Controls/Toggle.h"
#include "UndoRedo/UndoRedoService.h"

#include <algorithm>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace GameEngine::KonstruktJs
{
namespace
{

using Comp = Components::KonstruktStructure;
using History = Editor::UndoRedoService;
using Snapshot = History::SnapshotTarget::Snapshot;

ECS::World* ResolveWorld(const InspectorContext& ctx)
{
    return ctx.GetWorld ? ctx.GetWorld() : ctx.World;
}

struct ComponentEditTarget
{
    ECS::World* World = nullptr;
    ECS::EntityHandle Entity{};
    Editor::EditorChangeNotifications* Notifications = nullptr;

    bool IsValid() const
    {
        return World && Entity.IsValid() && World->IsValid(Entity) && World->HasComponent<Comp>(Entity);
    }

    static bool Capture(const ComponentEditTarget& target, Snapshot& bytes)
    {
        if (!target.IsValid())
            return false;
        const Comp* comp = target.World->GetComponent<Comp>(target.Entity);
        if (!comp)
            return false;
        bytes.resize(sizeof(Comp));
        std::memcpy(bytes.data(), comp, sizeof(Comp));
        return true;
    }

    static bool Restore(const ComponentEditTarget& target, const Snapshot& bytes)
    {
        if (!target.IsValid() || bytes.size() != sizeof(Comp))
            return false;
        Comp restored{};
        std::memcpy(&restored, bytes.data(), sizeof(Comp));
        SanitizeKonstruktComponent(restored);
        target.World->AddComponentImmediate(target.Entity, restored);
        return true;
    }

    static void Notify(const ComponentEditTarget& target, Editor::EditChangeKind kind)
    {
        if (target.Notifications)
            target.Notifications->NotifyComponentChange<Comp>(target.World, target.Entity, kind);
    }
};

void ApplyImmediate(const InspectorContext& ctx,
                    const std::string& label,
                    const std::function<void(Comp&)>& mutate,
                    bool refresh = false)
{
    ECS::World* world = ResolveWorld(ctx);
    if (!world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
        return;
    const Comp* existing = world->GetComponent<Comp>(ctx.Entity);
    if (!existing)
        return;

    auto write = [&]() {
        Comp next = *existing;
        mutate(next);
        SanitizeKonstruktComponent(next);
        if (next == *existing)
            return;
        next.Revision = existing->Revision + 1u;
        world->AddComponentImmediate(ctx.Entity, next);
    };

    if (!ctx.Undo)
    {
        write();
        if (ctx.ChangeNotifications)
            ctx.ChangeNotifications->NotifyComponentCommit<Comp>(world, ctx.Entity);
        if (refresh && ctx.RequestInspectorRefresh)
            ctx.RequestInspectorRefresh();
        return;
    }

    ComponentEditTarget target{world, ctx.Entity, ctx.ChangeNotifications};
    auto edit = ctx.Undo->BeginInteractiveEdit(
        label,
        History::SnapshotTarget(target, ComponentEditTarget::Capture,
                                ComponentEditTarget::Restore, ComponentEditTarget::Notify));
    if (!edit)
    {
        write();
        ComponentEditTarget::Notify(target, Editor::EditChangeKind::Commit);
    }
    else
    {
        write();
        edit.Commit();
    }
    if (refresh && ctx.RequestInspectorRefresh)
        ctx.RequestInspectorRefresh();
}

void ApplyPreview(const InspectorContext& ctx,
                  const std::shared_ptr<History::InteractiveEdit>& edit,
                  const std::shared_ptr<Comp>& gestureStart,
                  const std::string& label,
                  const std::function<void(Comp&)>& mutate)
{
    ECS::World* world = ResolveWorld(ctx);
    if (!world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
        return;
    const Comp* cur = world->GetComponent<Comp>(ctx.Entity);
    if (!cur)
        return;

    if (!*edit)
        *gestureStart = *cur;

    auto writeValue = [world, entity = ctx.Entity, mutate]() {
        if (const Comp* existing = world->GetComponent<Comp>(entity))
        {
            Comp next = *existing;
            mutate(next);
            SanitizeKonstruktComponent(next);
            next.Revision = existing->Revision + 1u;
            world->AddComponentImmediate(entity, next);
        }
    };

    if (!ctx.Undo)
    {
        writeValue();
        if (ctx.ChangeNotifications)
            ctx.ChangeNotifications->NotifyComponentChange<Comp>(world, ctx.Entity, Editor::EditChangeKind::Preview);
        return;
    }

    ComponentEditTarget target{world, ctx.Entity, ctx.ChangeNotifications};
    if (!*edit)
    {
        *edit = ctx.Undo->BeginInteractiveEdit(
            label,
            History::SnapshotTarget(target, ComponentEditTarget::Capture,
                                    ComponentEditTarget::Restore, ComponentEditTarget::Notify));
    }
    if (!*edit)
    {
        writeValue();
        ComponentEditTarget::Notify(target, Editor::EditChangeKind::Preview);
        return;
    }
    edit->Preview([writeValue] { writeValue(); });
}

void ApplyCommit(const InspectorContext& ctx,
                 const std::shared_ptr<History::InteractiveEdit>& edit,
                 const std::shared_ptr<Comp>& gestureStart,
                 const std::string& label,
                 const std::function<void(Comp&)>& mutate)
{
    ECS::World* world = ResolveWorld(ctx);
    if (!world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
        return;
    const Comp* cur = world->GetComponent<Comp>(ctx.Entity);
    if (!cur)
        return;

    auto writeValue = [world, entity = ctx.Entity, mutate]() {
        if (const Comp* existing = world->GetComponent<Comp>(entity))
        {
            Comp next = *existing;
            mutate(next);
            SanitizeKonstruktComponent(next);
            next.Revision = existing->Revision + 1u;
            world->AddComponentImmediate(entity, next);
        }
    };

    if (!ctx.Undo)
    {
        writeValue();
        if (ctx.ChangeNotifications)
            ctx.ChangeNotifications->NotifyComponentCommit<Comp>(world, ctx.Entity);
        return;
    }

    if (!*edit)
    {
        *gestureStart = *cur;
        ComponentEditTarget target{world, ctx.Entity, ctx.ChangeNotifications};
        *edit = ctx.Undo->BeginInteractiveEdit(
            label,
            History::SnapshotTarget(target, ComponentEditTarget::Capture,
                                    ComponentEditTarget::Restore, ComponentEditTarget::Notify));
    }
    writeValue();
    if (*edit)
    {
        edit->Commit();
        *edit = History::InteractiveEdit{};
    }
}

void ApplyCancel(const InspectorContext& ctx,
                 const std::shared_ptr<History::InteractiveEdit>& edit,
                 const std::shared_ptr<Comp>& gestureStart,
                 Slider* slider,
                 FloatField* field,
                 const std::function<float(const Comp&)>& getter)
{
    ECS::World* world = ResolveWorld(ctx);
    if (*edit)
    {
        edit->Cancel();
        *edit = History::InteractiveEdit{};
    }
    else if (world && ctx.Entity.IsValid() && world->IsValid(ctx.Entity))
    {
        Comp restored = *gestureStart;
        SanitizeKonstruktComponent(restored);
        world->AddComponentImmediate(ctx.Entity, restored);
        if (ctx.ChangeNotifications)
            ctx.ChangeNotifications->NotifyComponentChange<Comp>(world, ctx.Entity, Editor::EditChangeKind::Preview);
    }

    if (world && ctx.Entity.IsValid() && world->IsValid(ctx.Entity))
    {
        if (const Comp* cur = world->GetComponent<Comp>(ctx.Entity))
        {
            const float v = getter(*cur);
            if (slider)
                slider->SetValueWithoutNotify(v);
            if (field)
                field->SetValueWithoutNotify(v);
        }
    }
}

} // namespace

void BuildKonstruktStructureInspector(const InspectorContext& ctx)
{
    ECS::World* world = ResolveWorld(ctx);
    if (!ctx.Parent || !world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
        return;
    const Comp* comp = world->GetComponent<Comp>(ctx.Entity);
    if (!comp)
        return;

    const Comp snapshot = *comp;
    const StructurePreset& activePreset = GetPreset(static_cast<StructureKind>(snapshot.Kind));
    const auto catalog = GetStructureCatalog();

    // Structure preset dropdown (all 108 upstream generators)
    {
        UIElement* row = InspectorUI::AddRow(ctx.Parent);
        InspectorUI::AddLabel(row, "Structure");
        UIElement* cell = InspectorUI::AddFieldContainer(row);
        auto dd = std::make_unique<Dropdown>();
        dd->AddClass("inspector-dropdown");
        std::vector<Dropdown::Option> opts;
        opts.reserve(catalog.size());
        for (std::size_t i = 0u; i < catalog.size(); ++i)
        {
            const StructurePreset& p = catalog[i];
            std::string label = std::string(GetFamilyName(p.Family)) + " / " + p.DisplayName;
            opts.push_back({std::to_string(i), std::move(label)});
        }
        const int selected = std::clamp(static_cast<int>(snapshot.Kind), 0, static_cast<int>(catalog.size()) - 1);
        dd->SetOptions(opts, selected);
        dd->SetOnValueChanged([ctx](const std::string& val) {
            int idx = 0;
            try { idx = std::stoi(val); } catch (...) { return; }
            idx = std::clamp(idx, 0, static_cast<int>(StructureKind::Count) - 1);
            ApplyImmediate(ctx, "Change Structure Preset",
                           [idx](Comp& c) { ApplyPresetDefaults(c, static_cast<StructureKind>(idx)); },
                           /*refresh=*/true);
        });
        cell->AddChild(std::move(dd));
    }

    // Detail dropdown (Full / Low)
    {
        UIElement* row = InspectorUI::AddRow(ctx.Parent);
        InspectorUI::AddLabel(row, "Detail");
        UIElement* cell = InspectorUI::AddFieldContainer(row);
        auto dd = std::make_unique<Dropdown>();
        dd->AddClass("inspector-dropdown");
        std::vector<Dropdown::Option> opts = {{"0", "Full"}, {"1", "Low"}};
        dd->SetOptions(opts, snapshot.Detail == 1u ? 1 : 0);
        dd->SetOnValueChanged([ctx](const std::string& val) {
            const uint8_t detail = (val == "1") ? 1u : 0u;
            ApplyImmediate(ctx, "Change Structure Detail",
                           [detail](Comp& c) { c.Detail = detail; });
        });
        cell->AddChild(std::move(dd));
    }

    // Seed
    {
        auto field = std::make_unique<IntField>();
        field->SetValueWithoutNotify(static_cast<int>(snapshot.Seed));
        field->SetOnValueChanged([ctx](const int& v) {
            ApplyImmediate(ctx, "Edit Structure Seed",
                           [v](Comp& c) { c.Seed = static_cast<uint32_t>(std::max(0, v)); });
        });
        InspectorUI::AddFieldRow(ctx.Parent, "Seed", std::move(field),
                                 "Deterministic seed for procedural structure variation.");
    }

    auto addLiveFloatRow = [&](const char* label,
                               float low,
                               float high,
                               float defaultVal,
                               std::function<float(const Comp&)> getter,
                               std::function<void(Comp&, float)> setter,
                               const char* unit = nullptr) {
        auto edit = std::make_shared<History::InteractiveEdit>();
        auto gestureStart = std::make_shared<Comp>(snapshot);
        const float initial = getter(snapshot);
        const std::string editLabel = std::string("Edit Structure ") + label;

        auto row = InspectorDrag::AddFloatSliderRow(
            ctx.Parent,
            label,
            initial,
            low,
            high,
            [ctx, edit, gestureStart, editLabel, setter](float value) {
                ApplyPreview(ctx, edit, gestureStart, editLabel,
                             [setter, value](Comp& c) { setter(c, value); });
            },
            [ctx, edit, gestureStart, editLabel, setter](float value) {
                ApplyCommit(ctx, edit, gestureStart, editLabel,
                            [setter, value](Comp& c) { setter(c, value); });
            },
            nullptr,
            unit);

        row.Slider->SetOnCancel([ctx, edit, gestureStart, slider = row.Slider, field = row.ValueField, getter]() {
            ApplyCancel(ctx, edit, gestureStart, slider, field, getter);
        });
        InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, defaultVal);
    };

    addLiveFloatRow("Length", 0.5f, 40.0f, activePreset.DefaultLength,
                    [](const Comp& c) { return c.Length; },
                    [](Comp& c, float v) { c.Length = v; }, "m");
    addLiveFloatRow("Width", 0.12f, 16.0f, activePreset.DefaultWidth,
                    [](const Comp& c) { return c.Width; },
                    [](Comp& c, float v) { c.Width = v; }, "m");
    addLiveFloatRow("Height", 0.08f, 8.0f, activePreset.DefaultHeight,
                    [](const Comp& c) { return c.Height; },
                    [](Comp& c, float v) { c.Height = v; }, "m");
    addLiveFloatRow("Bay Spacing", 0.25f, 6.0f, activePreset.DefaultBay,
                    [](const Comp& c) { return c.BaySpacing; },
                    [](Comp& c, float v) { c.BaySpacing = v; }, "m");
    addLiveFloatRow("Curve", -4.0f, 4.0f, 0.0f,
                    [](const Comp& c) { return c.CurveAmplitude; },
                    [](Comp& c, float v) { c.CurveAmplitude = v; }, "m");
    addLiveFloatRow("Slope X", -0.25f, 0.25f, 0.0f,
                    [](const Comp& c) { return c.SlopeX; },
                    [](Comp& c, float v) { c.SlopeX = v; });
    addLiveFloatRow("Slope Z", -0.25f, 0.25f, 0.0f,
                    [](const Comp& c) { return c.SlopeZ; },
                    [](Comp& c, float v) { c.SlopeZ = v; });

    if (activePreset.Family == StructureFamily::Bridge)
    {
        addLiveFloatRow("Deck Rise", 0.0f, 2.5f, 0.28f,
                        [](const Comp& c) { return c.DeckRise; },
                        [](Comp& c, float v) { c.DeckRise = v; }, "m");
        addLiveFloatRow("Arch Rise", 0.05f, 2.5f, 0.88f,
                        [](const Comp& c) { return c.ArchRise; },
                        [](Comp& c, float v) { c.ArchRise = v; }, "m");
        addLiveFloatRow("Freeboard", 0.0f, 2.5f, 0.45f,
                        [](const Comp& c) { return c.Freeboard; },
                        [](Comp& c, float v) { c.Freeboard = v; }, "m");
    }
    if (activePreset.SupportsWater)
    {
        addLiveFloatRow("Water Level", -4.0f, 4.0f, -0.35f,
                        [](const Comp& c) { return c.WaterLevel; },
                        [](Comp& c, float v) { c.WaterLevel = v; }, "m");
    }

    if (activePreset.Family == StructureFamily::Fence)
    {
        auto edit = std::make_shared<History::InteractiveEdit>();
        auto gestureStart = std::make_shared<Comp>(snapshot);
        auto row = InspectorDrag::AddFloatSliderRow(
            ctx.Parent,
            "Rail Rows",
            static_cast<float>(snapshot.RailRows),
            1.0f,
            5.0f,
            [ctx, edit, gestureStart](float value) {
                const int rows = std::clamp(static_cast<int>(value + 0.5f), 1, 5);
                ApplyPreview(ctx, edit, gestureStart, "Edit Structure Rail Rows",
                             [rows](Comp& c) { c.RailRows = rows; });
            },
            [ctx, edit, gestureStart](float value) {
                const int rows = std::clamp(static_cast<int>(value + 0.5f), 1, 5);
                ApplyCommit(ctx, edit, gestureStart, "Edit Structure Rail Rows",
                            [rows](Comp& c) { c.RailRows = rows; });
            });
        row.Slider->SetOnCancel([ctx, edit, gestureStart, slider = row.Slider, field = row.ValueField]() {
            ApplyCancel(ctx, edit, gestureStart, slider, field,
                        [](const Comp& c) { return static_cast<float>(c.RailRows); });
        });
        InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, 2.0f);

        UIElement* tRow = InspectorUI::AddRow(ctx.Parent);
        InspectorUI::AddLabel(tRow, "Include Gate");
        UIElement* tCell = InspectorUI::AddFieldContainer(tRow);
        auto toggle = std::make_unique<Toggle>();
        toggle->SetChecked(snapshot.HasGate);
        toggle->SetOnValueChanged([ctx](const bool& v) {
            ApplyImmediate(ctx, "Toggle Structure Gate", [v](Comp& c) { c.HasGate = v; });
        });
        tCell->AddChild(std::move(toggle));
    }

    // Casts Shadows toggle
    {
        UIElement* row = InspectorUI::AddRow(ctx.Parent);
        InspectorUI::AddLabel(row, "Casts Shadows");
        UIElement* cell = InspectorUI::AddFieldContainer(row);
        auto toggle = std::make_unique<Toggle>();
        toggle->SetChecked(snapshot.CastsShadows);
        toggle->SetOnValueChanged([ctx](const bool& v) {
            ApplyImmediate(ctx, "Toggle Structure Shadows",
                           [v](Comp& c) { c.CastsShadows = v; });
        });
        cell->AddChild(std::move(toggle));
    }
}

} // namespace GameEngine::KonstruktJs
