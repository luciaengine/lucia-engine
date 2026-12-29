#include "FireyJsInspector.h"

#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "EditorChangeNotifications.h"
#include "FireyJsComponent.h"
#include "FireyJsMeshBuilder.h"
#include "FireyJsThermal.h"
#include "FireyJsTypes.h"
#include "InspectorRegistry.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "Types/FlatMap.h"
#include "Types/FormatNumber.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Foldout.h"
#include "UI/Controls/IntField.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/Slider.h"
#include "UI/Controls/Toggle.h"
#include "UndoRedo/History/HistorySnapshotCommand.h"
#include "UndoRedo/UndoRedoService.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::FireyJs
{
namespace
{

using Comp = Components::FireyEffect;
using History = Editor::UndoRedoService;
using Snapshot = History::SnapshotTarget::Snapshot;

bool& SectionExpandedState(const std::string& key, bool expandedByDefault)
{
    static FlatMap<std::string, bool> s_Flags;
    if (bool* found = s_Flags.Find(key))
        return *found;
    return s_Flags.InsertOrAssign(key, expandedByDefault);
}

Foldout* AddSection(UIElement* parent, std::string_view key, std::string_view title, bool expandedByDefault)
{
    if (!parent)
        return nullptr;

    const std::string fullKey = "FireyEffect/" + std::string(key);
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

struct ReadoutState
{
    UIElement::WeakRef<Label> SceneLine;
    UIElement::WeakRef<Label> ThermalLine;
    UIElement::WeakRef<Label> AudioLine;

    void Refresh(const Comp& comp) const
    {
        Comp clean = comp;
        SanitizeFireyComponent(clean);

        const FireyScenePreset& preset = GetFireyScenePreset(static_cast<FireySceneId>(clean.Scene));
        const FireyPalette& palette = GetFireyPalette(static_cast<FireyPaletteId>(clean.Palette));
        const FireyTimbre& timbre = GetFireyTimbre(preset.DefaultTimbre);

        FireyThermalBody body(static_cast<FireyThermalMaterial>(clean.ThermalMaterial),
                              static_cast<int32_t>(clean.Seed),
                              0.2f);
        body.Step(std::min(20.0f, clean.TimeSeconds),
                  clean.Lit ? clean.HeatInput : 0.0f,
                  clean.Cooling,
                  clean.Oxygen);
        const FireyThermalState& th = body.State();

        const float windSpeed = std::clamp(std::hypot(clean.WindX, clean.WindZ) / 8.0f, 0.0f, 1.0f);
        const FireyAudioParams audio = ComputeFireyAudioParams(
            preset.DefaultTimbre,
            clean.Lit ? std::clamp(clean.Intensity, 0.0f, 1.0f) : 0.0f,
            windSpeed,
            clean.DistanceMeters,
            clean.Pan,
            clean.AudioGain);

        const std::string sceneText =
            std::string(SceneGroupLabel(preset.Group)) + " | " +
            std::string(EmitterKindLabel(preset.Kind)) + " | Palette: " +
            std::string(palette.Label);
        const std::string thermalText =
            "Phase: " + std::string(ThermalPhaseLabel(th.Phase)) +
            " | Heat: " + FormatFixed(th.Heat, 2) +
            " | Glow: " + FormatFixed(th.Glow, 2) +
            " | Fuel: " + FormatFixed(th.Fuel, 2);
        const std::string audioText =
            "Timbre: " + std::string(timbre.Key) +
            " | Gain: " + FormatFixed(audio.EffectiveGain, 2) +
            " | L/R: " + FormatFixed(audio.LeftGain, 2) + "/" + FormatFixed(audio.RightGain, 2) +
            " | Cutoff: " + FormatFixed(audio.AirCutoffHz, 0) + " Hz";

        if (auto* l = SceneLine.Get())
            l->SetText(sceneText);
        if (auto* l = ThermalLine.Get())
            l->SetText(thermalText);
        if (auto* l = AudioLine.Get())
            l->SetText(audioText);
    }
};

struct FireyEditTarget
{
    ECS::World* World = nullptr;
    std::function<ECS::World*()> GetWorld;
    ECS::EntityHandle Entity{};
    Editor::EditorChangeNotifications* Notifications = nullptr;
    std::weak_ptr<ReadoutState> Readout;

    ECS::World* ResolveWorld() const { return GetWorld ? GetWorld() : World; }

    static bool Capture(const FireyEditTarget& target, Snapshot& outBytes)
    {
        ECS::World* world = target.ResolveWorld();
        if (!world || !target.Entity.IsValid() || !world->IsValid(target.Entity))
            return false;
        const auto* comp = world->GetComponent<Comp>(target.Entity);
        if (!comp)
            return false;
        outBytes.resize(sizeof(Comp));
        std::memcpy(outBytes.data(), comp, sizeof(Comp));
        return true;
    }

    static bool Restore(const FireyEditTarget& target, const Snapshot& bytes)
    {
        ECS::World* world = target.ResolveWorld();
        if (!world || !target.Entity.IsValid() || !world->IsValid(target.Entity) || bytes.size() != sizeof(Comp))
            return false;
        Comp restored{};
        std::memcpy(&restored, bytes.data(), sizeof(Comp));
        SanitizeFireyComponent(restored);
        world->AddComponentImmediate(target.Entity, restored);
        return true;
    }

    static void Notify(const FireyEditTarget& target, Editor::EditChangeKind kind)
    {
        ECS::World* world = target.ResolveWorld();
        if (!world || !target.Entity.IsValid() || !world->IsValid(target.Entity))
            return;
        if (target.Notifications)
            target.Notifications->NotifyComponentChange<Comp>(world, target.Entity, kind);
        if (auto readout = target.Readout.lock())
        {
            if (const auto* comp = world->GetComponent<Comp>(target.Entity))
                readout->Refresh(*comp);
        }
    }

    bool Write(const std::function<void(Comp&)>& mutate) const
    {
        ECS::World* world = ResolveWorld();
        if (!world || !Entity.IsValid() || !world->IsValid(Entity))
            return false;
        const auto* existing = world->GetComponent<Comp>(Entity);
        if (!existing)
            return false;
        Comp updated{};
        std::memcpy(&updated, existing, sizeof(Comp));
        mutate(updated);
        SanitizeFireyComponent(updated);
        if (updated == *existing)
            return false;
        updated.Revision = existing->Revision + 1u;
        world->AddComponentImmediate(Entity, updated);
        return true;
    }
};

void ApplyDiscreteEdit(const FireyEditTarget& target,
                       History* undo,
                       const std::string& label,
                       const std::function<void(Comp&)>& mutate,
                       const std::function<void()>& afterRefresh = {})
{
    Snapshot before;
    if (!FireyEditTarget::Capture(target, before))
        return;

    Comp afterComp{};
    std::memcpy(&afterComp, before.data(), sizeof(Comp));
    mutate(afterComp);
    SanitizeFireyComponent(afterComp);
    Comp beforeComp{};
    std::memcpy(&beforeComp, before.data(), sizeof(Comp));
    if (afterComp == beforeComp)
        return;
    afterComp.Revision = beforeComp.Revision + 1u;

    Snapshot after(sizeof(Comp));
    std::memcpy(after.data(), &afterComp, sizeof(Comp));

    if (undo)
    {
        undo->Execute(std::make_unique<Editor::HistorySnapshotCommand>(
            label,
            History::SnapshotTarget(target,
                                    &FireyEditTarget::Capture,
                                    &FireyEditTarget::Restore,
                                    &FireyEditTarget::Notify),
            std::move(before),
            std::move(after)));
    }
    else
    {
        if (FireyEditTarget::Restore(target, after))
            FireyEditTarget::Notify(target, Editor::EditChangeKind::Commit);
    }

    if (afterRefresh)
        afterRefresh();
}

void AddFloatSlider(UIElement* body,
                    const FireyEditTarget& target,
                    History* undo,
                    const std::string& label,
                    float current,
                    float minV,
                    float maxV,
                    float defaultV,
                    const char* tooltip,
                    std::function<void(Comp&, float)> setter)
{
    auto edit = std::make_shared<History::InteractiveEdit>();
    auto apply = [target, edit, undo, label, setter](float value, bool commit) {
        if (!undo)
        {
            if (target.Write([&setter, value](Comp& c) { setter(c, value); }))
            {
                FireyEditTarget::Notify(
                    target,
                    commit ? Editor::EditChangeKind::Commit : Editor::EditChangeKind::Preview);
            }
            return;
        }
        if (!*edit)
        {
            *edit = undo->BeginInteractiveEdit(
                label,
                History::SnapshotTarget(target,
                                        &FireyEditTarget::Capture,
                                        &FireyEditTarget::Restore,
                                        &FireyEditTarget::Notify));
        }
        if (!*edit)
            return;
        if (commit)
        {
            target.Write([&setter, value](Comp& c) { setter(c, value); });
            edit->Commit();
        }
        else
        {
            edit->Preview([target, setter, value] {
                target.Write([&setter, value](Comp& c) { setter(c, value); });
            });
        }
    };

    auto row = InspectorDrag::AddFloatSliderRow(
        body,
        label,
        current,
        minV,
        maxV,
        [apply](float v) { apply(v, false); },
        [apply](float v) { apply(v, true); },
        tooltip);
    if (row.Slider)
    {
        row.Slider->SetOnCancel([edit]() {
            if (*edit)
                edit->Cancel();
        });
    }
    InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, defaultV);
}

void AddToggleRow(UIElement* body,
                  const FireyEditTarget& target,
                  History* undo,
                  const std::string& label,
                  bool initial,
                  const char* tooltip,
                  std::function<void(Comp&, bool)> setter)
{
    UIElement* row = InspectorUI::AddRow(body);
    InspectorUI::AddLabel(row, label);
    UIElement* cell = InspectorUI::AddFieldContainer(row);
    auto toggle = std::make_unique<Toggle>();
    toggle->SetChecked(initial);
    if (tooltip)
        toggle->SetTooltip(tooltip);
    toggle->SetOnValueChanged([target, undo, label, setter](const bool& v) {
        ApplyDiscreteEdit(target, undo, label, [&setter, v](Comp& c) { setter(c, v); });
    });
    cell->AddChild(std::move(toggle));
}

} // namespace

void BuildFireyJsInspector(const InspectorContext& ctx)
{
    ECS::World* world = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
    if (!ctx.Parent || !world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
        return;
    const auto* comp = world->GetComponent<Comp>(ctx.Entity);
    if (!comp)
        return;

    Comp snapshot = *comp;
    SanitizeFireyComponent(snapshot);

    auto readout = std::make_shared<ReadoutState>();
    FireyEditTarget target{};
    target.World = ctx.World;
    target.GetWorld = ctx.GetWorld;
    target.Entity = ctx.Entity;
    target.Notifications = ctx.ChangeNotifications;
    target.Readout = readout;

    // Preset & status section
    if (Foldout* presetSection = AddSection(ctx.Parent, "preset", "Preset & Palette", true))
    {
        UIElement* body = presetSection->GetContentContainer();

        // Scene preset dropdown (all 32 scenes)
        {
            UIElement* row = InspectorUI::AddRow(body);
            InspectorUI::AddLabel(row, "Scene");
            UIElement* cell = InspectorUI::AddFieldContainer(row);
            auto dd = std::make_unique<Dropdown>();
            dd->AddClass("inspector-dropdown");
            const auto& catalog = GetFireySceneCatalog();
            std::vector<Dropdown::Option> opts;
            opts.reserve(catalog.size());
            for (size_t i = 0; i < catalog.size(); ++i)
                opts.push_back({std::to_string(i), std::string(catalog[i].Label)});
            dd->SetOptions(opts, std::clamp(static_cast<int>(snapshot.Scene), 0, static_cast<int>(catalog.size()) - 1));
            dd->SetOnValueChanged([target, undo = ctx.Undo, refresh = ctx.RequestInspectorRefresh](const std::string& val) {
                const int idx = std::clamp(std::stoi(val), 0, static_cast<int>(FireySceneId::Count) - 1);
                ApplyDiscreteEdit(
                    target,
                    undo,
                    "Change FireyJS Scene",
                    [idx](Comp& c) { ApplyFireyScenePreset(c, static_cast<FireySceneId>(idx)); },
                    refresh);
            });
            cell->AddChild(std::move(dd));
        }

        // Palette dropdown (all 14 linear-radiance palettes)
        {
            UIElement* row = InspectorUI::AddRow(body);
            InspectorUI::AddLabel(row, "Palette");
            UIElement* cell = InspectorUI::AddFieldContainer(row);
            auto dd = std::make_unique<Dropdown>();
            dd->AddClass("inspector-dropdown");
            const auto& palettes = GetFireyPalettes();
            std::vector<Dropdown::Option> opts;
            opts.reserve(palettes.size());
            for (size_t i = 0; i < palettes.size(); ++i)
                opts.push_back({std::to_string(i), std::string(palettes[i].Label)});
            dd->SetOptions(opts, std::clamp(static_cast<int>(snapshot.Palette), 0, static_cast<int>(palettes.size()) - 1));
            dd->SetOnValueChanged([target, undo = ctx.Undo](const std::string& val) {
                const int idx = std::clamp(std::stoi(val), 0, static_cast<int>(FireyPaletteId::Count) - 1);
                ApplyDiscreteEdit(
                    target,
                    undo,
                    "Change FireyJS Palette",
                    [idx](Comp& c) { c.Palette = static_cast<uint8_t>(idx); });
            });
            cell->AddChild(std::move(dd));
        }

        // Quality dropdown
        {
            UIElement* row = InspectorUI::AddRow(body);
            InspectorUI::AddLabel(row, "Quality");
            UIElement* cell = InspectorUI::AddFieldContainer(row);
            auto dd = std::make_unique<Dropdown>();
            dd->AddClass("inspector-dropdown");
            const auto& qualities = GetFireyQualities();
            std::vector<Dropdown::Option> opts;
            opts.reserve(qualities.size());
            for (size_t i = 0; i < qualities.size(); ++i)
                opts.push_back({std::to_string(i), std::string(qualities[i].Label)});
            dd->SetOptions(opts, std::clamp(static_cast<int>(snapshot.Quality), 0, static_cast<int>(qualities.size()) - 1));
            dd->SetOnValueChanged([target, undo = ctx.Undo](const std::string& val) {
                const int idx = std::clamp(std::stoi(val), 0, static_cast<int>(FireyQuality::Count) - 1);
                ApplyDiscreteEdit(
                    target,
                    undo,
                    "Change FireyJS Quality",
                    [idx](Comp& c) { c.Quality = static_cast<uint8_t>(idx); });
            });
            cell->AddChild(std::move(dd));
        }

        // Thermal material dropdown
        {
            UIElement* row = InspectorUI::AddRow(body);
            InspectorUI::AddLabel(row, "Material");
            UIElement* cell = InspectorUI::AddFieldContainer(row);
            auto dd = std::make_unique<Dropdown>();
            dd->AddClass("inspector-dropdown");
            std::vector<Dropdown::Option> opts;
            for (int i = 0; i < static_cast<int>(FireyThermalMaterial::Count); ++i)
                opts.push_back({std::to_string(i), std::string(ThermalMaterialLabel(static_cast<FireyThermalMaterial>(i)))});
            dd->SetOptions(opts, std::clamp(static_cast<int>(snapshot.ThermalMaterial), 0, static_cast<int>(FireyThermalMaterial::Count) - 1));
            dd->SetOnValueChanged([target, undo = ctx.Undo](const std::string& val) {
                const int idx = std::clamp(std::stoi(val), 0, static_cast<int>(FireyThermalMaterial::Count) - 1);
                ApplyDiscreteEdit(
                    target,
                    undo,
                    "Change FireyJS Material",
                    [idx](Comp& c) { c.ThermalMaterial = static_cast<uint8_t>(idx); });
            });
            cell->AddChild(std::move(dd));
        }

        // Seed field
        {
            auto field = std::make_unique<IntField>();
            field->SetValueWithoutNotify(static_cast<int>(snapshot.Seed));
            field->SetOnValueChanged([target, undo = ctx.Undo](const int& v) {
                ApplyDiscreteEdit(
                    target,
                    undo,
                    "Edit FireyJS Seed",
                    [v](Comp& c) { c.Seed = static_cast<uint32_t>(std::max(0, v)); });
            });
            InspectorUI::AddFieldRow(body, "Seed", std::move(field), "Deterministic seed for flame shape and acoustic pattern.");
        }

        AddToggleRow(body, target, ctx.Undo, "Lit", snapshot.Lit, "Ignite or extinguish the emitter.",
                     [](Comp& c, bool v) { c.Lit = v; });
        AddToggleRow(body, target, ctx.Undo, "Hardware", snapshot.IncludeHardware, "Include procedural burner, bowl, nozzle, or forge base.",
                     [](Comp& c, bool v) { c.IncludeHardware = v; });
        AddToggleRow(body, target, ctx.Undo, "Casts Shadows", snapshot.CastsShadows, "Enable shadow casting for generated geometry.",
                     [](Comp& c, bool v) { c.CastsShadows = v; });
    }

    // Emitter & environment controls (live preview + single undo step + cancel)
    if (Foldout* emitterSection = AddSection(ctx.Parent, "emitter", "Emitter & Wind", true))
    {
        UIElement* body = emitterSection->GetContentContainer();
        const FireyScenePreset& preset = GetFireyScenePreset(static_cast<FireySceneId>(snapshot.Scene));
        AddFloatSlider(body, target, ctx.Undo, "Width (m)", snapshot.Width, 0.01f, 12.0f, preset.Width,
                       "Local emitter width in meters.", [](Comp& c, float v) { c.Width = v; });
        AddFloatSlider(body, target, ctx.Undo, "Height (m)", snapshot.Height, 0.02f, 16.0f, preset.Height,
                       "Local plume or flame height in meters.", [](Comp& c, float v) { c.Height = v; });
        AddFloatSlider(body, target, ctx.Undo, "Intensity", snapshot.Intensity, 0.0f, 2.0f, 1.0f,
                       "Throttle or flame intensity scale.", [](Comp& c, float v) { c.Intensity = v; });
        AddFloatSlider(body, target, ctx.Undo, "Smoke", snapshot.Smoke, 0.0f, 2.0f, preset.Smoke,
                       "Smoke density scale.", [](Comp& c, float v) { c.Smoke = v; });
        AddFloatSlider(body, target, ctx.Undo, "Sparks", snapshot.Sparks, 0.0f, 2.0f, 1.0f,
                       "Spark emission multiplier.", [](Comp& c, float v) { c.Sparks = v; });
        AddFloatSlider(body, target, ctx.Undo, "Wind X", snapshot.WindX, -10.0f, 10.0f, 0.0f,
                       "Horizontal wind velocity along X.", [](Comp& c, float v) { c.WindX = v; });
        AddFloatSlider(body, target, ctx.Undo, "Wind Z", snapshot.WindZ, -10.0f, 10.0f, 0.0f,
                       "Horizontal wind velocity along Z.", [](Comp& c, float v) { c.WindZ = v; });
        AddFloatSlider(body, target, ctx.Undo, "Pressure", snapshot.AmbientPressure, 0.0f, 1.0f, 1.0f,
                       "Normalized ambient pressure envelope for exhaust shock expansion.", [](Comp& c, float v) { c.AmbientPressure = v; });
        AddFloatSlider(body, target, ctx.Undo, "Time (s)", snapshot.TimeSeconds, 0.0f, 30.0f, preset.DefaultTime,
                       "Deterministic preview timestamp in seconds.", [](Comp& c, float v) { c.TimeSeconds = v; });
    }

    // Thermal & acoustic parameters
    if (Foldout* thermalSection = AddSection(ctx.Parent, "thermal", "Thermal & Audio", false))
    {
        UIElement* body = thermalSection->GetContentContainer();
        AddFloatSlider(body, target, ctx.Undo, "Heat Input", snapshot.HeatInput, 0.0f, 1.0f, 0.85f,
                       "Normalized thermal heat input.", [](Comp& c, float v) { c.HeatInput = v; });
        AddFloatSlider(body, target, ctx.Undo, "Cooling", snapshot.Cooling, 0.0f, 1.0f, 0.0f,
                       "Active cooling strength (solidifies basalt crust, cools steel).", [](Comp& c, float v) { c.Cooling = v; });
        AddFloatSlider(body, target, ctx.Undo, "Oxygen", snapshot.Oxygen, 0.0f, 1.0f, 1.0f,
                       "Oxygen availability for combustion and oxide temper color.", [](Comp& c, float v) { c.Oxygen = v; });
        AddFloatSlider(body, target, ctx.Undo, "Audio Gain", snapshot.AudioGain, 0.0f, 1.0f, 0.75f,
                       "Master gain for synthesized stereo audio parameters.", [](Comp& c, float v) { c.AudioGain = v; });
        AddFloatSlider(body, target, ctx.Undo, "Distance (m)", snapshot.DistanceMeters, 0.0f, 100.0f, 2.5f,
                       "Listener distance for air absorption and attenuation.", [](Comp& c, float v) { c.DistanceMeters = v; });
        AddFloatSlider(body, target, ctx.Undo, "Stereo Pan", snapshot.Pan, -1.0f, 1.0f, 0.0f,
                       "Stereo pan position (-1 left, +1 right).", [](Comp& c, float v) { c.Pan = v; });
    }

    // Live readout summary
    if (Foldout* statusSection = AddSection(ctx.Parent, "status", "Live Readout", true))
    {
        UIElement* body = statusSection->GetContentContainer();
        auto makeReadout = [&](UIElement::WeakRef<Label>& slot) {
            auto lbl = std::make_unique<Label>();
            lbl->AddClass("inspector-readout-label");
            slot = UIElement::MakeWeakRef(lbl.get());
            body->AddChild(std::move(lbl));
        };
        makeReadout(readout->SceneLine);
        makeReadout(readout->ThermalLine);
        makeReadout(readout->AudioLine);
        readout->Refresh(snapshot);
    }
}

} // namespace GameEngine::FireyJs
