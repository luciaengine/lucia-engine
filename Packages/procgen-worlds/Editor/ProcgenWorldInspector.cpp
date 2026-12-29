#include "ProcgenWorldInspector.h"

#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "EditorChangeNotifications.h"
#include "InspectorRegistry.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "ProcgenWorldComponent.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/IntField.h"
#include "UI/Controls/Toggle.h"
#include "UndoRedo/IEditorCommand.h"
#include "UndoRedo/UndoRedoService.h"

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

namespace GameEngine::ProcgenWorlds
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
    ev.componentType = ECS::GetComponentTypeId<Components::ProcgenWorld>();
    ev.kind = preview ? Editor::EditorChangeNotifications::ChangeKind::Preview
                      : Editor::EditorChangeNotifications::ChangeKind::Commit;
    notifications->NotifyComponentChanged(ev);
}

class ModifyProcgenWorldCommand final : public Editor::IEditorCommand
{
public:
    ModifyProcgenWorldCommand(ECS::World* world,
                              ECS::EntityHandle entity,
                              Components::ProcgenWorld before,
                              Components::ProcgenWorld after,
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
    void Apply(const Components::ProcgenWorld& value)
    {
        if (!m_World || !m_Entity.IsValid() || !m_World->IsValid(m_Entity))
            return;
        m_World->AddComponentImmediate(m_Entity, value);
        NotifyChanged(m_Notifications, m_World, m_Entity, false);
    }

    ECS::World* m_World = nullptr;
    ECS::EntityHandle m_Entity{};
    Components::ProcgenWorld m_Before{};
    Components::ProcgenWorld m_After{};
    std::string m_Label;
    Editor::EditorChangeNotifications* m_Notifications = nullptr;
};

void CommitComponent(const InspectorContext& ctx,
                     const Components::ProcgenWorld& before,
                     Components::ProcgenWorld after,
                     const std::string& label,
                     bool refresh = false)
{
    ECS::World* world = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
    if (!world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
        return;
    SanitizeWorldComponent(after);
    if (after == before)
        return;
    after.Revision = before.Revision + 1u;

    if (ctx.Undo)
    {
        ctx.Undo->Execute(std::make_unique<ModifyProcgenWorldCommand>(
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

void PreviewComponent(const InspectorContext& ctx, Components::ProcgenWorld after)
{
    ECS::World* world = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
    if (!world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
        return;
    SanitizeWorldComponent(after);
    world->AddComponentImmediate(ctx.Entity, after);
    NotifyChanged(ctx.ChangeNotifications, world, ctx.Entity, true);
}

} // namespace

void BuildProcgenWorldInspector(const InspectorContext& ctx)
{
    ECS::World* world = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
    if (!ctx.Parent || !world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
        return;
    const auto* comp = world->GetComponent<Components::ProcgenWorld>(ctx.Entity);
    if (!comp)
        return;

    const Components::ProcgenWorld snapshot = *comp;
    const bool isPlanet = (snapshot.Mode == static_cast<uint8_t>(WorldSpawnKind::SphericalPlanet));

    // Mode dropdown
    {
        UIElement* row = InspectorUI::AddRow(ctx.Parent);
        InspectorUI::AddLabel(row, "Mode");
        UIElement* cell = InspectorUI::AddFieldContainer(row);
        auto dd = std::make_unique<Dropdown>();
        dd->AddClass("inspector-dropdown");
        std::vector<Dropdown::Option> opts;
        opts.push_back({"0", "World Map Terrain"});
        opts.push_back({"1", "Spherical Planet"});
        dd->SetOptions(opts, isPlanet ? 1 : 0);
        dd->SetOnValueChanged([ctx, snapshot](const std::string& val) {
            Components::ProcgenWorld next = snapshot;
            next.Mode = (val == "1") ? 1u : 0u;
            CommitComponent(ctx, snapshot, next, "Edit World Mode", true);
        });
        cell->AddChild(std::move(dd));
    }

    // Seed
    {
        auto field = std::make_unique<IntField>();
        field->SetValueWithoutNotify(static_cast<int>(snapshot.Seed));
        field->SetOnValueChanged([ctx, snapshot](const int& v) {
            Components::ProcgenWorld next = snapshot;
            next.Seed = static_cast<uint32_t>(std::max(0, v));
            CommitComponent(ctx, snapshot, next, "Edit World Seed");
        });
        InspectorUI::AddFieldRow(ctx.Parent, "Seed", std::move(field),
                                 "Deterministic seed for world or planet generation.");
    }

    auto addFloatRow = [&](const char* label, float current, float low, float high, auto setter) {
        auto initial = std::make_shared<Components::ProcgenWorld>(snapshot);
        auto dragging = std::make_shared<bool>(false);
        auto onPreview = [ctx, setter, initial, dragging](float value) {
            ECS::World* w = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
            if (!w || !w->IsValid(ctx.Entity)) return;
            const auto* cur = w->GetComponent<Components::ProcgenWorld>(ctx.Entity);
            if (!cur) return;
            if (!*dragging) { *initial = *cur; *dragging = true; }
            Components::ProcgenWorld next = *cur;
            setter(next, value);
            PreviewComponent(ctx, next);
        };
        auto onCommit = [ctx, label, setter, initial, dragging](float value) {
            ECS::World* w = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
            if (!w || !w->IsValid(ctx.Entity)) return;
            const auto* cur = w->GetComponent<Components::ProcgenWorld>(ctx.Entity);
            if (!cur) return;
            const Components::ProcgenWorld before = *dragging ? *initial : *cur;
            *dragging = false;
            Components::ProcgenWorld next = before;
            setter(next, value);
            CommitComponent(ctx, before, next, std::string("Edit World ") + label);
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
        auto initial = std::make_shared<Components::ProcgenWorld>(snapshot);
        auto dragging = std::make_shared<bool>(false);
        auto lastValue = std::make_shared<int>(std::clamp(current, low, high));
        auto onPreview = [ctx, low, high, setter, initial, dragging, lastValue](float value) {
            ECS::World* w = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
            if (!w || !w->IsValid(ctx.Entity)) return;
            const auto* cur = w->GetComponent<Components::ProcgenWorld>(ctx.Entity);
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
            Components::ProcgenWorld next = *cur;
            setter(next, rounded);
            PreviewComponent(ctx, next);
        };
        auto onCommit = [ctx, label, low, high, setter, initial, dragging](float value) {
            ECS::World* w = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
            if (!w || !w->IsValid(ctx.Entity)) return;
            const auto* cur = w->GetComponent<Components::ProcgenWorld>(ctx.Entity);
            if (!cur) return;
            const Components::ProcgenWorld before = *dragging ? *initial : *cur;
            *dragging = false;
            Components::ProcgenWorld next = before;
            setter(next, std::clamp(static_cast<int>(value + 0.5f), low, high));
            CommitComponent(ctx, before, next, std::string("Edit World ") + label);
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

    addIntRow("Octaves", snapshot.Octaves, 1, 8,
              [](Components::ProcgenWorld& c, int v) { c.Octaves = v; });
    addFloatRow("Noise Frequency", snapshot.NoiseFrequency, 0.5f, 8.0f,
                [](Components::ProcgenWorld& c, float v) { c.NoiseFrequency = v; });
    addFloatRow("Sea Level", snapshot.SeaLevel, 0.1f, 0.85f,
                [](Components::ProcgenWorld& c, float v) { c.SeaLevel = v; });

    if (!isPlanet)
    {
        addIntRow("Grid Width", static_cast<int>(snapshot.Width), 16, 128,
                  [](Components::ProcgenWorld& c, int v) { c.Width = static_cast<uint32_t>(v); });
        addIntRow("Grid Height", static_cast<int>(snapshot.Height), 16, 128,
                  [](Components::ProcgenWorld& c, int v) { c.Height = static_cast<uint32_t>(v); });
        addFloatRow("Radial Falloff", snapshot.RadialFalloff, 0.0f, 1.5f,
                    [](Components::ProcgenWorld& c, float v) { c.RadialFalloff = v; });
        addFloatRow("World Size (m)", snapshot.WorldSizeMeters, 20.0f, 500.0f,
                    [](Components::ProcgenWorld& c, float v) { c.WorldSizeMeters = v; });
        addFloatRow("Elevation Scale (m)", snapshot.ElevationScaleMeters, 1.0f, 100.0f,
                    [](Components::ProcgenWorld& c, float v) { c.ElevationScaleMeters = v; });
    }
    else
    {
        addIntRow("Subdivisions", snapshot.PlanetSubdivisions, 1, 5,
                  [](Components::ProcgenWorld& c, int v) { c.PlanetSubdivisions = v; });
        addFloatRow("Radius (m)", snapshot.PlanetRadiusMeters, 4.0f, 150.0f,
                    [](Components::ProcgenWorld& c, float v) { c.PlanetRadiusMeters = v; });
        addFloatRow("Relief (m)", snapshot.PlanetReliefMeters, 0.0f, 20.0f,
                    [](Components::ProcgenWorld& c, float v) { c.PlanetReliefMeters = v; });
        addFloatRow("Polar Ice Latitude", snapshot.PolarIceLatitude, 0.2f, 0.99f,
                    [](Components::ProcgenWorld& c, float v) { c.PolarIceLatitude = v; });
        addFloatRow("Target Ocean Fraction", snapshot.TargetOceanFraction, 0.1f, 0.9f,
                    [](Components::ProcgenWorld& c, float v) { c.TargetOceanFraction = v; });
    }

    auto addToggleRow = [&](const char* label, bool initial, auto setter) {
        UIElement* row = InspectorUI::AddRow(ctx.Parent);
        InspectorUI::AddLabel(row, label);
        UIElement* cell = InspectorUI::AddFieldContainer(row);
        auto toggle = std::make_unique<Toggle>();
        toggle->SetChecked(initial);
        toggle->SetOnValueChanged([ctx, label, setter](const bool& v) {
            ECS::World* w = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
            if (!w || !w->IsValid(ctx.Entity)) return;
            const auto* cur = w->GetComponent<Components::ProcgenWorld>(ctx.Entity);
            if (!cur) return;
            Components::ProcgenWorld next = *cur;
            setter(next, v);
            CommitComponent(ctx, *cur, next, std::string("Toggle World ") + label);
        });
        cell->AddChild(std::move(toggle));
    };

    if (isPlanet)
    {
        addToggleRow("Auto Sea Level", snapshot.SolveSeaLevelForOceanFraction,
                     [](Components::ProcgenWorld& c, bool v) { c.SolveSeaLevelForOceanFraction = v; });
    }
    addToggleRow("Casts Shadows", snapshot.CastsShadows,
                 [](Components::ProcgenWorld& c, bool v) { c.CastsShadows = v; });
}

} // namespace GameEngine::ProcgenWorlds
