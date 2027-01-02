#include "GlowingPlanktonInspector.h"

#include "GlowingPlanktonComponent.h"
#include "GlowingPlanktonPanel.h"
#include "GlowingPlanktonService.h"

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

namespace GameEngine::GlowingPlanktonEditor
{
namespace
{

using Comp = Components::GlowingPlankton;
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

Foldout* AddSection(UIElement* parent, std::string_view key, std::string_view title,
                    const std::string& iconClass, bool expandedByDefault)
{
    if (!parent)
        return nullptr;
    const std::string fullKey = "GlowingPlankton/" + std::string(key);
    bool& expanded = SectionExpanded(fullKey, expandedByDefault);
    auto section = std::make_unique<Foldout>();
    Foldout* raw = section.get();
    raw->SetTitle(std::string(title));
    raw->SetIconClass(iconClass);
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
                     labelRef = UIElement::MakeWeakRef(row.Value)](float r, float g, float b) {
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
                openR = c->GlowColorR;
                openG = c->GlowColorG;
                openB = c->GlowColorB;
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
        callbacks.onCancel = [edit]() {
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
    btn->AddClass("gp-icon-action");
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

} // namespace

void BuildGlowingPlanktonInspector(const InspectorContext& ctx)
{
    ECS::World* world = ResolveWorld(ctx);
    if (!ctx.Parent || !world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
        return;
    const Comp* compPtr = world->GetComponent<Comp>(ctx.Entity);
    if (!compPtr)
        return;
    const Comp c = *compPtr;
    const Comp d{};

    InspectorUI::AddInfoCard(
        ctx.Parent,
        "Bioluminescent night sea simulation with 256x256 FFT swell, dispersive ripples, 2D incompressible current, GPU sparks, fleeing fish, scanned rocks, and night sky. Use the Stir Tool in Scene View or the Glowing Plankton panel to drag through the water.");

    // Studio icon transport & action row
    UIElement* actionRow = InspectorUI::AddRow(ctx.Parent);
    actionRow->AddClass("gp-transport-row");
    UIElement* playIconRaw = nullptr;
    auto playBtn = MakeIconActionButton(
        c.Paused ? "inspector-action-play" : "inspector-action-pause",
        c.Paused ? "Play Simulation" : "Pause Simulation",
        [] {},
        &playIconRaw);
    Button* playRaw = playBtn.get();
    playRaw->SetOnClick([ctx, playRef = UIElement::MakeWeakRef(playRaw), iconRef = UIElement::MakeWeakRef(playIconRaw)](UIEvent&) {
        bool nowPaused = false;
        ApplyImmediate(ctx, "Toggle Glowing Plankton Pause", [&nowPaused](Comp& x) {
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
        ApplyImmediate(ctx, "Step Glowing Plankton", [](Comp& x) { ++x.StepRequestNonce; });
    });
    AddIconActionButton(actionRow, "gp-action-splash", "Trigger Splash Drop", [ctx]() {
        ApplyImmediate(ctx, "Splash Glowing Plankton", [](Comp& x) { ++x.SplashRequestNonce; });
    });
    AddIconActionButton(actionRow, "gp-action-swirl", "Run Demo Swirl Stroke", [ctx]() {
        ApplyImmediate(ctx, "Swirl Glowing Plankton", [](Comp& x) { ++x.SwirlRequestNonce; });
    });
    AddIconActionButton(actionRow, "gp-action-camera", "Focus Cove Camera", [ctx]() {
        if (ECS::World* w = ResolveWorld(ctx))
            FocusGlowingPlanktonCove(*w, ctx.Entity);
    });
    AddIconActionButton(actionRow, "inspector-action-restart", "Restart Simulation", [ctx]() {
        ApplyImmediate(ctx, "Restart Glowing Plankton", [](Comp& x) { ++x.RestartRequestNonce; });
    });
    AddIconActionButton(actionRow, "gp-action-reset", "Reset Settings to Defaults", [ctx]() {
        ApplyImmediate(ctx, "Reset Glowing Plankton Settings", [](Comp& x) {
            Comp fresh{};
            fresh.StepRequestNonce = x.StepRequestNonce;
            fresh.RestartRequestNonce = x.RestartRequestNonce;
            fresh.SplashRequestNonce = x.SplashRequestNonce;
            fresh.SwirlRequestNonce = x.SwirlRequestNonce;
            x = fresh;
        });
    });

    if (Foldout* sim = AddSection(ctx.Parent, "Simulation", "Simulation", "gp-sec-icon-sim", true))
    {
        UIElement* body = sim->GetContentContainer();
        AddToggle(body, ctx, "Enabled", c.Enabled, [](Comp& x, bool v) { x.Enabled = v; });
        AddToggle(body, ctx, "Render in Scene View", c.RenderInSceneView, [](Comp& x, bool v) { x.RenderInSceneView = v; });
        AddToggle(body, ctx, "Welcome Swirl", c.WelcomeSwirl, [](Comp& x, bool v) { x.WelcomeSwirl = v; });
        AddChoiceDropdown(body, ctx, "Quality Tier", {"Balanced", "High"},
                          static_cast<int>(c.Quality),
                          [](Comp& x, int i) { x.Quality = static_cast<GlowingPlankton::QualityTier>(i); });
        AddChoiceDropdown(body, ctx, "Ambient Activity", {"Calm", "Gentle Splashes", "Active Swirls"},
                          static_cast<int>(c.Activity),
                          [](Comp& x, int i) { x.Activity = static_cast<GlowingPlankton::AmbientActivity>(i); });
        AddFloatSlider(body, ctx, "Speed", c.PlaybackSpeed, 0.1f, 2.5f, d.PlaybackSpeed,
                       [](Comp& x, float v) { x.PlaybackSpeed = v; }, "x");
        AddFloatSlider(body, ctx, "Resolution Scale", c.ResolutionScale, 0.4f, 1.0f, d.ResolutionScale,
                       [](Comp& x, float v) { x.ResolutionScale = v; }, "x");
    }

    if (Foldout* glow = AddSection(ctx.Parent, "Bioluminescence", "Bioluminescence", "gp-sec-icon-glow", true))
    {
        UIElement* body = glow->GetContentContainer();
        AddColorRow(body, ctx, "Glow Color", c.GlowColorR, c.GlowColorG, c.GlowColorB,
                    d.GlowColorR, d.GlowColorG, d.GlowColorB,
                    [](Comp& x, float r, float g, float b) {
                        x.GlowColorR = r;
                        x.GlowColorG = g;
                        x.GlowColorB = b;
                    });
        AddFloatSlider(body, ctx, "Intensity", c.GlowIntensity, 0.0f, 3.0f, d.GlowIntensity,
                       [](Comp& x, float v) { x.GlowIntensity = v; });
        AddFloatSlider(body, ctx, "Flash Duration", c.FlashDuration, 0.04f, 1.0f, d.FlashDuration,
                       [](Comp& x, float v) { x.FlashDuration = v; }, "s");
        AddFloatSlider(body, ctx, "Afterglow Duration", c.AfterglowDuration, 0.1f, 4.0f, d.AfterglowDuration,
                       [](Comp& x, float v) { x.AfterglowDuration = v; }, "s");
        AddFloatSlider(body, ctx, "Reserve Refill", c.ReserveRefillSeconds, 0.5f, 20.0f, d.ReserveRefillSeconds,
                       [](Comp& x, float v) { x.ReserveRefillSeconds = v; }, "s");
        AddFloatSlider(body, ctx, "Spark Gain", c.ParticleGain, 0.0f, 10.0f, d.ParticleGain,
                       [](Comp& x, float v) { x.ParticleGain = v; });
        AddFloatSlider(body, ctx, "Filament Density", c.FilamentDensity, 0.1f, 2.5f, d.FilamentDensity,
                       [](Comp& x, float v) { x.FilamentDensity = v; });
    }

    if (Foldout* water = AddSection(ctx.Parent, "Water", "Water & Waves", "gp-sec-icon-water", false))
    {
        UIElement* body = water->GetContentContainer();
        AddFloatSlider(body, ctx, "Swell Scale", c.SwellScale, 0.0f, 2.5f, d.SwellScale,
                       [](Comp& x, float v) { x.SwellScale = v; });
        AddFloatSlider(body, ctx, "Interactive Waves", c.InteractiveWaveScale, 0.0f, 2.5f, d.InteractiveWaveScale,
                       [](Comp& x, float v) { x.InteractiveWaveScale = v; });
        AddFloatSlider(body, ctx, "Hollow Depth", c.HollowDepth, 0.0f, 2.5f, d.HollowDepth,
                       [](Comp& x, float v) { x.HollowDepth = v; });
        AddFloatSlider(body, ctx, "Wave Damping", c.WaveDamping, 0.1f, 3.0f, d.WaveDamping,
                       [](Comp& x, float v) { x.WaveDamping = v; });
        AddFloatSlider(body, ctx, "Vorticity", c.VorticityStrength, 0.0f, 15.0f, d.VorticityStrength,
                       [](Comp& x, float v) { x.VorticityStrength = v; });
        AddFloatSlider(body, ctx, "Offshore Rollers", c.RollerStrength, 0.0f, 2.5f, d.RollerStrength,
                       [](Comp& x, float v) { x.RollerStrength = v; });
        AddChoiceDropdown(body, ctx, "Fish Count", {"0", "1", "2", "3"},
                          std::clamp(c.FishCount, 0, 3),
                          [](Comp& x, int i) { x.FishCount = i; });
        AddFloatSlider(body, ctx, "Fish Flee Radius", c.FishFleeRadius, 0.2f, 2.5f, d.FishFleeRadius,
                       [](Comp& x, float v) { x.FishFleeRadius = v; }, "m");
    }

    if (Foldout* sky = AddSection(ctx.Parent, "Sky", "Night Sky & Lighting", "gp-sec-icon-sky", false))
    {
        UIElement* body = sky->GetContentContainer();
        AddToggle(body, ctx, "Include Night Sky", c.IncludeSky, [](Comp& x, bool v) { x.IncludeSky = v; });
        AddToggle(body, ctx, "Upstream Filmic Look", c.UpstreamFilmicLook, [](Comp& x, bool v) { x.UpstreamFilmicLook = v; });
        AddFloatSlider(body, ctx, "Exposure", c.Exposure, 0.2f, 4.0f, d.Exposure,
                       [](Comp& x, float v) { x.Exposure = v; });
        AddFloatSlider(body, ctx, "Bloom Strength", c.BloomStrength, 0.0f, 0.35f, d.BloomStrength,
                       [](Comp& x, float v) { x.BloomStrength = v; });
        AddFloatSlider(body, ctx, "Milky Way", c.MilkyWayIntensity, 0.0f, 3.0f, d.MilkyWayIntensity,
                       [](Comp& x, float v) { x.MilkyWayIntensity = v; });
        AddFloatSlider(body, ctx, "Stars", c.StarBrightness, 0.0f, 3.0f, d.StarBrightness,
                       [](Comp& x, float v) { x.StarBrightness = v; });
        AddFloatSlider(body, ctx, "Coastal Lamps", c.CoastalLampsIntensity, 0.0f, 3.0f, d.CoastalLampsIntensity,
                       [](Comp& x, float v) { x.CoastalLampsIntensity = v; });
        AddFloatSlider(body, ctx, "Water Absorption", c.WaterAbsorption, 0.2f, 2.5f, d.WaterAbsorption,
                       [](Comp& x, float v) { x.WaterAbsorption = v; });
    }

    if (Foldout* audio = AddSection(ctx.Parent, "Audio", "Audio", "gp-sec-icon-audio", false))
    {
        UIElement* body = audio->GetContentContainer();
        AddToggle(body, ctx, "Enable Water Audio", c.EnableAudio, [](Comp& x, bool v) { x.EnableAudio = v; });
        AddFloatSlider(body, ctx, "Master Volume", c.MasterVolume, 0.0f, 1.0f, d.MasterVolume,
                       [](Comp& x, float v) { x.MasterVolume = v; });
        AddFloatSlider(body, ctx, "Ambience Volume", c.AmbienceVolume, 0.0f, 1.5f, d.AmbienceVolume,
                       [](Comp& x, float v) { x.AmbienceVolume = v; });
        AddFloatSlider(body, ctx, "Interaction Volume", c.InteractionVolume, 0.0f, 1.5f, d.InteractionVolume,
                       [](Comp& x, float v) { x.InteractionVolume = v; });
    }
}

} // namespace GameEngine::GlowingPlanktonEditor
