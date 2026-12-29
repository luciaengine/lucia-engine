#include "ProcgenDungeonInspector.h"

#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "EditorChangeNotifications.h"
#include "InspectorRegistry.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "ProcgenDungeonComponent.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/IntField.h"
#include "UI/Controls/Toggle.h"
#include "UndoRedo/IEditorCommand.h"
#include "UndoRedo/UndoRedoService.h"

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

namespace GameEngine::ProcgenDungeons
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
    ev.componentType = ECS::GetComponentTypeId<Components::ProcgenDungeon>();
    ev.kind = preview ? Editor::EditorChangeNotifications::ChangeKind::Preview
                      : Editor::EditorChangeNotifications::ChangeKind::Commit;
    notifications->NotifyComponentChanged(ev);
}

class ModifyProcgenDungeonCommand final : public Editor::IEditorCommand
{
public:
    ModifyProcgenDungeonCommand(ECS::World* world,
                                ECS::EntityHandle entity,
                                Components::ProcgenDungeon before,
                                Components::ProcgenDungeon after,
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
    void Apply(const Components::ProcgenDungeon& value)
    {
        if (!m_World || !m_Entity.IsValid() || !m_World->IsValid(m_Entity))
            return;
        m_World->AddComponentImmediate(m_Entity, value);
        NotifyChanged(m_Notifications, m_World, m_Entity, false);
    }

    ECS::World* m_World = nullptr;
    ECS::EntityHandle m_Entity{};
    Components::ProcgenDungeon m_Before{};
    Components::ProcgenDungeon m_After{};
    std::string m_Label;
    Editor::EditorChangeNotifications* m_Notifications = nullptr;
};

void CommitComponent(const InspectorContext& ctx,
                     const Components::ProcgenDungeon& before,
                     Components::ProcgenDungeon after,
                     const std::string& label,
                     bool refresh = false)
{
    ECS::World* world = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
    if (!world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
        return;
    SanitizeDungeonComponent(after);
    if (after == before)
        return;
    after.Revision = before.Revision + 1u;

    if (ctx.Undo)
    {
        ctx.Undo->Execute(std::make_unique<ModifyProcgenDungeonCommand>(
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

void PreviewComponent(const InspectorContext& ctx, Components::ProcgenDungeon after)
{
    ECS::World* world = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
    if (!world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
        return;
    SanitizeDungeonComponent(after);
    world->AddComponentImmediate(ctx.Entity, after);
    NotifyChanged(ctx.ChangeNotifications, world, ctx.Entity, true);
}

} // namespace

void BuildProcgenDungeonInspector(const InspectorContext& ctx)
{
    ECS::World* world = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
    if (!ctx.Parent || !world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
        return;
    const auto* comp = world->GetComponent<Components::ProcgenDungeon>(ctx.Entity);
    if (!comp)
        return;

    const Components::ProcgenDungeon snapshot = *comp;

    // Mode dropdown
    {
        UIElement* row = InspectorUI::AddRow(ctx.Parent);
        InspectorUI::AddLabel(row, "Mode");
        UIElement* cell = InspectorUI::AddFieldContainer(row);
        auto dd = std::make_unique<Dropdown>();
        dd->AddClass("inspector-dropdown");
        std::vector<Dropdown::Option> opts;
        opts.push_back({"0", "BSP Rooms"});
        opts.push_back({"1", "Poisson + Delaunay/MST"});
        opts.push_back({"2", "Cellular Cavern"});
        const int selected = std::clamp(static_cast<int>(snapshot.Mode), 0, 2);
        dd->SetOptions(opts, selected);
        dd->SetOnValueChanged([ctx, snapshot](const std::string& val) {
            Components::ProcgenDungeon next = snapshot;
            if (val == "0") next.Mode = 0u;
            else if (val == "2") next.Mode = 2u;
            else next.Mode = 1u;
            CommitComponent(ctx, snapshot, next, "Edit Dungeon Mode", true);
        });
        cell->AddChild(std::move(dd));
    }

    // Seed
    {
        auto field = std::make_unique<IntField>();
        field->SetValueWithoutNotify(snapshot.Seed);
        field->SetOnValueChanged([ctx, snapshot](const int& v) {
            Components::ProcgenDungeon next = snapshot;
            next.Seed = v;
            CommitComponent(ctx, snapshot, next, "Edit Dungeon Seed");
        });
        InspectorUI::AddFieldRow(ctx.Parent, "Seed", std::move(field),
                                 "Deterministic seed for dungeon generation.");
    }

    auto addIntRow = [&](const char* label, int current, int low, int high, auto setter) {
        auto initial = std::make_shared<Components::ProcgenDungeon>(snapshot);
        auto dragging = std::make_shared<bool>(false);
        auto lastValue = std::make_shared<int>(std::clamp(current, low, high));
        auto onPreview = [ctx, low, high, setter, initial, dragging, lastValue](float value) {
            ECS::World* w = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
            if (!w || !w->IsValid(ctx.Entity)) return;
            const auto* cur = w->GetComponent<Components::ProcgenDungeon>(ctx.Entity);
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
            Components::ProcgenDungeon next = *cur;
            setter(next, rounded);
            PreviewComponent(ctx, next);
        };
        auto onCommit = [ctx, label, low, high, setter, initial, dragging](float value) {
            ECS::World* w = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
            if (!w || !w->IsValid(ctx.Entity)) return;
            const auto* cur = w->GetComponent<Components::ProcgenDungeon>(ctx.Entity);
            if (!cur) return;
            const Components::ProcgenDungeon before = *dragging ? *initial : *cur;
            *dragging = false;
            Components::ProcgenDungeon next = before;
            setter(next, std::clamp(static_cast<int>(value + 0.5f), low, high));
            CommitComponent(ctx, before, next, std::string("Edit Dungeon ") + label);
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

    auto addFloatRow = [&](const char* label, float current, float low, float high, auto setter) {
        auto initial = std::make_shared<Components::ProcgenDungeon>(snapshot);
        auto dragging = std::make_shared<bool>(false);
        auto onPreview = [ctx, setter, initial, dragging](float value) {
            ECS::World* w = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
            if (!w || !w->IsValid(ctx.Entity)) return;
            const auto* cur = w->GetComponent<Components::ProcgenDungeon>(ctx.Entity);
            if (!cur) return;
            if (!*dragging) { *initial = *cur; *dragging = true; }
            Components::ProcgenDungeon next = *cur;
            setter(next, value);
            PreviewComponent(ctx, next);
        };
        auto onCommit = [ctx, label, setter, initial, dragging](float value) {
            ECS::World* w = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
            if (!w || !w->IsValid(ctx.Entity)) return;
            const auto* cur = w->GetComponent<Components::ProcgenDungeon>(ctx.Entity);
            if (!cur) return;
            const Components::ProcgenDungeon before = *dragging ? *initial : *cur;
            *dragging = false;
            Components::ProcgenDungeon next = before;
            setter(next, value);
            CommitComponent(ctx, before, next, std::string("Edit Dungeon ") + label);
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

    addIntRow("Map Width", snapshot.MapWidth, 16, 128,
              [](Components::ProcgenDungeon& c, int v) { c.MapWidth = v; });
    addIntRow("Map Height", snapshot.MapHeight, 16, 128,
              [](Components::ProcgenDungeon& c, int v) { c.MapHeight = v; });
    addIntRow("Target Rooms", snapshot.TargetRooms, 3, 32,
              [](Components::ProcgenDungeon& c, int v) { c.TargetRooms = v; });
    addFloatRow("Loop Edge Ratio", snapshot.LoopEdgeRatio, 0.0f, 1.0f,
                [](Components::ProcgenDungeon& c, float v) { c.LoopEdgeRatio = v; });
    addFloatRow("Cavern Fill", snapshot.CavernFill, 0.25f, 0.65f,
                [](Components::ProcgenDungeon& c, float v) { c.CavernFill = v; });
    addIntRow("Cavern Iterations", snapshot.CavernIterations, 0, 10,
              [](Components::ProcgenDungeon& c, int v) { c.CavernIterations = v; });
    addFloatRow("Tile Size (m)", snapshot.TileSize, 1.0f, 10.0f,
                [](Components::ProcgenDungeon& c, float v) { c.TileSize = v; });
    addFloatRow("Wall Height (m)", snapshot.WallHeight, 1.5f, 10.0f,
                [](Components::ProcgenDungeon& c, float v) { c.WallHeight = v; });

    auto addToggleRow = [&](const char* label, bool initial, auto setter) {
        UIElement* row = InspectorUI::AddRow(ctx.Parent);
        InspectorUI::AddLabel(row, label);
        UIElement* cell = InspectorUI::AddFieldContainer(row);
        auto toggle = std::make_unique<Toggle>();
        toggle->SetChecked(initial);
        toggle->SetOnValueChanged([ctx, label, setter](const bool& v) {
            ECS::World* w = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
            if (!w || !w->IsValid(ctx.Entity)) return;
            const auto* cur = w->GetComponent<Components::ProcgenDungeon>(ctx.Entity);
            if (!cur) return;
            Components::ProcgenDungeon next = *cur;
            setter(next, v);
            CommitComponent(ctx, *cur, next, std::string("Toggle Dungeon ") + label);
        });
        cell->AddChild(std::move(toggle));
    };

    addToggleRow("Mark Doors", snapshot.MarkDoors,
                 [](Components::ProcgenDungeon& c, bool v) { c.MarkDoors = v; });
    addToggleRow("Casts Shadows", snapshot.CastsShadows,
                 [](Components::ProcgenDungeon& c, bool v) { c.CastsShadows = v; });
}

} // namespace GameEngine::ProcgenDungeons
