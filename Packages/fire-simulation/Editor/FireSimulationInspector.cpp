#include "FireSimulationInspector.h"

#include "FireSimulationComponent.h"
#include "FireSpreadGrid.h"
#include "VolumetricFireParams.h"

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
#include "UI/Controls/Label.h"
#include "UndoRedo/UndoRedoService.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::FireSimulationEditor
{
namespace
{

using Comp = Components::FireSimulation;
using History = Editor::UndoRedoService;
using Snapshot = History::SnapshotTarget::Snapshot;

bool& SectionExpandedState(std::string_view key, bool expandedByDefault)
{
    static std::map<std::string, bool, std::less<>> s_Flags;
    if (auto it = s_Flags.find(key); it != s_Flags.end())
        return it->second;
    return s_Flags.emplace(std::string(key), expandedByDefault).first->second;
}

Foldout* AddNativeSection(UIElement* parent, std::string_view key, std::string_view title,
                          bool expandedByDefault)
{
    if (!parent)
        return nullptr;

    const std::string fullKey = "FireSimulation/" + std::string(key);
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

ECS::World* ResolveWorld(const InspectorContext& ctx)
{
    return ctx.GetWorld ? ctx.GetWorld() : ctx.World;
}

void ApplyPresetValues(Comp& c, Components::FireSimulationPreset preset)
{
    c.Preset = preset;
    c.GridWidth = 48u;
    c.GridHeight = 48u;
    c.HeatCoolingRate = 0.35f;
    c.IgnitionTemperature = 0.55f;
    c.BurnHeatRelease = 2.8f;
    c.MoistureEvaporationRate = 0.28f;
    c.SmokeEmissionRate = 1.6f;
    c.SmokeDissipationRate = 0.25f;
    c.EmberHeatImpulse = 0.95f;
    c.NoiseScale = 2.6f;
    c.WarpStrength = 0.55f;
    c.RiseSpeed = 1.9f;
    c.DensityScale = 2.4f;
    c.AbsorptionCoeff = 1.15f;
    c.MinKelvin = 900.0f;
    c.MaxKelvin = 3800.0f;
    c.CoreTaperPower = 1.65f;
    c.RaySteps = 32u;
    c.FlameIntensity = 1.0f;

    switch (preset)
    {
    case Components::FireSimulationPreset::Campfire:
        c.WindX = 0.8f;
        c.WindZ = 0.0f;
        c.HeatDiffusionRate = 1.6f;
        c.WindHeatBias = 1.4f;
        c.BurnRate = 0.16f;
        c.MoistureCoolingFactor = 2.2f;
        c.ExtinguishMoistureThreshold = 0.65f;
        c.EmberSpawnChance = 0.015f;
        c.HalfExtentX = 0.55f;
        c.FlameHalfHeight = 1.3f;
        c.HalfExtentZ = 0.55f;
        c.WindShearX = 0.12f;
        c.WindShearZ = 0.0f;
        c.EmissionIntensity = 3.2f;
        break;
    case Components::FireSimulationPreset::BrushFire:
        c.WindX = 2.2f;
        c.WindZ = 0.4f;
        c.HeatDiffusionRate = 2.1f;
        c.WindHeatBias = 2.6f;
        c.BurnRate = 0.24f;
        c.MoistureCoolingFactor = 2.2f;
        c.ExtinguishMoistureThreshold = 0.65f;
        c.EmberSpawnChance = 0.035f;
        c.HalfExtentX = 0.75f;
        c.FlameHalfHeight = 1.55f;
        c.HalfExtentZ = 0.75f;
        c.WindShearX = 0.32f;
        c.WindShearZ = 0.08f;
        c.EmissionIntensity = 3.8f;
        break;
    case Components::FireSimulationPreset::WindDrivenSpread:
        c.WindX = 5.0f;
        c.WindZ = 0.8f;
        c.HeatDiffusionRate = 2.2f;
        c.WindHeatBias = 4.5f;
        c.BurnRate = 0.30f;
        c.MoistureCoolingFactor = 2.2f;
        c.ExtinguishMoistureThreshold = 0.65f;
        c.EmberSpawnChance = 0.08f;
        c.HalfExtentX = 0.8f;
        c.FlameHalfHeight = 1.75f;
        c.HalfExtentZ = 0.8f;
        c.WindShearX = 0.65f;
        c.WindShearZ = 0.14f;
        c.DensityScale = 2.8f;
        c.EmissionIntensity = 4.4f;
        break;
    case Components::FireSimulationPreset::DampContainment:
        c.WindX = 1.0f;
        c.WindZ = 0.0f;
        c.HeatDiffusionRate = 1.4f;
        c.WindHeatBias = 2.4f;
        c.BurnRate = 0.22f;
        c.MoistureCoolingFactor = 3.4f;
        c.ExtinguishMoistureThreshold = 0.45f;
        c.EmberSpawnChance = 0.005f;
        c.HalfExtentX = 0.45f;
        c.FlameHalfHeight = 0.95f;
        c.HalfExtentZ = 0.45f;
        c.WindShearX = 0.08f;
        c.WindShearZ = 0.0f;
        c.EmissionIntensity = 2.1f;
        break;
    }
}

FireSimulation::FireSpreadConfig ToSpreadConfig(const Comp& c)
{
    FireSimulation::FireSpreadConfig cfg{};
    cfg.Width = std::clamp(c.GridWidth, 8u, 256u);
    cfg.Height = std::clamp(c.GridHeight, 8u, 256u);
    cfg.CellSize = c.CellSize;
    cfg.Seed = c.Seed;
    cfg.WindVelocity = Mathematics::Vector2(c.WindX, c.WindZ);
    cfg.HeatDiffusionRate = c.HeatDiffusionRate;
    cfg.WindHeatBias = c.WindHeatBias;
    cfg.HeatCoolingRate = c.HeatCoolingRate;
    cfg.IgnitionTemperature = c.IgnitionTemperature;
    cfg.BurnRate = c.BurnRate;
    cfg.BurnHeatRelease = c.BurnHeatRelease;
    cfg.MoistureCoolingFactor = c.MoistureCoolingFactor;
    cfg.MoistureEvaporationRate = c.MoistureEvaporationRate;
    cfg.ExtinguishMoistureThreshold = c.ExtinguishMoistureThreshold;
    cfg.SmokeEmissionRate = c.SmokeEmissionRate;
    cfg.SmokeDissipationRate = c.SmokeDissipationRate;
    cfg.EmberSpawnChance = c.EmberSpawnChance;
    cfg.EmberHeatImpulse = c.EmberHeatImpulse;
    return cfg;
}

FireSimulation::VolumetricFireParams ToVolumetricParams(const Comp& c)
{
    FireSimulation::VolumetricFireParams params{};
    params.BoxHalfExtents = Mathematics::Vector3(c.HalfExtentX, c.FlameHalfHeight, c.HalfExtentZ);
    params.WindShear = Mathematics::Vector2(c.WindShearX, c.WindShearZ);
    params.NoiseScale = c.NoiseScale;
    params.WarpStrength = c.WarpStrength;
    params.RiseSpeed = c.RiseSpeed;
    params.DensityScale = c.DensityScale;
    params.AbsorptionCoeff = c.AbsorptionCoeff;
    params.EmissionIntensity = c.EmissionIntensity;
    params.MinKelvin = c.MinKelvin;
    params.MaxKelvin = c.MaxKelvin;
    params.CoreTaperPower = c.CoreTaperPower;
    params.RaySteps = std::clamp(c.RaySteps, 4u, 128u);
    params.FlameIntensity = c.FlameIntensity;
    return params;
}

struct PreviewReadout
{
    FireSimulation::FireSpreadStats Stats{};
    FireSimulation::VolumetricFireSample Sample{};
};

PreviewReadout ComputePreview(const Comp& c)
{
    FireSimulation::FireSpreadConfig cfg = ToSpreadConfig(c);
    cfg.Width = std::min(cfg.Width, 24u);
    cfg.Height = std::min(cfg.Height, 24u);

    FireSimulation::FireSpreadGrid grid(cfg);
    grid.FillDefaultFuelBed();
    grid.IgniteRadius(static_cast<float>(cfg.Width) * 0.5f,
                      static_cast<float>(cfg.Height) * 0.5f, 2.5f, 1.6f);
    for (int i = 0; i < 12; ++i)
        grid.StepFixed();

    PreviewReadout out{};
    out.Stats = grid.ComputeStats();
    const Mathematics::Vector3 rayOrigin(0.0f, 0.0f, -3.5f);
    const Mathematics::Vector3 rayDir(0.0f, 0.0f, 1.0f);
    out.Sample = FireSimulation::IntegrateVolumetricFireRay(rayOrigin, rayDir, ToVolumetricParams(c));
    return out;
}

struct ComponentEditTarget
{
    ECS::World* World = nullptr;
    ECS::EntityHandle Entity{};
    Editor::EditorChangeNotifications* Notifications = nullptr;
    std::function<void()> OnAfterChange;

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
        if (target.OnAfterChange)
            target.OnAfterChange();
    }
};

void ApplyImmediateChange(const InspectorContext& ctx,
                          const std::string& label,
                          const std::function<void(Comp&)>& mutate,
                          const std::function<void()>& refreshReadout)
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
        if (refreshReadout)
            refreshReadout();
        return;
    }

    ComponentEditTarget target{world, ctx.Entity, ctx.ChangeNotifications, refreshReadout};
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

void AddFloatSlider(UIElement* parent,
                    const InspectorContext& ctx,
                    const std::string& label,
                    float initial,
                    float minValue,
                    float maxValue,
                    float defaultValue,
                    const char* tooltip,
                    const char* unit,
                    std::function<void(Comp&, float)> setter,
                    std::function<void()> refreshReadout)
{
    auto edit = std::make_shared<History::InteractiveEdit>();
    auto apply = [ctx, edit, label, setter, refreshReadout](float value, bool commit) {
        ECS::World* world = ResolveWorld(ctx);
        if (!world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
            return;
        if (!world->HasComponent<Comp>(ctx.Entity))
            return;

        auto writeValue = [world, entity = ctx.Entity, setter, value]() {
            if (const Comp* current = world->GetComponent<Comp>(entity))
            {
                Comp next = *current;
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
            if (refreshReadout)
                refreshReadout();
            return;
        }

        ComponentEditTarget target{world, ctx.Entity, ctx.ChangeNotifications, refreshReadout};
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
            ComponentEditTarget::Notify(target,
                                        commit ? Editor::EditChangeKind::Commit : Editor::EditChangeKind::Preview);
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
        tooltip, unit);
    InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, defaultValue);
}

} // namespace

void BuildFireSimulationInspector(const InspectorContext& ctx)
{
    ECS::World* world = ResolveWorld(ctx);
    if (!ctx.Parent || !world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
        return;
    const Comp* compPtr = world->GetComponent<Comp>(ctx.Entity);
    if (!compPtr)
        return;
    const Comp comp = *compPtr;

    struct ReadoutLabels
    {
        Label* Cells = nullptr;
        Label* FuelSmoke = nullptr;
        Label* Embers = nullptr;
        Label* Radiance = nullptr;
    };
    auto labels = std::make_shared<ReadoutLabels>();

    auto refreshReadout = [ctx, labels]() {
        ECS::World* w = ResolveWorld(ctx);
        if (!w || !ctx.Entity.IsValid() || !w->IsValid(ctx.Entity))
            return;
        const Comp* current = w->GetComponent<Comp>(ctx.Entity);
        if (!current)
            return;
        const PreviewReadout p = ComputePreview(*current);
        if (labels->Cells)
        {
            labels->Cells->SetText(std::to_string(p.Stats.BurningCellCount) + " burning / " +
                                   std::to_string(p.Stats.BurnedOutCellCount) + " burned");
        }
        if (labels->FuelSmoke)
        {
            labels->FuelSmoke->SetText("Fuel " + FormatFixed(p.Stats.TotalFuel, 1) +
                                       " | Smoke " + FormatFixed(p.Stats.TotalSmoke, 1));
        }
        if (labels->Embers)
            labels->Embers->SetText(std::to_string(p.Stats.TotalEmberHops) + " hops (12 ticks)");
        if (labels->Radiance)
        {
            labels->Radiance->SetText(
                "(" + FormatFixed(p.Sample.Color.r, 2) + ", " +
                FormatFixed(p.Sample.Color.g, 2) + ", " +
                FormatFixed(p.Sample.Color.b, 2) + ") a=" +
                FormatFixed(p.Sample.Color.a, 2) + " | " +
                std::to_string(static_cast<int>(std::lround(p.Sample.PeakTemperatureKelvin))) + " K");
        }
    };

    InspectorDrag::AddToggleRow(
        ctx.Parent, "Enabled", comp.Enabled,
        [ctx, refreshReadout](bool v) {
            ApplyImmediateChange(ctx, "Toggle Fire Simulation",
                                 [v](Comp& c) { c.Enabled = v; }, refreshReadout);
        },
        "Enable or disable fire simulation on this entity.");

    const std::vector<Dropdown::Option> presetOptions = {
        {"0", "Campfire"},
        {"1", "Brush Fire"},
        {"2", "Wind-Driven Spread"},
        {"3", "Damp Containment"},
    };
    if (Dropdown* dd = InspectorUI::AddDropdownRow(
            ctx.Parent, "Preset", presetOptions, static_cast<int>(comp.Preset),
            "Apply a preset for cellular spread and volumetric flame parameters."))
    {
        dd->SetOnValueChanged([ctx, refreshReadout](const std::string& val) {
            int idx = 0;
            if (val == "1") idx = 1;
            else if (val == "2") idx = 2;
            else if (val == "3") idx = 3;
            const auto preset = static_cast<Components::FireSimulationPreset>(idx);
            ApplyImmediateChange(ctx, "Apply Fire Preset",
                                 [preset](Comp& c) { ApplyPresetValues(c, preset); }, refreshReadout);
            if (ctx.RequestInspectorRefresh)
                ctx.RequestInspectorRefresh();
        });
    }

    // Wind & Fire Spread
    if (Foldout* sec = AddNativeSection(ctx.Parent, "spread", "Wind & Fire Spread", true))
    {
        UIElement* body = sec->GetContentContainer();
        AddFloatSlider(body, ctx, "Wind X", comp.WindX, -10.0f, 10.0f, 0.8f,
                       "Wind velocity along grid X axis.", "m/s",
                       [](Comp& c, float v) { c.WindX = v; }, refreshReadout);
        AddFloatSlider(body, ctx, "Wind Z", comp.WindZ, -10.0f, 10.0f, 0.0f,
                       "Wind velocity along grid Z axis.", "m/s",
                       [](Comp& c, float v) { c.WindZ = v; }, refreshReadout);
        AddFloatSlider(body, ctx, "Heat Diffusion", comp.HeatDiffusionRate, 0.0f, 8.0f, 1.6f,
                       "Isotropic heat conduction rate to neighboring cells.", nullptr,
                       [](Comp& c, float v) { c.HeatDiffusionRate = v; }, refreshReadout);
        AddFloatSlider(body, ctx, "Wind Heat Bias", comp.WindHeatBias, 0.0f, 10.0f, 1.4f,
                       "Directional convective heat transport aligned with wind.", nullptr,
                       [](Comp& c, float v) { c.WindHeatBias = v; }, refreshReadout);
        AddFloatSlider(body, ctx, "Ignition Temp", comp.IgnitionTemperature, 0.1f, 1.8f, 0.55f,
                       "Normalized temperature threshold required to ignite dry fuel.", nullptr,
                       [](Comp& c, float v) { c.IgnitionTemperature = v; }, refreshReadout);
        AddFloatSlider(body, ctx, "Burn Rate", comp.BurnRate, 0.02f, 1.0f, 0.16f,
                       "Fuel consumed per second while a cell is burning.", nullptr,
                       [](Comp& c, float v) { c.BurnRate = v; }, refreshReadout);
    }

    // Moisture, Smoke & Embers
    if (Foldout* sec = AddNativeSection(ctx.Parent, "moisture", "Moisture, Smoke & Embers", true))
    {
        UIElement* body = sec->GetContentContainer();
        AddFloatSlider(body, ctx, "Moisture Cooling", comp.MoistureCoolingFactor, 0.0f, 8.0f, 2.2f,
                       "Latent-heat cooling multiplier applied by wet cells.", nullptr,
                       [](Comp& c, float v) { c.MoistureCoolingFactor = v; }, refreshReadout);
        AddFloatSlider(body, ctx, "Extinguish Level", comp.ExtinguishMoistureThreshold, 0.1f, 1.0f, 0.65f,
                       "Moisture threshold that quenches active flames.", nullptr,
                       [](Comp& c, float v) { c.ExtinguishMoistureThreshold = v; }, refreshReadout);
        AddFloatSlider(body, ctx, "Smoke Dissipation", comp.SmokeDissipationRate, 0.0f, 2.0f, 0.25f,
                       "Exponential decay rate for advected smoke density.", nullptr,
                       [](Comp& c, float v) { c.SmokeDissipationRate = v; }, refreshReadout);
        AddFloatSlider(body, ctx, "Ember Chance", comp.EmberSpawnChance, 0.0f, 0.5f, 0.015f,
                       "Probability per burning cell per second to spawn a deterministic ember hop.", nullptr,
                       [](Comp& c, float v) { c.EmberSpawnChance = v; }, refreshReadout);
    }

    // Volumetric Flame
    if (Foldout* sec = AddNativeSection(ctx.Parent, "volumetric", "Volumetric Flame", true))
    {
        UIElement* body = sec->GetContentContainer();
        AddFloatSlider(body, ctx, "Flame Height", comp.FlameHalfHeight, 0.3f, 4.0f, 1.3f,
                       "Half-height of the sheared volumetric flame bounding box.", "m",
                       [](Comp& c, float v) { c.FlameHalfHeight = v; }, refreshReadout);
        AddFloatSlider(body, ctx, "Noise Scale", comp.NoiseScale, 0.5f, 8.0f, 2.6f,
                       "Spatial frequency of the 3D FBM domain-warped flame noise.", nullptr,
                       [](Comp& c, float v) { c.NoiseScale = v; }, refreshReadout);
        AddFloatSlider(body, ctx, "Warp Strength", comp.WarpStrength, 0.0f, 2.0f, 0.55f,
                       "Turbulence displacement magnitude applied as flames rise.", nullptr,
                       [](Comp& c, float v) { c.WarpStrength = v; }, refreshReadout);
        AddFloatSlider(body, ctx, "Rise Speed", comp.RiseSpeed, 0.0f, 6.0f, 1.9f,
                       "Vertical advection speed of procedural flame noise.", "m/s",
                       [](Comp& c, float v) { c.RiseSpeed = v; }, refreshReadout);
        AddFloatSlider(body, ctx, "Density", comp.DensityScale, 0.2f, 8.0f, 2.4f,
                       "Optical density scale of the volumetric flame plume.", nullptr,
                       [](Comp& c, float v) { c.DensityScale = v; }, refreshReadout);
        AddFloatSlider(body, ctx, "Absorption", comp.AbsorptionCoeff, 0.0f, 5.0f, 1.15f,
                       "Beer-Lambert absorption coefficient for self-occlusion.", nullptr,
                       [](Comp& c, float v) { c.AbsorptionCoeff = v; }, refreshReadout);
        AddFloatSlider(body, ctx, "Emission", comp.EmissionIntensity, 0.1f, 10.0f, 3.2f,
                       "Blackbody emission intensity multiplier.", nullptr,
                       [](Comp& c, float v) { c.EmissionIntensity = v; }, refreshReadout);
    }

    // Read-only solver preview
    if (Foldout* sec = AddNativeSection(ctx.Parent, "preview", "Simulation Preview", true))
    {
        UIElement* body = sec->GetContentContainer();
        labels->Cells = InspectorUI::AddReadoutRow(body, "Grid Cells", nullptr, "-", nullptr);
        labels->FuelSmoke = InspectorUI::AddReadoutRow(body, "Fuel / Smoke", nullptr, "-", nullptr);
        labels->Embers = InspectorUI::AddReadoutRow(body, "Ember Hops", nullptr, "-", nullptr);
        labels->Radiance = InspectorUI::AddReadoutRow(body, "Flame Ray", nullptr, "-", nullptr);
        refreshReadout();
    }

    InspectorUI::AddActionButton(
        ctx.Parent, "fire-simulation-reset-row", "Reset Defaults",
        [ctx, refreshReadout] {
            ApplyImmediateChange(ctx, "Reset Fire Simulation Defaults",
                                 [](Comp& c) { c = Comp{}; }, refreshReadout);
            if (ctx.RequestInspectorRefresh)
                ctx.RequestInspectorRefresh();
        },
        "Restore default fire spread and volumetric flame parameters.");
}

} // namespace GameEngine::FireSimulationEditor
