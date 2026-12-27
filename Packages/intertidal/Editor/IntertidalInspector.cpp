#include "IntertidalInspector.h"

#include "IntertidalComponent.h"
#include "IntertidalPanel.h"

#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "EditorChangeNotifications.h"
#include "InspectorRegistry.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Foldout.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/Toggle.h"
#include "UndoRedo/UndoRedoService.h"

#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>

namespace GameEngine::IntertidalEditor
{
namespace
{

using Comp = Components::IntertidalWater;
using History = Editor::UndoRedoService;
using Snapshot = History::SnapshotTarget::Snapshot;

bool& SectionExpanded(std::string_view key, bool expandedByDefault)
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
    const std::string fullKey = "IntertidalWater/" + std::string(key);
    bool& expanded = SectionExpanded(fullKey, expandedByDefault);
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
        target.World->AddComponentImmediate(target.Entity, restored);
        return true;
    }

    static void Notify(const ComponentEditTarget& target, Editor::EditChangeKind kind)
    {
        if (target.Notifications)
            target.Notifications->NotifyComponentChange<Comp>(target.World, target.Entity, kind);
    }
};

void ApplyImmediate(const InspectorContext& ctx, const std::string& label,
                    const std::function<void(Comp&)>& mutate)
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
        world->AddComponentImmediate(ctx.Entity, next);
    };

    if (!ctx.Undo)
    {
        write();
        if (ctx.ChangeNotifications)
            ctx.ChangeNotifications->NotifyComponentCommit<Comp>(world, ctx.Entity);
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
        return;
    }
    write();
    edit.Commit();
}

void AddToggle(UIElement* parent, const InspectorContext& ctx, const std::string& label,
               bool initial, std::function<void(Comp&, bool)> setter)
{
    UIElement* row = InspectorUI::AddRow(parent);
    InspectorUI::AddLabel(row, label);
    UIElement* cell = InspectorUI::AddFieldContainer(row);
    auto toggle = std::make_unique<Toggle>();
    toggle->SetValueWithoutNotify(initial);
    toggle->SetOnValueChanged([ctx, label, setter](bool v) {
        ApplyImmediate(ctx, "Toggle " + label, [setter, v](Comp& c) { setter(c, v); });
    });
    cell->AddChild(std::move(toggle));
}

void AddFloatSlider(UIElement* parent, const InspectorContext& ctx, const std::string& label,
                    float initial, float minValue, float maxValue, float defaultValue,
                    std::function<void(Comp&, float)> setter, const char* unit = nullptr)
{
    auto edit = std::make_shared<History::InteractiveEdit>();
    auto apply = [ctx, edit, label, setter](float value, bool commit) {
        ECS::World* world = ResolveWorld(ctx);
        if (!world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity) || !world->HasComponent<Comp>(ctx.Entity))
            return;

        auto writeValue = [world, entity = ctx.Entity, setter, value]() {
            if (const Comp* cur = world->GetComponent<Comp>(entity))
            {
                Comp next = *cur;
                setter(next, value);
                world->AddComponentImmediate(entity, next);
            }
        };

        if (!ctx.Undo)
        {
            writeValue();
            if (ctx.ChangeNotifications)
            {
                ctx.ChangeNotifications->NotifyComponentChange<Comp>(
                    world, ctx.Entity, commit ? Editor::EditChangeKind::Commit : Editor::EditChangeKind::Preview);
            }
            return;
        }

        ComponentEditTarget target{world, ctx.Entity, ctx.ChangeNotifications};
        if (!*edit)
        {
            *edit = ctx.Undo->BeginInteractiveEdit(
                "Change " + label,
                History::SnapshotTarget(target, ComponentEditTarget::Capture,
                                        ComponentEditTarget::Restore, ComponentEditTarget::Notify));
        }
        if (!*edit)
        {
            writeValue();
            ComponentEditTarget::Notify(target, commit ? Editor::EditChangeKind::Commit : Editor::EditChangeKind::Preview);
            return;
        }
        if (commit)
        {
            writeValue();
            edit->Commit();
            *edit = History::InteractiveEdit{};
        }
        else
        {
            edit->Preview([writeValue] { writeValue(); });
        }
    };

    const auto row = InspectorDrag::AddFloatSliderRow(
        parent, label, initial, minValue, maxValue,
        [apply](float v) { apply(v, false); },
        [apply](float v) { apply(v, true); },
        nullptr, unit);
    InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, defaultValue);
}

void AddChoiceDropdown(UIElement* parent, const InspectorContext& ctx, const std::string& label,
                       const std::vector<std::string>& options, int selectedIndex,
                       std::function<void(Comp&, int)> setter)
{
    UIElement* row = InspectorUI::AddRow(parent);
    InspectorUI::AddLabel(row, label);
    UIElement* cell = InspectorUI::AddFieldContainer(row);
    auto dd = std::make_unique<Dropdown>();
    dd->SetOptionsFromLabels(options, selectedIndex);
    dd->SetOnValueChanged([ctx, label, setter, options](const std::string& val) {
        for (std::size_t i = 0; i < options.size(); ++i)
        {
            if (options[i] == val)
            {
                ApplyImmediate(ctx, "Change " + label, [setter, idx = static_cast<int>(i)](Comp& c) { setter(c, idx); });
                break;
            }
        }
    });
    cell->AddChild(std::move(dd));
}

} // namespace

void BuildIntertidalInspector(const InspectorContext& ctx)
{
    ECS::World* world = ResolveWorld(ctx);
    if (!ctx.Parent || !world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
        return;
    const Comp* compPtr = world->GetComponent<Comp>(ctx.Entity);
    if (!compPtr)
        return;
    const Comp c = *compPtr;
    const Comp d{};

    UIElement* actionRow = InspectorUI::AddRow(ctx.Parent);
    auto openBtn = std::make_unique<Button>();
    openBtn->SetText("Open Intertidal Studio");
    openBtn->AddClass("small");
    openBtn->AddClass("primary");
    openBtn->SetOnClick([](UIEvent&) {
        Editor::EditorPanelRegistry::Get().OpenPanel(IntertidalPanel::kPanelId);
    });
    actionRow->AddChild(std::move(openBtn));

    if (Foldout* general = AddSection(ctx.Parent, "General", "Simulation", true))
    {
        UIElement* body = general->GetContentContainer();
        AddToggle(body, ctx, "Enabled", c.Enabled, [](Comp& x, bool v) { x.Enabled = v; });
        AddToggle(body, ctx, "Render in Scene View", c.RenderInSceneView,
                  [](Comp& x, bool v) { x.RenderInSceneView = v; });
        AddToggle(body, ctx, "Paused", c.Paused, [](Comp& x, bool v) { x.Paused = v; });
        AddToggle(body, ctx, "Day Cycle", c.DayCycle, [](Comp& x, bool v) { x.DayCycle = v; });
        AddChoiceDropdown(body, ctx, "Solver", {"Adaptive", "PIC / APIC", "SPH"},
                          static_cast<int>(c.Solver),
                          [](Comp& x, int i) { x.Solver = static_cast<Intertidal::IntertidalSolver>(i); });
        AddChoiceDropdown(body, ctx, "Quality", {"Lite", "Low", "Medium", "High", "Ultra"},
                          static_cast<int>(c.Quality),
                          [](Comp& x, int i) { x.Quality = static_cast<Intertidal::IntertidalQuality>(i); });
        AddChoiceDropdown(body, ctx, "View", {"Beauty", "Clay", "Particles", "Wetness", "Mesh"},
                          static_cast<int>(c.ViewMode),
                          [](Comp& x, int i) { x.ViewMode = static_cast<Intertidal::IntertidalViewMode>(i); });
        AddFloatSlider(body, ctx, "Split", c.SplitRatio, 0.0f, 1.0f, d.SplitRatio,
                       [](Comp& x, float v) { x.SplitRatio = v; });
        AddFloatSlider(body, ctx, "Speed", c.PlaybackSpeed, 0.25f, 2.0f, d.PlaybackSpeed,
                       [](Comp& x, float v) { x.PlaybackSpeed = v; }, "x");
    }

    if (Foldout* water = AddSection(ctx.Parent, "Water", "Water", false))
    {
        UIElement* body = water->GetContentContainer();
        AddFloatSlider(body, ctx, "Color R", c.WaterColorR, 0.0f, 1.0f, d.WaterColorR,
                       [](Comp& x, float v) { x.WaterColorR = v; });
        AddFloatSlider(body, ctx, "Color G", c.WaterColorG, 0.0f, 1.0f, d.WaterColorG,
                       [](Comp& x, float v) { x.WaterColorG = v; });
        AddFloatSlider(body, ctx, "Color B", c.WaterColorB, 0.0f, 1.0f, d.WaterColorB,
                       [](Comp& x, float v) { x.WaterColorB = v; });
        AddFloatSlider(body, ctx, "Clarity", c.WaterClarity, 0.2f, 3.0f, d.WaterClarity,
                       [](Comp& x, float v) { x.WaterClarity = v; });
        AddFloatSlider(body, ctx, "Ripples", c.WaterRipples, 0.0f, 2.0f, d.WaterRipples,
                       [](Comp& x, float v) { x.WaterRipples = v; });
        AddFloatSlider(body, ctx, "Reflections", c.WaterReflections, 0.0f, 2.0f, d.WaterReflections,
                       [](Comp& x, float v) { x.WaterReflections = v; });
    }

    if (Foldout* light = AddSection(ctx.Parent, "Light", "Light", false))
    {
        UIElement* body = light->GetContentContainer();
        AddFloatSlider(body, ctx, "Direction", c.LightDirectionDeg, -180.0f, 180.0f, d.LightDirectionDeg,
                       [](Comp& x, float v) { x.LightDirectionDeg = v; }, "deg");
        AddFloatSlider(body, ctx, "Height", c.LightHeightDeg, 0.0f, 89.0f, d.LightHeightDeg,
                       [](Comp& x, float v) { x.LightHeightDeg = v; }, "deg");
        AddFloatSlider(body, ctx, "Sun", c.LightSun, 0.0f, 2.5f, d.LightSun,
                       [](Comp& x, float v) { x.LightSun = v; });
        AddFloatSlider(body, ctx, "Sky", c.LightSky, 0.0f, 2.5f, d.LightSky,
                       [](Comp& x, float v) { x.LightSky = v; });
    }

    if (Foldout* motion = AddSection(ctx.Parent, "Motion", "Motion", false))
    {
        UIElement* body = motion->GetContentContainer();
        AddFloatSlider(body, ctx, "Waves", c.MotionWaves, 0.0f, 2.0f, d.MotionWaves,
                       [](Comp& x, float v) { x.MotionWaves = v; });
        AddFloatSlider(body, ctx, "APIC", c.MotionApic, 0.0f, 1.0f, d.MotionApic,
                       [](Comp& x, float v) { x.MotionApic = v; });
        AddFloatSlider(body, ctx, "SPH Stiffness", c.MotionStiffness, 1.0f, 12.0f, d.MotionStiffness,
                       [](Comp& x, float v) { x.MotionStiffness = v; });
        AddFloatSlider(body, ctx, "SPH Viscosity", c.MotionViscosity, 0.0f, 10.0f, d.MotionViscosity,
                       [](Comp& x, float v) { x.MotionViscosity = v; });
    }

    if (Foldout* emission = AddSection(ctx.Parent, "Emission", "Emission", false))
    {
        UIElement* body = emission->GetContentContainer();
        AddFloatSlider(body, ctx, "Amount", c.EmissionAmount, 0.0f, 2.5f, d.EmissionAmount,
                       [](Comp& x, float v) { x.EmissionAmount = v; });
        AddFloatSlider(body, ctx, "Open Sea", c.EmissionOpenSea, 0.0f, 2.5f, d.EmissionOpenSea,
                       [](Comp& x, float v) { x.EmissionOpenSea = v; });
        AddFloatSlider(body, ctx, "Shear", c.EmissionShear, 0.0f, 2.5f, d.EmissionShear,
                       [](Comp& x, float v) { x.EmissionShear = v; });
        AddFloatSlider(body, ctx, "Speed", c.EmissionSpeed, 0.0f, 2.5f, d.EmissionSpeed,
                       [](Comp& x, float v) { x.EmissionSpeed = v; });
    }

    if (Foldout* foam = AddSection(ctx.Parent, "Foam", "Foam", false))
    {
        UIElement* body = foam->GetContentContainer();
        AddFloatSlider(body, ctx, "Color R", c.FoamColorR, 0.0f, 1.0f, d.FoamColorR,
                       [](Comp& x, float v) { x.FoamColorR = v; });
        AddFloatSlider(body, ctx, "Color G", c.FoamColorG, 0.0f, 1.0f, d.FoamColorG,
                       [](Comp& x, float v) { x.FoamColorG = v; });
        AddFloatSlider(body, ctx, "Color B", c.FoamColorB, 0.0f, 1.0f, d.FoamColorB,
                       [](Comp& x, float v) { x.FoamColorB = v; });
        AddFloatSlider(body, ctx, "Coverage", c.FoamCoverage, 0.0f, 2.5f, d.FoamCoverage,
                       [](Comp& x, float v) { x.FoamCoverage = v; });
        AddFloatSlider(body, ctx, "Size", c.FoamSize, 0.2f, 2.5f, d.FoamSize,
                       [](Comp& x, float v) { x.FoamSize = v; });
        AddFloatSlider(body, ctx, "Bubbles", c.FoamBubbles, 0.0f, 2.5f, d.FoamBubbles,
                       [](Comp& x, float v) { x.FoamBubbles = v; });
        AddFloatSlider(body, ctx, "Cohesion", c.FoamCohesion, 0.0f, 3.0f, d.FoamCohesion,
                       [](Comp& x, float v) { x.FoamCohesion = v; });
        AddFloatSlider(body, ctx, "Lifetime", c.FoamLifetime, 0.1f, 3.0f, d.FoamLifetime,
                       [](Comp& x, float v) { x.FoamLifetime = v; });
        AddFloatSlider(body, ctx, "Spread", c.FoamSpread, 0.0f, 3.0f, d.FoamSpread,
                       [](Comp& x, float v) { x.FoamSpread = v; });
    }

    if (Foldout* bubbles = AddSection(ctx.Parent, "Bubbles", "Bubbles", false))
    {
        UIElement* body = bubbles->GetContentContainer();
        AddFloatSlider(body, ctx, "Brightness", c.BubblesBrightness, 0.0f, 2.5f, d.BubblesBrightness,
                       [](Comp& x, float v) { x.BubblesBrightness = v; });
        AddFloatSlider(body, ctx, "Rise", c.BubblesRise, 0.0f, 3.0f, d.BubblesRise,
                       [](Comp& x, float v) { x.BubblesRise = v; });
        AddFloatSlider(body, ctx, "Lifetime", c.BubblesLifetime, 0.1f, 3.0f, d.BubblesLifetime,
                       [](Comp& x, float v) { x.BubblesLifetime = v; });
    }

    if (Foldout* spray = AddSection(ctx.Parent, "Spray", "Spray", false))
    {
        UIElement* body = spray->GetContentContainer();
        AddFloatSlider(body, ctx, "Amount", c.SprayAmount, 0.0f, 2.5f, d.SprayAmount,
                       [](Comp& x, float v) { x.SprayAmount = v; });
        AddFloatSlider(body, ctx, "Size", c.SpraySize, 0.2f, 2.5f, d.SpraySize,
                       [](Comp& x, float v) { x.SpraySize = v; });
        AddFloatSlider(body, ctx, "Drag", c.SprayDrag, 0.0f, 3.0f, d.SprayDrag,
                       [](Comp& x, float v) { x.SprayDrag = v; });
    }
}

} // namespace GameEngine::IntertidalEditor
