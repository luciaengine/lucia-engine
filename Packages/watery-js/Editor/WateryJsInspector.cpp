#include "WateryJsInspector.h"

#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "EditorChangeNotifications.h"
#include "InspectorRegistry.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "Types/FormatNumber.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Foldout.h"
#include "UI/Controls/IntField.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/Slider.h"
#include "UI/Controls/Toggle.h"
#include "UndoRedo/History/HistorySnapshotCommand.h"
#include "UndoRedo/UndoRedoService.h"
#include "WateryJsComponent.h"
#include "WateryJsMeshBuilder.h"
#include "WateryJsSimulation.h"
#include "WateryJsTypes.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::WateryJs
{
namespace
{

using Comp = Components::WateryWaterBody;
using History = Editor::UndoRedoService;
using Snapshot = History::SnapshotTarget::Snapshot;

bool& SectionExpandedState(std::string_view key, bool expandedByDefault)
{
    static std::map<std::string, bool, std::less<>> s_Flags;
    if (auto it = s_Flags.find(key); it != s_Flags.end())
        return it->second;
    return s_Flags.emplace(std::string(key), expandedByDefault).first->second;
}

Foldout* AddNativeSection(UIElement* parent, std::string_view key, std::string_view title, bool expandedByDefault)
{
    if (!parent)
        return nullptr;

    const std::string fullKey = "WateryWaterBody/" + std::string(key);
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
    UIElement::WeakRef<Label> Geometry;
    UIElement::WeakRef<Label> Optics;
    UIElement::WeakRef<Label> Dynamics;

    void Refresh(const Comp& comp)
    {
        Comp clean = comp;
        SanitizeWaterBodyComponent(clean);

        const WateryJsMeshOutput built = BuildWateryWaterBodyMesh(clean);
        const OpticalSample opt = EvaluateWaterOptics(
            0.85f, clean.WaterDepth, (1.0f - clean.Clarity) * 0.5f,
            Mathematics::Vector3(0.45f, 0.78f, 0.42f));

        if (auto* geo = Geometry.Get())
        {
            geo->SetText(std::to_string(built.Stats.VertexCount) + " verts | " +
                         std::to_string(built.Stats.TriangleCount) + " tris | Peak " +
                         FormatFixed(built.Stats.PeakHeight, 2) + " m");
        }
        if (auto* optics = Optics.Get())
        {
            optics->SetText("F0.85 " + FormatFixed(opt.Fresnel, 3) +
                            " | Trans R/G/B " + FormatFixed(opt.Transmission.x, 2) + "/" +
                            FormatFixed(opt.Transmission.y, 2) + "/" +
                            FormatFixed(opt.Transmission.z, 2));
        }
        if (auto* dyn = Dynamics.Get())
        {
            const auto kind = static_cast<WaterBodyKind>(clean.Kind);
            if (kind == WaterBodyKind::BreakingWave)
            {
                dyn->SetText("Turnback " + FormatFixed(built.Stats.BreakerTurnback, 2) +
                             " m | Foam " + FormatFixed(built.Stats.MeanFoam, 2));
            }
            else if (kind == WaterBodyKind::IceSheet)
            {
                dyn->SetText(std::to_string(built.Stats.IcePieceCount) + " plates | Stress " +
                             FormatFixed(built.Stats.IceStress, 2));
            }
            else
            {
                dyn->SetText("Foam " + FormatFixed(built.Stats.MeanFoam, 2) +
                             " | Temp " + FormatFixed(clean.TemperatureC, 1) + " C");
            }
        }
    }
};

struct WaterBodyEditTarget
{
    ECS::World* World = nullptr;
    std::function<ECS::World*()> GetWorld;
    ECS::EntityHandle Entity{};
    Editor::EditorChangeNotifications* Notifications = nullptr;
    std::weak_ptr<ReadoutState> Readout;

    ECS::World* ResolveWorld() const { return GetWorld ? GetWorld() : World; }

    static bool Capture(const WaterBodyEditTarget& target, Snapshot& outBytes)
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

    static bool Restore(const WaterBodyEditTarget& target, const Snapshot& bytes)
    {
        ECS::World* world = target.ResolveWorld();
        if (!world || !target.Entity.IsValid() || !world->IsValid(target.Entity) || bytes.size() != sizeof(Comp))
            return false;
        Comp restored{};
        std::memcpy(&restored, bytes.data(), sizeof(Comp));
        SanitizeWaterBodyComponent(restored);
        world->AddComponentImmediate(target.Entity, restored);
        return true;
    }

    static void Notify(const WaterBodyEditTarget& target, Editor::EditChangeKind kind)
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

    bool Write(const std::function<void(Comp&)>& mutate, bool bumpRevision) const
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
        SanitizeWaterBodyComponent(updated);
        if (updated == *existing)
            return false;
        if (bumpRevision)
            updated.Revision = existing->Revision + 1u;
        world->AddComponentImmediate(Entity, updated);
        return true;
    }
};

void ApplyDiscreteEdit(const WaterBodyEditTarget& target,
                       History* undo,
                       const std::string& label,
                       const std::function<void(Comp&)>& mutate,
                       const std::function<void()>& refreshInspector = nullptr)
{
    Snapshot before;
    if (!WaterBodyEditTarget::Capture(target, before))
        return;

    Comp afterComp{};
    std::memcpy(&afterComp, before.data(), sizeof(Comp));
    mutate(afterComp);
    SanitizeWaterBodyComponent(afterComp);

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
                                    &WaterBodyEditTarget::Capture,
                                    &WaterBodyEditTarget::Restore,
                                    &WaterBodyEditTarget::Notify),
            std::move(before),
            std::move(after)));
    }
    else
    {
        if (WaterBodyEditTarget::Restore(target, after))
            WaterBodyEditTarget::Notify(target, Editor::EditChangeKind::Commit);
    }

    if (refreshInspector)
        refreshInspector();
}

void AddFloatSlider(UIElement* body,
                    const WaterBodyEditTarget& target,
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
            if (target.Write([&setter, value](Comp& c) { setter(c, value); }, commit))
            {
                WaterBodyEditTarget::Notify(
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
                                        &WaterBodyEditTarget::Capture,
                                        &WaterBodyEditTarget::Restore,
                                        &WaterBodyEditTarget::Notify));
        }
        if (!*edit)
            return;
        if (commit)
        {
            target.Write([&setter, value](Comp& c) { setter(c, value); }, true);
            edit->Commit();
        }
        else
        {
            edit->Preview([target, setter, value] {
                target.Write([&setter, value](Comp& c) { setter(c, value); }, false);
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

void AddIntSlider(UIElement* body,
                  const WaterBodyEditTarget& target,
                  History* undo,
                  const std::string& label,
                  int current,
                  int minV,
                  int maxV,
                  int defaultV,
                  const char* tooltip,
                  std::function<void(Comp&, int)> setter)
{
    auto edit = std::make_shared<History::InteractiveEdit>();
    auto apply = [target, edit, undo, label, minV, maxV, setter](int rawValue, bool commit) {
        const int value = std::clamp(rawValue, minV, maxV);
        if (!undo)
        {
            if (target.Write([&setter, value](Comp& c) { setter(c, value); }, commit))
            {
                WaterBodyEditTarget::Notify(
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
                                        &WaterBodyEditTarget::Capture,
                                        &WaterBodyEditTarget::Restore,
                                        &WaterBodyEditTarget::Notify));
        }
        if (!*edit)
            return;
        if (commit)
        {
            target.Write([&setter, value](Comp& c) { setter(c, value); }, true);
            edit->Commit();
        }
        else
        {
            edit->Preview([target, setter, value] {
                target.Write([&setter, value](Comp& c) { setter(c, value); }, false);
            });
        }
    };

    auto row = InspectorDrag::AddSliderWithIntValueRow(body, label, current, minV, maxV, tooltip);
    if (row.Slider && row.ValueField)
    {
        row.Slider->SetOnValueChanging([field = row.ValueField, minV, maxV, apply](const float& value) {
            const int v = std::clamp(static_cast<int>(value + 0.5f), minV, maxV);
            field->SetValueWithoutNotify(v);
            apply(v, false);
        });
        row.Slider->SetOnValueChanged([slider = row.Slider, field = row.ValueField, minV, maxV, apply](const float& value) {
            const int v = std::clamp(static_cast<int>(value + 0.5f), minV, maxV);
            slider->SetValueWithoutNotify(static_cast<float>(v));
            field->SetValueWithoutNotify(v);
            apply(v, true);
        });
        row.Slider->SetOnCancel([edit]() {
            if (*edit)
                edit->Cancel();
        });
        row.ValueField->SetOnValueChanged([slider = row.Slider, field = row.ValueField, minV, maxV, apply](const int& value) {
            const int v = std::clamp(value, minV, maxV);
            slider->SetValueWithoutNotify(static_cast<float>(v));
            field->SetValueWithoutNotify(v);
            apply(v, true);
        });
        InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, static_cast<float>(defaultV));
    }
}

void AddToggle(UIElement* body,
               const WaterBodyEditTarget& target,
               History* undo,
               const std::string& label,
               bool initial,
               const char* tooltip,
               std::function<void(Comp&, bool)> setter)
{
    UIElement* row = InspectorUI::AddRow(body);
    Label* lbl = InspectorUI::AddLabel(row, label);
    if (tooltip)
        lbl->SetTooltip(tooltip);
    UIElement* cell = InspectorUI::AddFieldContainer(row);
    auto toggle = std::make_unique<Toggle>();
    toggle->SetChecked(initial);
    toggle->SetOnValueChanged([target, undo, label, setter](const bool& v) {
        ApplyDiscreteEdit(target, undo, "Toggle " + label, [setter, v](Comp& c) { setter(c, v); });
    });
    cell->AddChild(std::move(toggle));
}

UIElement::WeakRef<Label> AddReadoutRow(UIElement* body, const char* label)
{
    UIElement* row = InspectorUI::AddRow(body);
    InspectorUI::AddLabel(row, label);
    UIElement* cell = InspectorUI::AddFieldContainer(row);
    auto value = std::make_unique<Label>();
    value->AddClass("inspector-readout-label");
    UIElement::WeakRef<Label> ref = UIElement::MakeWeakRef(value.get());
    cell->AddChild(std::move(value));
    return ref;
}

} // namespace

void BuildWateryJsInspector(const InspectorContext& ctx)
{
    ECS::World* world = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
    if (!ctx.Parent || !world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
        return;

    const auto* compPtr = world->GetComponent<Comp>(ctx.Entity);
    if (!compPtr)
        return;
    const Comp comp = *compPtr;
    const Comp defaults{};

    auto readout = std::make_shared<ReadoutState>();
    const WaterBodyEditTarget target{ctx.World, ctx.GetWorld, ctx.Entity, ctx.ChangeNotifications, readout};

    // Water Body Type & Preset
    if (Foldout* section = AddNativeSection(ctx.Parent, "body", "Water Body", true))
    {
        UIElement* body = section->GetContentContainer();
        const std::vector<Dropdown::Option> kindOptions = {
            {"0", std::string(WaterBodyKindLabel(WaterBodyKind::Lake))},
            {"1", std::string(WaterBodyKindLabel(WaterBodyKind::River))},
            {"2", std::string(WaterBodyKindLabel(WaterBodyKind::BreakingWave))},
            {"3", std::string(WaterBodyKindLabel(WaterBodyKind::IceSheet))},
        };
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body,
                "Body Kind",
                kindOptions,
                static_cast<int>(comp.Kind),
                "Switch between lake/pond waves, river course ribbon, overturned breaking wave, or fractured ice sheet."))
        {
            dd->SetOnValueChanged([target, undo = ctx.Undo, refresh = ctx.RequestInspectorRefresh](const std::string& value) {
                ApplyDiscreteEdit(target, undo, "Change Water Body Kind", [value](Comp& c) {
                    if (value == "0") c.Kind = static_cast<std::uint8_t>(WaterBodyKind::Lake);
                    else if (value == "1") c.Kind = static_cast<std::uint8_t>(WaterBodyKind::River);
                    else if (value == "2") c.Kind = static_cast<std::uint8_t>(WaterBodyKind::BreakingWave);
                    else if (value == "3") c.Kind = static_cast<std::uint8_t>(WaterBodyKind::IceSheet);
                }, refresh);
            });
        }

        std::vector<Dropdown::Option> presetOptions;
        presetOptions.reserve(kWaterPresets.size());
        for (std::size_t i = 0u; i < kWaterPresets.size(); ++i)
            presetOptions.push_back({std::to_string(i), kWaterPresets[i].Label});
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body,
                "Appearance Preset",
                presetOptions,
                static_cast<int>(comp.Preset),
                "Apply physically tuned optical color, clarity, foam, caustics, and depth values."))
        {
            dd->SetOnValueChanged([target, undo = ctx.Undo, refresh = ctx.RequestInspectorRefresh](const std::string& value) {
                ApplyDiscreteEdit(target, undo, "Apply Water Preset", [value](Comp& c) {
                    const int idx = std::clamp(std::stoi(value), 0, static_cast<int>(WaterPreset::Count) - 1);
                    ApplyPresetToComponent(c, static_cast<WaterPreset>(idx));
                }, refresh);
            });
        }

        auto seedField = std::make_unique<IntField>();
        seedField->SetValueWithoutNotify(static_cast<int>(comp.Seed));
        seedField->SetOnValueChanged([target, undo = ctx.Undo](const int& v) {
            ApplyDiscreteEdit(target, undo, "Edit Water Seed", [v](Comp& c) {
                c.Seed = static_cast<std::uint32_t>(std::max(0, v));
            });
        });
        InspectorUI::AddFieldRow(body, "Seed", std::move(seedField),
                                 "Deterministic seed for pond outline, meander phase, wave obliquity, and ice cracks.");

        AddToggle(body, target, ctx.Undo, "Casts Shadows", comp.CastsShadows,
                  "Allow procedural water/ice geometry to cast shadows.",
                  [](Comp& c, bool v) { c.CastsShadows = v; });
    }

    // Surface & Waves
    if (Foldout* section = AddNativeSection(ctx.Parent, "waves", "Surface & Waves", true))
    {
        UIElement* body = section->GetContentContainer();
        AddFloatSlider(body, target, ctx.Undo, "Width (m)", comp.Width, 4.0f, 160.0f, defaults.Width,
                       "Horizontal span of the water body.", [](Comp& c, float v) { c.Width = v; });
        AddFloatSlider(body, target, ctx.Undo, "Depth (m)", comp.Depth, 4.0f, 160.0f, defaults.Depth,
                       "Length span of the lake or pond.", [](Comp& c, float v) { c.Depth = v; });
        AddIntSlider(body, target, ctx.Undo, "Segments", comp.Segments, 8, 96, defaults.Segments,
                     "Mesh subdivision density.", [](Comp& c, int v) { c.Segments = v; });
        AddFloatSlider(body, target, ctx.Undo, "Wind Speed", comp.WindSpeed, 0.0f, 16.0f, defaults.WindSpeed,
                       "Drives Gerstner wave steepness and surface roughness.", [](Comp& c, float v) { c.WindSpeed = v; });
        AddFloatSlider(body, target, ctx.Undo, "Wind Angle (deg)", comp.WindAngleDegrees, -180.0f, 180.0f, defaults.WindAngleDegrees,
                       "Primary wave propagation heading.", [](Comp& c, float v) { c.WindAngleDegrees = v; });
        AddFloatSlider(body, target, ctx.Undo, "Flow Speed", comp.FlowSpeed, 0.0f, 6.0f, defaults.FlowSpeed,
                       "Advects wave phase and rapids riffles downstream.", [](Comp& c, float v) { c.FlowSpeed = v; });
        AddFloatSlider(body, target, ctx.Undo, "Time Phase", comp.TimePhase, 0.0f, 60.0f, defaults.TimePhase,
                       "Scrub procedural wave and rapids animation phase.", [](Comp& c, float v) { c.TimePhase = v; });
        AddFloatSlider(body, target, ctx.Undo, "Temperature (C)", comp.TemperatureC, -20.0f, 35.0f, defaults.TemperatureC,
                       "Below 0 C damps waves and blends surface frost/ice.", [](Comp& c, float v) { c.TemperatureC = v; });
        if (static_cast<WaterBodyKind>(comp.Kind) == WaterBodyKind::Lake)
        {
            AddToggle(body, target, ctx.Undo, "Organic Pond Outline", comp.UsePondOutline,
                      "Switch from rectangular grid to a radial-ring organic pond mesh.",
                      [](Comp& c, bool v) { c.UsePondOutline = v; });
        }
    }

    // Optics
    if (Foldout* section = AddNativeSection(ctx.Parent, "optics", "Optics & Foam", false))
    {
        UIElement* body = section->GetContentContainer();
        AddFloatSlider(body, target, ctx.Undo, "Water Depth (m)", comp.WaterDepth, 0.2f, 20.0f, defaults.WaterDepth,
                       "Mean column depth for absorption and shoaling.", [](Comp& c, float v) { c.WaterDepth = v; });
        AddFloatSlider(body, target, ctx.Undo, "Clarity", comp.Clarity, 0.05f, 1.0f, defaults.Clarity,
                       "Controls shallow-to-deep extinction and caustic visibility.", [](Comp& c, float v) { c.Clarity = v; });
        AddFloatSlider(body, target, ctx.Undo, "Foam Strength", comp.FoamStrength, 0.0f, 2.0f, defaults.FoamStrength,
                       "Scales crest, shore, and breaker whitewater.", [](Comp& c, float v) { c.FoamStrength = v; });
        AddFloatSlider(body, target, ctx.Undo, "Caustics Strength", comp.CausticsStrength, 0.0f, 2.0f, defaults.CausticsStrength,
                       "Refracted caustic irradiance gain.", [](Comp& c, float v) { c.CausticsStrength = v; });
        AddFloatSlider(body, target, ctx.Undo, "Shore Fade", comp.ShoreFade, 0.05f, 2.0f, defaults.ShoreFade,
                       "Depth band for shoreline transition.", [](Comp& c, float v) { c.ShoreFade = v; });
        AddFloatSlider(body, target, ctx.Undo, "IOR", comp.Ior, 1.25f, 1.45f, defaults.Ior,
                       "Dielectric index of refraction (1.333 fresh water).", [](Comp& c, float v) { c.Ior = v; });
    }

    const auto kind = static_cast<WaterBodyKind>(comp.Kind);
    if (kind == WaterBodyKind::River)
    {
        if (Foldout* section = AddNativeSection(ctx.Parent, "river", "River Course", true))
        {
            UIElement* body = section->GetContentContainer();
            AddFloatSlider(body, target, ctx.Undo, "Length (m)", comp.RiverLength, 8.0f, 160.0f, defaults.RiverLength,
                           "Total downstream centerline span.", [](Comp& c, float v) { c.RiverLength = v; });
            AddFloatSlider(body, target, ctx.Undo, "Width (m)", comp.RiverWidth, 1.5f, 28.0f, defaults.RiverWidth,
                           "Mean channel width.", [](Comp& c, float v) { c.RiverWidth = v; });
            AddFloatSlider(body, target, ctx.Undo, "Slope", comp.RiverSlope, 0.0f, 0.25f, defaults.RiverSlope,
                           "Downstream elevation drop per meter.", [](Comp& c, float v) { c.RiverSlope = v; });
            AddFloatSlider(body, target, ctx.Undo, "Meander", comp.RiverMeander, 0.0f, 16.0f, defaults.RiverMeander,
                           "Lateral bend amplitude.", [](Comp& c, float v) { c.RiverMeander = v; });
            AddFloatSlider(body, target, ctx.Undo, "Rapids Calm", comp.RapidsCalm, 0.0f, 1.0f, defaults.RapidsCalm,
                           "Trades fine chop for broader tongues.", [](Comp& c, float v) { c.RapidsCalm = v; });
        }
    }
    else if (kind == WaterBodyKind::BreakingWave)
    {
        if (Foldout* section = AddNativeSection(ctx.Parent, "breaker", "Breaking Wave", true))
        {
            UIElement* body = section->GetContentContainer();
            AddFloatSlider(body, target, ctx.Undo, "Wave Height (m)", comp.WaveHeight, 0.3f, 6.0f, defaults.WaveHeight,
                           "Crest height above mean water level.", [](Comp& c, float v) { c.WaveHeight = v; });
            AddFloatSlider(body, target, ctx.Undo, "Wave Length (m)", comp.WaveLength, 4.0f, 36.0f, defaults.WaveLength,
                           "Horizontal span across the curling face.", [](Comp& c, float v) { c.WaveLength = v; });
            AddFloatSlider(body, target, ctx.Undo, "Break Phase", comp.WavePhase, 0.0f, 1.0f, defaults.WavePhase,
                           "0 = incoming swell, 1 = overturned plunging lip.", [](Comp& c, float v) { c.WavePhase = v; });
            AddFloatSlider(body, target, ctx.Undo, "Beach Slope", comp.BeachSlope, 0.02f, 0.45f, defaults.BeachSlope,
                           "Run-up ramp gradient toward shore.", [](Comp& c, float v) { c.BeachSlope = v; });
        }
    }
    else if (kind == WaterBodyKind::IceSheet)
    {
        if (Foldout* section = AddNativeSection(ctx.Parent, "ice", "Ice Fracture", true))
        {
            UIElement* body = section->GetContentContainer();
            AddFloatSlider(body, target, ctx.Undo, "Thickness (m)", comp.IceThickness, 0.008f, 0.12f, defaults.IceThickness,
                           "Plate thickness controlling bending resistance.", [](Comp& c, float v) { c.IceThickness = v; });
            AddFloatSlider(body, target, ctx.Undo, "Load Force", comp.IceForce, 0.0f, 3.0f, defaults.IceForce,
                           "Normalized vertical edge load driving cracks.", [](Comp& c, float v) { c.IceForce = v; });
            AddFloatSlider(body, target, ctx.Undo, "Fracture Age (s)", comp.IceAge, 0.0f, 8.0f, defaults.IceAge,
                           "Scrub the edge loading, split, and plate release timeline.", [](Comp& c, float v) { c.IceAge = v; });
            AddFloatSlider(body, target, ctx.Undo, "Scale (m)", comp.IceScale, 1.0f, 16.0f, defaults.IceScale,
                           "World scale of the fractured ice sheet.", [](Comp& c, float v) { c.IceScale = v; });
        }
    }

    // Live Readouts
    if (Foldout* section = AddNativeSection(ctx.Parent, "diagnostics", "Readouts", true))
    {
        UIElement* body = section->GetContentContainer();
        readout->Geometry = AddReadoutRow(body, "Geometry");
        readout->Optics = AddReadoutRow(body, "Optics");
        readout->Dynamics = AddReadoutRow(body, "State");
        readout->Refresh(comp);
    }
}

} // namespace GameEngine::WateryJs
