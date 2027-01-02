#include "TreadmarksInspector.h"
#include "TreadmarksComponent.h"
#include "TreadmarksField.h"

#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "EditorChangeNotifications.h"
#include "InspectorRegistry.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Slider.h"
#include "UI/Controls/Toggle.h"
#include "UI/StyleProperties.h"
#include "UndoRedo/IEditorCommand.h"
#include "UndoRedo/UndoRedoService.h"

#include <algorithm>
#include <iomanip>
#include <memory>
#include <sstream>
#include <string>

namespace GameEngine::TreadmarksEditor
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
    ev.componentType = ECS::GetComponentTypeId<Components::TreadmarksSurface>();
    ev.kind = preview ? Editor::EditorChangeNotifications::ChangeKind::Preview
                      : Editor::EditorChangeNotifications::ChangeKind::Commit;
    notifications->NotifyComponentChanged(ev);
}

class ModifyTreadmarksCommand final : public Editor::IEditorCommand
{
  public:
    ModifyTreadmarksCommand(ECS::World* world,
                            ECS::EntityHandle entity,
                            Components::TreadmarksSurface before,
                            Components::TreadmarksSurface after,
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
    void Apply(const Components::TreadmarksSurface& value)
    {
        if (!m_World || !m_Entity.IsValid() || !m_World->IsValid(m_Entity))
            return;
        m_World->AddComponentImmediate(m_Entity, value);
        NotifyChanged(m_Notifications, m_World, m_Entity, false);
    }

    ECS::World* m_World = nullptr;
    ECS::EntityHandle m_Entity{};
    Components::TreadmarksSurface m_Before{};
    Components::TreadmarksSurface m_After{};
    std::string m_Label;
    Editor::EditorChangeNotifications* m_Notifications = nullptr;
};

void CommitComponent(const InspectorContext& ctx,
                     const Components::TreadmarksSurface& before,
                     const Components::TreadmarksSurface& after,
                     const std::string& label,
                     bool refresh = false)
{
    ECS::World* world = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
    if (!world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity) || after == before)
        return;

    if (ctx.Undo)
    {
        ctx.Undo->Execute(std::make_unique<ModifyTreadmarksCommand>(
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

void PreviewComponent(const InspectorContext& ctx, const Components::TreadmarksSurface& after)
{
    ECS::World* world = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
    if (!world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
        return;
    world->AddComponentImmediate(ctx.Entity, after);
    NotifyChanged(ctx.ChangeNotifications, world, ctx.Entity, true);
}

std::unique_ptr<Button> MakeButton(const char* label, std::function<void()> onClick)
{
    auto btn = std::make_unique<Button>();
    btn->SetText(label);
    btn->AddClass("inspector-action-button");
    btn->Style().Set(Style::FlexGrow, 1.0f);
    btn->SetOnClick([cb = std::move(onClick)](UIEvent&) { cb(); });
    return btn;
}

std::string FormatInfoCard(const Components::TreadmarksSurface& c)
{
    std::size_t count = 0;
    const auto* presets = Treadmarks::GetSurfacePresets(count);
    const char* desc = "Persistent deformable surface rendered live in Scene View.";
    for (std::size_t i = 0; i < count; ++i)
    {
        if (presets[i].Kind == c.Kind)
        {
            desc = presets[i].Description;
            break;
        }
    }
    std::ostringstream ss;
    ss << desc << "\nSurface: " << Treadmarks::SurfaceKindToString(c.Kind)
       << " · Stamps: " << c.LastStampCount
       << std::fixed << std::setprecision(4)
       << " · Max Sink: " << c.LastMaxSink << " m"
       << " · Volume: " << c.LastDisplacedVolume << " m³";
    return ss.str();
}

} // namespace

void BuildTreadmarksInspector(const InspectorContext& ctx)
{
    ECS::World* world = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
    if (!ctx.Parent || !world || !ctx.Entity.IsValid() || !world->HasComponent<Components::TreadmarksSurface>(ctx.Entity))
        return;

    const Components::TreadmarksSurface snapshot = *world->GetComponent<Components::TreadmarksSurface>(ctx.Entity);

    InspectorUI::AddInfoCard(ctx.Parent, FormatInfoCard(snapshot));

    // Surface Kind dropdown (updates preset defaults)
    {
        UIElement* row = InspectorUI::AddRow(ctx.Parent);
        InspectorUI::AddLabel(row, "Surface Kind", "Surface material preset and deformation behavior.");
        UIElement* cell = InspectorUI::AddFieldContainer(row);
        auto dd = std::make_unique<Dropdown>();
        dd->AddClass("inspector-dropdown");
        std::vector<Dropdown::Option> opts;
        std::size_t count = 0;
        const auto* presets = Treadmarks::GetSurfacePresets(count);
        for (std::size_t i = 0; i < count; ++i)
            opts.push_back({presets[i].Id, presets[i].Label});
        dd->SetOptions(opts, static_cast<int>(snapshot.Kind));
        Dropdown* raw = dd.get();
        dd->SetOnValueChanged([ctx, raw](const std::string&) {
            ECS::World* w = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
            if (!w || !w->IsValid(ctx.Entity)) return;
            const auto* cur = w->GetComponent<Components::TreadmarksSurface>(ctx.Entity);
            if (!cur) return;
            std::size_t n = 0;
            const auto* list = Treadmarks::GetSurfacePresets(n);
            const int idx = std::clamp(raw->GetSelectedIndex(), 0, static_cast<int>(n) - 1);
            Components::TreadmarksSurface next = *cur;
            next.Kind = list[idx].Kind;
            next.MaxSink = list[idx].DefaultSink;
            next.CellSize = list[idx].DefaultCell;
            next.Wetness = list[idx].DefaultWetness;
            CommitComponent(ctx, *cur, next, "Change Treadmarks Surface", true);
        });
        cell->AddChild(std::move(dd));
    }

    // Contact Kind dropdown
    {
        UIElement* row = InspectorUI::AddRow(ctx.Parent);
        InspectorUI::AddLabel(row, "Contact Kind", "Contact geometry used by Stamp Demo.");
        UIElement* cell = InspectorUI::AddFieldContainer(row);
        auto dd = std::make_unique<Dropdown>();
        dd->AddClass("inspector-dropdown");
        dd->SetOptions({{"foot", "Footprint"}, {"tyre", "Tyre"}, {"sphere", "Rolling Sphere"}, {"blade", "Blade"}},
                       static_cast<int>(snapshot.DemoContact));
        Dropdown* raw = dd.get();
        dd->SetOnValueChanged([ctx, raw](const std::string&) {
            ECS::World* w = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
            if (!w || !w->IsValid(ctx.Entity)) return;
            const auto* cur = w->GetComponent<Components::TreadmarksSurface>(ctx.Entity);
            if (!cur) return;
            Components::TreadmarksSurface next = *cur;
            next.DemoContact = static_cast<Treadmarks::ContactKind>(raw->GetSelectedIndex());
            CommitComponent(ctx, *cur, next, "Change Treadmarks Contact");
        });
        cell->AddChild(std::move(dd));
    }

    // Tyre Tread dropdown
    {
        UIElement* row = InspectorUI::AddRow(ctx.Parent);
        InspectorUI::AddLabel(row, "Tyre Tread", "Tread lug profile used by tyre stamps and Drive Test.");
        UIElement* cell = InspectorUI::AddFieldContainer(row);
        auto dd = std::make_unique<Dropdown>();
        dd->AddClass("inspector-dropdown");
        dd->SetOptions({{"truck", "Truck"}, {"van", "Van"}, {"bike", "Bicycle"}, {"smooth", "Smooth"}},
                       static_cast<int>(snapshot.DefaultTread));
        Dropdown* raw = dd.get();
        dd->SetOnValueChanged([ctx, raw](const std::string&) {
            ECS::World* w = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
            if (!w || !w->IsValid(ctx.Entity)) return;
            const auto* cur = w->GetComponent<Components::TreadmarksSurface>(ctx.Entity);
            if (!cur) return;
            Components::TreadmarksSurface next = *cur;
            next.DefaultTread = static_cast<Treadmarks::TyreTread>(raw->GetSelectedIndex());
            CommitComponent(ctx, *cur, next, "Change Treadmarks Tread");
        });
        cell->AddChild(std::move(dd));
    }

    // Sole Profile dropdown
    {
        UIElement* row = InspectorUI::AddRow(ctx.Parent);
        InspectorUI::AddLabel(row, "Sole Profile", "Footprint sole shape used when Contact Kind is Footprint.");
        UIElement* cell = InspectorUI::AddFieldContainer(row);
        auto dd = std::make_unique<Dropdown>();
        dd->AddClass("inspector-dropdown");
        dd->SetOptions({{"boot", "Boot"}, {"barefoot", "Barefoot"}, {"paw", "Paw"}, {"hoof", "Hoof"}, {"sledge", "Sledge"}},
                       static_cast<int>(snapshot.DefaultSole));
        Dropdown* raw = dd.get();
        dd->SetOnValueChanged([ctx, raw](const std::string&) {
            ECS::World* w = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
            if (!w || !w->IsValid(ctx.Entity)) return;
            const auto* cur = w->GetComponent<Components::TreadmarksSurface>(ctx.Entity);
            if (!cur) return;
            Components::TreadmarksSurface next = *cur;
            next.DefaultSole = static_cast<Treadmarks::SoleProfile>(raw->GetSelectedIndex());
            CommitComponent(ctx, *cur, next, "Change Treadmarks Sole");
        });
        cell->AddChild(std::move(dd));
    }

    auto addFloatRow = [&](const char* label, float current, float defaultValue, float low, float high,
                           const char* tooltip, auto setter) {
        auto initial = std::make_shared<Components::TreadmarksSurface>(snapshot);
        auto dragging = std::make_shared<bool>(false);
        auto onPreview = [ctx, setter, initial, dragging](float value) {
            ECS::World* w = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
            if (!w || !w->IsValid(ctx.Entity)) return;
            const auto* cur = w->GetComponent<Components::TreadmarksSurface>(ctx.Entity);
            if (!cur) return;
            if (!*dragging)
            {
                *initial = *cur;
                *dragging = true;
            }
            Components::TreadmarksSurface next = *cur;
            setter(next, value);
            PreviewComponent(ctx, next);
        };
        auto onCommit = [ctx, label, setter, initial, dragging](float value) {
            ECS::World* w = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
            if (!w || !w->IsValid(ctx.Entity)) return;
            const auto* cur = w->GetComponent<Components::TreadmarksSurface>(ctx.Entity);
            if (!cur) return;
            const Components::TreadmarksSurface before = *dragging ? *initial : *cur;
            *dragging = false;
            Components::TreadmarksSurface next = before;
            setter(next, value);
            CommitComponent(ctx, before, next, std::string("Edit Treadmarks ") + label);
        };
        auto row = InspectorDrag::AddFloatSliderRow(
            ctx.Parent, label, current, low, high, onPreview, onCommit, tooltip);
        if (row.Slider)
        {
            row.Slider->SetOnCancel([ctx, initial, dragging]() {
                if (!*dragging)
                    return;
                *dragging = false;
                PreviewComponent(ctx, *initial);
            });
        }
        InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, defaultValue);
    };

    addFloatRow("Max Sink (m)", snapshot.MaxSink, 0.095f, 0.002f, 0.25f,
                "Maximum vertical depression depth in meters.",
                [](Components::TreadmarksSurface& c, float v) { c.MaxSink = v; });
    addFloatRow("Wetness", snapshot.Wetness, 0.0f, 0.0f, 1.0f,
                "Moisture level controlling capillary rings and slick sheen.",
                [](Components::TreadmarksSurface& c, float v) { c.Wetness = v; });
    addFloatRow("Snow Cohesion", snapshot.SnowCohesion, 0.54f, 0.0f, 1.0f,
                "Cohesiveness of raised rims and snow compaction.",
                [](Components::TreadmarksSurface& c, float v) { c.SnowCohesion = v; });
    addFloatRow("Weather Refill", snapshot.WeatherRefillRate, 0.0f, 0.0f, 1.0f,
                "Rate at which tracks refill or recover over time.",
                [](Components::TreadmarksSurface& c, float v) { c.WeatherRefillRate = v; });

    auto addToggle = [&](const char* label, bool value, const char* tooltip, auto setter) {
        UIElement* row = InspectorUI::AddRow(ctx.Parent);
        InspectorUI::AddLabel(row, label, tooltip);
        UIElement* cell = InspectorUI::AddFieldContainer(row);
        auto toggle = std::make_unique<Toggle>();
        toggle->SetChecked(value);
        toggle->SetOnValueChanged([ctx, label, setter](const bool& v) {
            ECS::World* w = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
            if (!w || !w->IsValid(ctx.Entity)) return;
            const auto* cur = w->GetComponent<Components::TreadmarksSurface>(ctx.Entity);
            if (!cur) return;
            Components::TreadmarksSurface next = *cur;
            setter(next, v);
            CommitComponent(ctx, *cur, next, std::string("Toggle Treadmarks ") + label);
        });
        cell->AddChild(std::move(toggle));
    };

    addToggle("Audio Events", snapshot.EmitAudioEvents,
              "Emit footstep/tyre contact audio synthesis events.",
              [](Components::TreadmarksSurface& c, bool v) { c.EmitAudioEvents = v; });
    addToggle("Casts Shadows", snapshot.CastsShadows,
              "Include the deformed surface mesh in shadow maps.",
              [](Components::TreadmarksSurface& c, bool v) { c.CastsShadows = v; });

    // Direct inline deformation actions affecting the live Scene View mesh
    {
        auto triggerAction = [ctx](std::uint8_t action, const char* label) {
            ECS::World* w = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
            if (!w || !w->IsValid(ctx.Entity)) return;
            const auto* cur = w->GetComponent<Components::TreadmarksSurface>(ctx.Entity);
            if (!cur) return;
            Components::TreadmarksSurface next = *cur;
            next.PendingAction = action;
            next.ActionNonce = cur->ActionNonce + 1u;
            CommitComponent(ctx, *cur, next, label, true);
        };

        UIElement* row = InspectorUI::AddRow(ctx.Parent);
        row->Style().Set(Style::Gap, StyleLength::Px(6.0f));
        row->AddChild(MakeButton("Stamp Demo", [triggerAction]() { triggerAction(1u, "Stamp Treadmarks Demo"); }));
        row->AddChild(MakeButton("Drive Test", [triggerAction]() { triggerAction(2u, "Run Treadmarks Drive Test"); }));
        row->AddChild(MakeButton("Clear Tracks", [triggerAction]() { triggerAction(3u, "Clear Treadmarks"); }));
    }
}

} // namespace GameEngine::TreadmarksEditor
