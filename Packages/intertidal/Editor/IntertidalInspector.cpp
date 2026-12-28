#include "IntertidalInspector.h"

#include "IntertidalComponent.h"

#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "EditorChangeNotifications.h"
#include "InspectorRegistry.h"
#include "Inspectors/InspectorColorSwatchRow.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "Platform/SystemMetrics.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Foldout.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/Toggle.h"
#include "UndoRedo/UndoRedoService.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::IntertidalEditor
{
namespace
{

using Comp = Components::IntertidalWater;
using History = Editor::UndoRedoService;
using Snapshot = History::SnapshotTarget::Snapshot;

std::uint32_t PackSrgbArgb(float r, float g, float b) noexcept
{
    auto byte = [](float c) -> std::uint32_t {
        return static_cast<std::uint32_t>(std::clamp(c, 0.0f, 1.0f) * 255.0f + 0.5f);
    };
    return (0xFFu << 24u) | (byte(r) << 16u) | (byte(g) << 8u) | byte(b);
}

void UnpackSrgbArgb(std::uint32_t argb, float& outR, float& outG, float& outB) noexcept
{
    outR = static_cast<float>((argb >> 16u) & 0xFFu) / 255.0f;
    outG = static_cast<float>((argb >> 8u) & 0xFFu) / 255.0f;
    outB = static_cast<float>(argb & 0xFFu) / 255.0f;
}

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

void ApplyPreviewOrCommit(const InspectorContext& ctx,
                          const std::shared_ptr<History::InteractiveEdit>& edit,
                          const std::string& label,
                          bool commit,
                          const std::function<void(Comp&)>& mutate)
{
    ECS::World* world = ResolveWorld(ctx);
    if (!world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity) || !world->HasComponent<Comp>(ctx.Entity))
        return;

    auto writeValue = [world, entity = ctx.Entity, mutate]() {
        if (const Comp* cur = world->GetComponent<Comp>(entity))
        {
            Comp next = *cur;
            mutate(next);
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
            label,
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
        ApplyPreviewOrCommit(ctx, edit, "Change " + label, commit,
                             [setter, value](Comp& c) { setter(c, value); });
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
                ApplyImmediate(ctx, "Change " + label,
                               [setter, idx = static_cast<int>(i)](Comp& c) { setter(c, idx); });
                break;
            }
        }
    });
    cell->AddChild(std::move(dd));
}

void AddColorRow(UIElement* parent, const InspectorContext& ctx, const std::string& label,
                 float curR, float curG, float curB,
                 float defR, float defG, float defB,
                 std::function<void(Comp&, float, float, float)> setter)
{
    const std::uint32_t initialArgb = PackSrgbArgb(curR, curG, curB);
    const InspectorUI::ColorSwatchRow row = InspectorUI::AddColorSwatchRow(
        parent, label, "Click to pick color; double-click label to reset",
        initialArgb, InspectorUI::FormatColorRgb(curR, curG, curB));
    if (!row.Swatch || !row.Value)
        return;

    auto updateUI = [swatchRef = UIElement::MakeWeakRef(row.Swatch),
                     labelRef = UIElement::MakeWeakRef(row.Value),
                     ctx](float r, float g, float b) {
        if (UIElement* swatch = swatchRef.Get())
            InspectorUI::StyleColorSwatch(swatch, PackSrgbArgb(r, g, b));
        if (Label* val = labelRef.Get())
            val->SetText(InspectorUI::FormatColorRgb(r, g, b));
    };

    auto openPicker = [ctx, label, setter, updateUI, curR, curG, curB](UIEvent& ev) {
        if (ev.Button != 0 || !ctx.OpenColorPickerWindow)
            return;
        ev.Stop();

        ECS::World* world = ResolveWorld(ctx);
        float openR = curR, openG = curG, openB = curB;
        if (world && ctx.Entity.IsValid() && world->IsValid(ctx.Entity))
        {
            if (const Comp* c = world->GetComponent<Comp>(ctx.Entity))
            {
                if (label == "Water Color")
                {
                    openR = c->WaterColorR;
                    openG = c->WaterColorG;
                    openB = c->WaterColorB;
                }
                else
                {
                    openR = c->FoamColorR;
                    openG = c->FoamColorG;
                    openB = c->FoamColorB;
                }
            }
        }
        auto edit = std::make_shared<History::InteractiveEdit>();
        ColorPickerCallbacks callbacks{};
        callbacks.onValueChanging = [ctx, edit, label, setter, updateUI](std::uint32_t argb, float) {
            float r = 0.0f, g = 0.0f, b = 0.0f;
            UnpackSrgbArgb(argb, r, g, b);
            ApplyPreviewOrCommit(ctx, edit, "Change " + label, false,
                                 [setter, r, g, b](Comp& c) { setter(c, r, g, b); });
            updateUI(r, g, b);
        };
        callbacks.onApply = [ctx, edit, label, setter, updateUI](std::uint32_t argb, float) {
            float r = 0.0f, g = 0.0f, b = 0.0f;
            UnpackSrgbArgb(argb, r, g, b);
            ApplyPreviewOrCommit(ctx, edit, "Change " + label, true,
                                 [setter, r, g, b](Comp& c) { setter(c, r, g, b); });
            updateUI(r, g, b);
        };
        callbacks.onCancel = [ctx, edit]() {
            if (*edit)
            {
                edit->Cancel();
                *edit = History::InteractiveEdit{};
            }
        };
        ctx.OpenColorPickerWindow(PackSrgbArgb(openR, openG, openB), 1.0f, std::move(callbacks));
    };

    row.Swatch->RegisterEventHandler(kEventMouseDown, openPicker);
    row.Value->RegisterEventHandler(kEventMouseDown, openPicker);

    if (row.Name)
    {
        auto lastClick = std::make_shared<std::chrono::steady_clock::time_point>();
        row.Name->RegisterEventHandler(
            kEventMouseDown, [ctx, label, setter, updateUI, defR, defG, defB, lastClick](UIEvent& ev) {
                if (ev.Button != 0)
                    return;
                const auto now = std::chrono::steady_clock::now();
                const auto elapsed =
                    std::chrono::duration_cast<std::chrono::milliseconds>(now - *lastClick);
                if (elapsed > std::chrono::milliseconds::zero() &&
                    elapsed < Platform::GetDoubleClickInterval())
                {
                    ev.Stop();
                    ApplyImmediate(ctx, "Reset " + label,
                                   [setter, defR, defG, defB](Comp& c) { setter(c, defR, defG, defB); });
                    updateUI(defR, defG, defB);
                    *lastClick = std::chrono::steady_clock::time_point{};
                }
                else
                {
                    *lastClick = now;
                }
            });
    }
}

std::unique_ptr<Button> MakeIconActionButton(const std::string& iconClass,
                                             const std::string& tooltip,
                                             std::function<void()> onClick,
                                             UIElement** outIcon = nullptr)
{
    auto btn = std::make_unique<Button>();
    btn->AddClass("inspector-action-button");
    btn->AddClass("intertidal-icon-action");
    btn->RequestSubtreeStyleAssetPath("UI/controls/InspectorActionButton/InspectorActionButton.css", "editor");
    auto icon = std::make_unique<UIElement>();
    icon->AddClass("inspector-action-icon");
    if (!iconClass.empty())
        icon->AddClass(iconClass);
    if (outIcon)
        *outIcon = icon.get();
    btn->InsertChild(0, std::move(icon));
    btn->SetTooltip(tooltip);
    btn->SetOnClick([onClick = std::move(onClick)](UIEvent&) { onClick(); });
    return btn;
}

void AddIconActionButton(UIElement* parent, const std::string& iconClass,
                         const std::string& tooltip, std::function<void()> onClick)
{
    parent->AddChild(MakeIconActionButton(iconClass, tooltip, std::move(onClick)));
}

int ResolutionScaleToIndex(float scale) noexcept
{
    if (scale <= 0.0f)
        return 0;
    if (scale < 0.625f)
        return 1;
    if (scale < 0.875f)
        return 2;
    return 3;
}

float IndexToResolutionScale(int index) noexcept
{
    switch (index)
    {
    case 1: return 0.5f;
    case 2: return 0.75f;
    case 3: return 1.0f;
    default: return 0.0f;
    }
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

    // Studio icon transport & action row directly on the component inspector.
    UIElement* actionRow = InspectorUI::AddRow(ctx.Parent);
    actionRow->AddClass("intertidal-transport-row");
    UIElement* playIconRaw = nullptr;
    Button* playRaw = nullptr;
    std::unique_ptr<Button> playBtn;
    playBtn = MakeIconActionButton(
        c.Paused ? "inspector-action-play" : "inspector-action-pause",
        c.Paused ? "Play Simulation" : "Pause Simulation",
        [&]() {},
        &playIconRaw);
    playRaw = playBtn.get();
    playRaw->SetOnClick([ctx,
                         playRef = UIElement::MakeWeakRef(playRaw),
                         iconRef = UIElement::MakeWeakRef(playIconRaw)](UIEvent&) {
        bool nowPaused = false;
        ApplyImmediate(ctx, "Toggle Intertidal Pause", [&nowPaused](Comp& x) {
            x.Paused = !x.Paused;
            nowPaused = x.Paused;
        });
        if (UIElement* icon = iconRef.Get())
        {
            icon->RemoveClass(nowPaused ? "inspector-action-pause" : "inspector-action-play");
            icon->AddClass(nowPaused ? "inspector-action-play" : "inspector-action-pause");
        }
        if (auto* b = dynamic_cast<Button*>(playRef.Get()))
            b->SetTooltip(nowPaused ? "Play Simulation" : "Pause Simulation");
    });
    actionRow->AddChild(std::move(playBtn));

    AddIconActionButton(actionRow, "inspector-action-step", "Step Simulation One Frame", [ctx]() {
        ApplyImmediate(ctx, "Step Intertidal", [](Comp& x) { ++x.StepRequestNonce; });
    });
    AddIconActionButton(actionRow, "inspector-action-restart", "Restart Simulation", [ctx]() {
        ApplyImmediate(ctx, "Restart Intertidal", [](Comp& x) { ++x.RestartRequestNonce; });
    });
    AddIconActionButton(actionRow, "intertidal-action-reset", "Reset Settings to Defaults", [ctx]() {
        ApplyImmediate(ctx, "Reset Intertidal Settings", [](Comp& x) {
            Comp fresh{};
            fresh.StepRequestNonce = x.StepRequestNonce;
            fresh.RestartRequestNonce = x.RestartRequestNonce;
            x = fresh;
        });
    });

    if (Foldout* general = AddSection(ctx.Parent, "General", "Simulation", true))
    {
        UIElement* body = general->GetContentContainer();
        auto intersectionGroup = std::make_unique<UIElement>();
        UIElement* intersectionRaw = intersectionGroup.get();
        if (c.Mode == Intertidal::IntertidalMode::BasaltCove)
            intersectionRaw->AddClass("hidden");

        auto wholeOceanGroup = std::make_unique<UIElement>();
        UIElement* wholeOceanRaw = wholeOceanGroup.get();
        if (c.Mode != Intertidal::IntertidalMode::WholeOcean)
            wholeOceanRaw->AddClass("hidden");

        AddChoiceDropdown(
            body, ctx, "Mode", {"Scene Intersection", "Basalt Cove", "Whole Ocean"},
            static_cast<int>(c.Mode),
            [intersectionRef = UIElement::MakeWeakRef(intersectionRaw),
             wholeOceanRef = UIElement::MakeWeakRef(wholeOceanRaw)](Comp& x, int i) {
                x.Mode = static_cast<Intertidal::IntertidalMode>(i);
                if (UIElement* g = intersectionRef.Get())
                {
                    if (x.Mode != Intertidal::IntertidalMode::BasaltCove)
                        g->RemoveClass("hidden");
                    else
                        g->AddClass("hidden");
                }
                if (UIElement* og = wholeOceanRef.Get())
                {
                    if (x.Mode == Intertidal::IntertidalMode::WholeOcean)
                        og->RemoveClass("hidden");
                    else
                        og->AddClass("hidden");
                }
            });
        AddChoiceDropdown(body, ctx, "Quality", {"Lite", "Low", "Medium", "High", "Ultra"},
                          static_cast<int>(c.Quality),
                          [](Comp& x, int i) { x.Quality = static_cast<Intertidal::IntertidalQuality>(i); });
        AddChoiceDropdown(body, ctx, "Solver", {"Adaptive", "PIC / APIC", "SPH"},
                          static_cast<int>(c.Solver),
                          [](Comp& x, int i) { x.Solver = static_cast<Intertidal::IntertidalSolver>(i); });
        AddFloatSlider(body, ctx, "Speed", c.PlaybackSpeed, 0.25f, 2.0f, d.PlaybackSpeed,
                       [](Comp& x, float v) { x.PlaybackSpeed = v; }, "x");
        AddChoiceDropdown(body, ctx, "Resolution", {"Auto", "0.5x", "0.75x", "1.0x"},
                          ResolutionScaleToIndex(c.ResolutionScale),
                          [](Comp& x, int i) { x.ResolutionScale = IndexToResolutionScale(i); });
        AddToggle(body, ctx, "Render in Scene View", c.RenderInSceneView,
                  [](Comp& x, bool v) { x.RenderInSceneView = v; });

        AddFloatSlider(intersectionRaw, ctx, "Boundary Feather", c.BoundaryFeather, 0.02f, 0.6f, d.BoundaryFeather,
                       [](Comp& x, float v) { x.BoundaryFeather = v; });
        AddFloatSlider(intersectionRaw, ctx, "Seabed Depth", c.SeabedDepth, 0.04f, 0.32f, d.SeabedDepth,
                       [](Comp& x, float v) { x.SeabedDepth = v; }, "m");
        AddFloatSlider(intersectionRaw, ctx, "Obstacle Padding", c.ObstaclePadding, -0.02f, 0.15f, d.ObstaclePadding,
                       [](Comp& x, float v) { x.ObstaclePadding = v; }, "m");
        AddToggle(intersectionRaw, ctx, "Foam on Obstacles", c.IncludeFoamOnObstacles,
                  [](Comp& x, bool v) { x.IncludeFoamOnObstacles = v; });
        body->AddChild(std::move(intersectionGroup));

        AddToggle(wholeOceanRaw, ctx, "Follow Game Camera", c.FollowCamera,
                  [](Comp& x, bool v) { x.FollowCamera = v; });
        AddFloatSlider(wholeOceanRaw, ctx, "Horizon Distance", c.OceanHorizonMeters, 100.0f, 20000.0f, d.OceanHorizonMeters,
                       [](Comp& x, float v) { x.OceanHorizonMeters = v; }, "m");
        AddFloatSlider(wholeOceanRaw, ctx, "Open Sea Waves", c.OpenSeaWaveHeight, 0.0f, 2.0f, d.OpenSeaWaveHeight,
                       [](Comp& x, float v) { x.OpenSeaWaveHeight = v; });
        AddToggle(wholeOceanRaw, ctx, "Underwater Effect", c.EnableUnderwater,
                  [](Comp& x, bool v) { x.EnableUnderwater = v; });
        AddFloatSlider(wholeOceanRaw, ctx, "Underwater Fog", c.UnderwaterFogDensity, 0.005f, 0.5f, d.UnderwaterFogDensity,
                       [](Comp& x, float v) { x.UnderwaterFogDensity = v; });
        body->AddChild(std::move(wholeOceanGroup));
    }

    if (Foldout* water = AddSection(ctx.Parent, "Water", "Water", false))
    {
        UIElement* body = water->GetContentContainer();
        AddColorRow(body, ctx, "Water Color", c.WaterColorR, c.WaterColorG, c.WaterColorB,
                    d.WaterColorR, d.WaterColorG, d.WaterColorB,
                    [](Comp& x, float r, float g, float b) {
                        x.WaterColorR = r;
                        x.WaterColorG = g;
                        x.WaterColorB = b;
                    });
        AddFloatSlider(body, ctx, "Clarity", c.WaterClarity, 0.2f, 3.0f, d.WaterClarity,
                       [](Comp& x, float v) { x.WaterClarity = v; });
        AddFloatSlider(body, ctx, "Ripples", c.WaterRipples, 0.0f, 2.0f, d.WaterRipples,
                       [](Comp& x, float v) { x.WaterRipples = v; });
        AddFloatSlider(body, ctx, "Reflections", c.WaterReflections, 0.0f, 2.0f, d.WaterReflections,
                       [](Comp& x, float v) { x.WaterReflections = v; });
    }

    if (Foldout* light = AddSection(ctx.Parent, "Light", "Lighting", false))
    {
        UIElement* body = light->GetContentContainer();
        auto manualGroup = std::make_unique<UIElement>();
        UIElement* manualRaw = manualGroup.get();
        if (c.UseSceneLighting)
            manualRaw->AddClass("hidden");

        AddToggle(body, ctx, "Use Scene Lighting", c.UseSceneLighting,
                  [manualRef = UIElement::MakeWeakRef(manualRaw)](Comp& x, bool v) {
                      x.UseSceneLighting = v;
                      if (UIElement* g = manualRef.Get())
                      {
                          if (v)
                              g->AddClass("hidden");
                          else
                              g->RemoveClass("hidden");
                      }
                  });
        AddFloatSlider(body, ctx, "Sun Multiplier", c.LightSun, 0.0f, 2.5f, d.LightSun,
                       [](Comp& x, float v) { x.LightSun = v; });
        AddFloatSlider(body, ctx, "Sky Multiplier", c.LightSky, 0.0f, 2.5f, d.LightSky,
                       [](Comp& x, float v) { x.LightSky = v; });

        AddToggle(manualRaw, ctx, "Day Cycle", c.DayCycle, [](Comp& x, bool v) { x.DayCycle = v; });
        AddFloatSlider(manualRaw, ctx, "Sun Direction", c.LightDirectionDeg, -180.0f, 180.0f, d.LightDirectionDeg,
                       [](Comp& x, float v) { x.LightDirectionDeg = v; }, "deg");
        AddFloatSlider(manualRaw, ctx, "Sun Elevation", c.LightHeightDeg, 0.0f, 89.0f, d.LightHeightDeg,
                       [](Comp& x, float v) { x.LightHeightDeg = v; }, "deg");
        body->AddChild(std::move(manualGroup));
    }

    if (Foldout* motion = AddSection(ctx.Parent, "Motion", "Motion", false))
    {
        UIElement* body = motion->GetContentContainer();
        AddToggle(body, ctx, "Use Scene Wind", c.UseSceneWind,
                  [](Comp& x, bool v) { x.UseSceneWind = v; });
        AddFloatSlider(body, ctx, "Waves", c.MotionWaves, 0.0f, 2.0f, d.MotionWaves,
                       [](Comp& x, float v) { x.MotionWaves = v; });
        AddFloatSlider(body, ctx, "PIC to APIC", c.MotionApic, 0.0f, 1.0f, d.MotionApic,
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
        AddColorRow(body, ctx, "Foam Color", c.FoamColorR, c.FoamColorG, c.FoamColorB,
                    d.FoamColorR, d.FoamColorG, d.FoamColorB,
                    [](Comp& x, float r, float g, float b) {
                        x.FoamColorR = r;
                        x.FoamColorG = g;
                        x.FoamColorB = b;
                    });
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

    if (Foldout* debug = AddSection(ctx.Parent, "Debug", "Debug", false))
    {
        UIElement* body = debug->GetContentContainer();
        AddChoiceDropdown(body, ctx, "View", {"Beauty", "Clay", "Particles", "Wetness", "Mesh"},
                          static_cast<int>(c.ViewMode),
                          [](Comp& x, int i) { x.ViewMode = static_cast<Intertidal::IntertidalViewMode>(i); });
        AddFloatSlider(body, ctx, "Split", c.SplitRatio, 0.0f, 1.0f, d.SplitRatio,
                       [](Comp& x, float v) { x.SplitRatio = v; });
    }
}

} // namespace GameEngine::IntertidalEditor
