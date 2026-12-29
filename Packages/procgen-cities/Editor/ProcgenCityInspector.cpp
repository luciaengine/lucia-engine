#include "ProcgenCityInspector.h"

#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "EditorChangeNotifications.h"
#include "InspectorRegistry.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "ProcgenCitiesPipeline.h"
#include "ProcgenCityComponent.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/IntField.h"
#include "UI/Controls/Toggle.h"
#include "UndoRedo/IEditorCommand.h"
#include "UndoRedo/UndoRedoService.h"

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

namespace GameEngine::ProcgenCities
{
namespace
{

void NotifyChanged(Editor::EditorChangeNotifications* notifications,
                   ECS::World* world,
                   ECS::EntityHandle entity,
                   bool preview)
{
    if (!notifications || !world)
        return;
    Editor::EditorChangeNotifications::ComponentChangedEvent ev{};
    ev.world = world;
    ev.entity = entity;
    ev.componentType = ECS::GetComponentTypeId<Components::ProcgenCity>();
    ev.kind = preview ? Editor::EditorChangeNotifications::ChangeKind::Preview
                      : Editor::EditorChangeNotifications::ChangeKind::Commit;
    notifications->NotifyComponentChanged(ev);
}

class ModifyProcgenCityCommand final : public Editor::IEditorCommand
{
public:
    ModifyProcgenCityCommand(ECS::World* world,
                             ECS::EntityHandle entity,
                             Components::ProcgenCity before,
                             Components::ProcgenCity after,
                             std::string label,
                             Editor::EditorChangeNotifications* notifications)
        : m_World(world)
        , m_Entity(entity)
        , m_Before(before)
        , m_After(after)
        , m_Label(std::move(label))
        , m_Notifications(notifications)
    {
    }

    const char* GetName() const override { return m_Label.c_str(); }
    std::string GetDescription() const override { return m_Label; }

    void Do() override { Apply(m_After); }
    void Undo() override { Apply(m_Before); }

private:
    void Apply(const Components::ProcgenCity& value)
    {
        if (!m_World || !m_Entity.IsValid() || !m_World->IsValid(m_Entity))
            return;
        m_World->AddComponentImmediate(m_Entity, value);
        NotifyChanged(m_Notifications, m_World, m_Entity, false);
    }

    ECS::World* m_World = nullptr;
    ECS::EntityHandle m_Entity{};
    Components::ProcgenCity m_Before{};
    Components::ProcgenCity m_After{};
    std::string m_Label;
    Editor::EditorChangeNotifications* m_Notifications = nullptr;
};

void CommitComponent(const InspectorContext& ctx,
                     const Components::ProcgenCity& before,
                     Components::ProcgenCity after,
                     const std::string& label,
                     bool refresh = false)
{
    ECS::World* world = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
    if (!world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
        return;
    SanitizeCityComponent(after);
    if (after == before)
        return;
    after.Revision = before.Revision + 1u;

    if (ctx.Undo)
    {
        ctx.Undo->Execute(std::make_unique<ModifyProcgenCityCommand>(
            world, ctx.Entity, before, after, label, ctx.ChangeNotifications));
    }
    else
    {
        world->AddComponentImmediate(ctx.Entity, after);
        NotifyChanged(ctx.ChangeNotifications, world, ctx.Entity, false);
    }
    if (refresh && ctx.RequestInspectorRefresh)
        ctx.RequestInspectorRefresh();
}

void PreviewComponent(const InspectorContext& ctx, Components::ProcgenCity after)
{
    ECS::World* world = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
    if (!world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
        return;
    SanitizeCityComponent(after);
    world->AddComponentImmediate(ctx.Entity, after);
    NotifyChanged(ctx.ChangeNotifications, world, ctx.Entity, true);
}

} // namespace

void BuildProcgenCityInspector(const InspectorContext& ctx)
{
    ECS::World* world = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
    if (!ctx.Parent || !world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
        return;
    const auto* comp = world->GetComponent<Components::ProcgenCity>(ctx.Entity);
    if (!comp)
        return;

    const Components::ProcgenCity snapshot = *comp;

    // Plan dropdown
    {
        UIElement* row = InspectorUI::AddRow(ctx.Parent);
        InspectorUI::AddLabel(row, "Plan");
        UIElement* cell = InspectorUI::AddFieldContainer(row);
        auto dd = std::make_unique<Dropdown>();
        dd->AddClass("inspector-dropdown");
        std::vector<Dropdown::Option> opts;
        opts.reserve(kCityPresets.size());
        for (std::size_t i = 0; i < kCityPresets.size(); ++i)
            opts.push_back({std::to_string(i), kCityPresets[i].Label});
        const int selected = std::clamp(static_cast<int>(snapshot.Plan), 0, static_cast<int>(kCityPresets.size()) - 1);
        dd->SetOptions(opts, selected);
        dd->SetOnValueChanged([ctx, snapshot](const std::string& val) {
            try
            {
                const int idx = std::clamp(std::stoi(val), 0, static_cast<int>(CityPlan::Count) - 1);
                const CitySettings preset = LoadCityPlan(static_cast<CityPlan>(idx));
                Components::ProcgenCity next = MakeCityComponent(preset, snapshot.MaxBuildings);
                next.CastsShadows = snapshot.CastsShadows;
                CommitComponent(ctx, snapshot, next, "Change City Plan", true);
            }
            catch (...) {}
        });
        cell->AddChild(std::move(dd));
    }

    // Seed
    {
        auto field = std::make_unique<IntField>();
        field->SetValueWithoutNotify(static_cast<int>(snapshot.Seed));
        field->SetOnValueChanged([ctx, snapshot](const int& v) {
            Components::ProcgenCity next = snapshot;
            next.Seed = static_cast<uint32_t>(std::max(0, v));
            CommitComponent(ctx, snapshot, next, "Edit City Seed");
        });
        InspectorUI::AddFieldRow(ctx.Parent, "Seed", std::move(field),
                                 "Deterministic seed for procedural city layout.");
    }

    auto addFloatRow = [&](const char* label, float current, float low, float high, auto setter) {
        auto initial = std::make_shared<Components::ProcgenCity>(snapshot);
        auto dragging = std::make_shared<bool>(false);
        auto onPreview = [ctx, setter, initial, dragging](float value) {
            ECS::World* w = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
            if (!w || !w->IsValid(ctx.Entity)) return;
            const auto* cur = w->GetComponent<Components::ProcgenCity>(ctx.Entity);
            if (!cur) return;
            if (!*dragging) { *initial = *cur; *dragging = true; }
            Components::ProcgenCity next = *cur;
            setter(next, value);
            PreviewComponent(ctx, next);
        };
        auto onCommit = [ctx, label, setter, initial, dragging](float value) {
            ECS::World* w = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
            if (!w || !w->IsValid(ctx.Entity)) return;
            const auto* cur = w->GetComponent<Components::ProcgenCity>(ctx.Entity);
            if (!cur) return;
            const Components::ProcgenCity before = *dragging ? *initial : *cur;
            *dragging = false;
            Components::ProcgenCity next = before;
            setter(next, value);
            CommitComponent(ctx, before, next, std::string("Edit City ") + label);
        };
        auto row = InspectorDrag::AddFloatSliderRow(
            ctx.Parent, label, current, low, high, onPreview, onCommit, nullptr);
        if (row.Slider)
        {
            row.Slider->SetOnCancel([ctx, initial, dragging]() {
                if (!*dragging)
                    return;
                *dragging = false;
                PreviewComponent(ctx, *initial);
            });
        }
        InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, current);
    };

    auto addIntRow = [&](const char* label, int current, int low, int high, auto setter) {
        auto initial = std::make_shared<Components::ProcgenCity>(snapshot);
        auto dragging = std::make_shared<bool>(false);
        auto lastValue = std::make_shared<int>(std::clamp(current, low, high));
        auto onPreview = [ctx, low, high, setter, initial, dragging, lastValue](float value) {
            ECS::World* w = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
            if (!w || !w->IsValid(ctx.Entity)) return;
            const auto* cur = w->GetComponent<Components::ProcgenCity>(ctx.Entity);
            if (!cur) return;
            const int rounded = std::clamp(static_cast<int>(value + 0.5f), low, high);
            if (!*dragging)
            {
                *initial = *cur;
                *dragging = true;
                *lastValue = rounded;
            }
            else if (rounded == *lastValue)
            {
                return;
            }
            *lastValue = rounded;
            Components::ProcgenCity next = *cur;
            setter(next, rounded);
            PreviewComponent(ctx, next);
        };
        auto onCommit = [ctx, label, low, high, setter, initial, dragging](float value) {
            ECS::World* w = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
            if (!w || !w->IsValid(ctx.Entity)) return;
            const auto* cur = w->GetComponent<Components::ProcgenCity>(ctx.Entity);
            if (!cur) return;
            const Components::ProcgenCity before = *dragging ? *initial : *cur;
            *dragging = false;
            Components::ProcgenCity next = before;
            setter(next, std::clamp(static_cast<int>(value + 0.5f), low, high));
            CommitComponent(ctx, before, next, std::string("Edit City ") + label);
        };
        auto row = InspectorDrag::AddFloatSliderRow(
            ctx.Parent, label, static_cast<float>(current),
            static_cast<float>(low), static_cast<float>(high),
            onPreview, onCommit, nullptr);
        if (row.Slider)
        {
            row.Slider->SetOnCancel([ctx, initial, dragging]() {
                if (!*dragging)
                    return;
                *dragging = false;
                PreviewComponent(ctx, *initial);
            });
        }
        InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, static_cast<float>(current));
    };

    addFloatRow("World Radius (m)", snapshot.WorldRadius, 30.0f, 300.0f,
                [](Components::ProcgenCity& c, float v) { c.WorldRadius = v; });
    addFloatRow("Grid Angle (deg)", snapshot.GridAngleDegrees, -90.0f, 90.0f,
                [](Components::ProcgenCity& c, float v) { c.GridAngleDegrees = v; });
    addFloatRow("Street Bend", snapshot.StreetBend, 0.0f, 1.0f,
                [](Components::ProcgenCity& c, float v) { c.StreetBend = v; });
    addFloatRow("Radial Blend", snapshot.RadialBlend, 0.0f, 1.0f,
                [](Components::ProcgenCity& c, float v) { c.RadialBlend = v; });
    addFloatRow("Highway Spacing", snapshot.HighwaySpacing, 20.0f, 120.0f,
                [](Components::ProcgenCity& c, float v) { c.HighwaySpacing = v; });
    addFloatRow("Local Spacing", snapshot.LocalSpacing, 10.0f, 60.0f,
                [](Components::ProcgenCity& c, float v) { c.LocalSpacing = v; });
    addFloatRow("Floor Height (m)", snapshot.FloorHeight, 2.2f, 6.0f,
                [](Components::ProcgenCity& c, float v) { c.FloorHeight = v; });
    addIntRow("Commercial Max Floors", snapshot.CommercialMaxFloors, 2, 30,
              [](Components::ProcgenCity& c, int v) { c.CommercialMaxFloors = v; });
    addIntRow("Residential Max Floors", snapshot.ResidentialMaxFloors, 1, 16,
              [](Components::ProcgenCity& c, int v) { c.ResidentialMaxFloors = v; });
    addIntRow("Max Buildings", snapshot.MaxBuildings, 4, 200,
              [](Components::ProcgenCity& c, int v) { c.MaxBuildings = v; });

    auto addToggleRow = [&](const char* label, bool initial, auto setter) {
        UIElement* row = InspectorUI::AddRow(ctx.Parent);
        InspectorUI::AddLabel(row, label);
        UIElement* cell = InspectorUI::AddFieldContainer(row);
        auto toggle = std::make_unique<Toggle>();
        toggle->SetChecked(initial);
        toggle->SetOnValueChanged([ctx, label, setter](const bool& v) {
            ECS::World* w = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
            if (!w || !w->IsValid(ctx.Entity)) return;
            const auto* cur = w->GetComponent<Components::ProcgenCity>(ctx.Entity);
            if (!cur) return;
            Components::ProcgenCity next = *cur;
            setter(next, v);
            CommitComponent(ctx, *cur, next, std::string("Toggle City ") + label);
        });
        cell->AddChild(std::move(toggle));
    };

    addToggleRow("Race Circuit", snapshot.RaceCircuit,
                 [](Components::ProcgenCity& c, bool v) { c.RaceCircuit = v; });
    addToggleRow("Casts Shadows", snapshot.CastsShadows,
                 [](Components::ProcgenCity& c, bool v) { c.CastsShadows = v; });
}

} // namespace GameEngine::ProcgenCities
