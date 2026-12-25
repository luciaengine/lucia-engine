#include "FireSimulationPanel.h"

#include "Inspectors/InspectorDragHelpers.h"
#include "Types/StringId.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/FloatField.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/ScrollView.h"
#include "UI/Controls/Slider.h"
#include "UI/InspectorSection.h"
#include "UI/UIElement.h"
#include "UI/UIEvents.h"
#include "UndoRedo/UndoRedoService.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iomanip>
#include <memory>
#include <sstream>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace GameEngine::FireSimulationEditor
{
namespace
{

struct PresetDefinition
{
    const char* Id;
    const char* Label;
    FireSimulation::FireSpreadConfig Spread;
    FireSimulation::VolumetricFireParams Volumetric;
};

std::array<PresetDefinition, 4> MakePresets()
{
    PresetDefinition campfire{};
    campfire.Id = "campfire";
    campfire.Label = "Campfire";
    campfire.Spread.Width = 48u;
    campfire.Spread.Height = 48u;
    campfire.Spread.WindVelocity = Mathematics::Vector2(0.8f, 0.0f);
    campfire.Spread.HeatDiffusionRate = 1.6f;
    campfire.Spread.WindHeatBias = 1.4f;
    campfire.Spread.BurnRate = 0.16f;
    campfire.Spread.EmberSpawnChance = 0.015f;
    campfire.Volumetric.BoxHalfExtents = Mathematics::Vector3(0.55f, 1.3f, 0.55f);
    campfire.Volumetric.WindShear = Mathematics::Vector2(0.12f, 0.0f);
    campfire.Volumetric.EmissionIntensity = 3.2f;

    PresetDefinition brushFire{};
    brushFire.Id = "brush_fire";
    brushFire.Label = "Brush Fire";
    brushFire.Spread.Width = 48u;
    brushFire.Spread.Height = 48u;
    brushFire.Spread.WindVelocity = Mathematics::Vector2(2.2f, 0.4f);
    brushFire.Spread.HeatDiffusionRate = 2.1f;
    brushFire.Spread.WindHeatBias = 2.6f;
    brushFire.Spread.BurnRate = 0.24f;
    brushFire.Spread.EmberSpawnChance = 0.035f;
    brushFire.Volumetric.BoxHalfExtents = Mathematics::Vector3(0.75f, 1.55f, 0.75f);
    brushFire.Volumetric.WindShear = Mathematics::Vector2(0.32f, 0.08f);
    brushFire.Volumetric.EmissionIntensity = 3.8f;

    PresetDefinition windStorm{};
    windStorm.Id = "wind_driven";
    windStorm.Label = "Wind-Driven Spread";
    windStorm.Spread.Width = 48u;
    windStorm.Spread.Height = 48u;
    windStorm.Spread.WindVelocity = Mathematics::Vector2(5.0f, 0.8f);
    windStorm.Spread.HeatDiffusionRate = 2.2f;
    windStorm.Spread.WindHeatBias = 4.5f;
    windStorm.Spread.BurnRate = 0.30f;
    windStorm.Spread.EmberSpawnChance = 0.08f;
    windStorm.Volumetric.BoxHalfExtents = Mathematics::Vector3(0.8f, 1.75f, 0.8f);
    windStorm.Volumetric.WindShear = Mathematics::Vector2(0.65f, 0.14f);
    windStorm.Volumetric.DensityScale = 2.8f;
    windStorm.Volumetric.EmissionIntensity = 4.4f;

    PresetDefinition dampControl{};
    dampControl.Id = "damp_containment";
    dampControl.Label = "Damp Containment";
    dampControl.Spread.Width = 48u;
    dampControl.Spread.Height = 48u;
    dampControl.Spread.WindVelocity = Mathematics::Vector2(1.0f, 0.0f);
    dampControl.Spread.HeatDiffusionRate = 1.4f;
    dampControl.Spread.MoistureCoolingFactor = 3.4f;
    dampControl.Spread.ExtinguishMoistureThreshold = 0.45f;
    dampControl.Spread.EmberSpawnChance = 0.005f;
    dampControl.Volumetric.BoxHalfExtents = Mathematics::Vector3(0.45f, 0.95f, 0.45f);
    dampControl.Volumetric.WindShear = Mathematics::Vector2(0.08f, 0.0f);
    dampControl.Volumetric.EmissionIntensity = 2.1f;

    return {campfire, brushFire, windStorm, dampControl};
}

std::string FormatFixed(float value, int precision)
{
    std::ostringstream stream;
    stream << std::fixed << std::setprecision(precision) << value;
    return stream.str();
}

void AdoptScrollViewContent(ScrollView* sv)
{
    if (!sv)
        return;
    UIElement* hbar = sv->FindById("HScrollbar"_sid);
    std::vector<UIElement*> toMove;
    for (const auto& child : sv->GetChildren())
    {
        if (!child || child.get() == hbar || child->HasClass("scroll-row"))
            continue;
        toMove.push_back(child.get());
    }
    for (UIElement* child : toMove)
        sv->AddContent(sv->TakeChild(child));
}

} // namespace

bool FireSimulationPanel::EditTarget::Capture(const EditTarget& target, std::vector<std::uint8_t>& outBytes)
{
    static_assert(std::is_trivially_copyable_v<EditableState>);
    const auto state = target.State.lock();
    if (!state)
        return false;
    outBytes.resize(sizeof(EditableState));
    std::memcpy(outBytes.data(), state.get(), sizeof(EditableState));
    return true;
}

bool FireSimulationPanel::EditTarget::Restore(const EditTarget& target, const std::vector<std::uint8_t>& bytes)
{
    const auto state = target.State.lock();
    if (!state || bytes.size() != sizeof(EditableState))
        return false;
    std::memcpy(state.get(), bytes.data(), sizeof(EditableState));
    if (const auto owner = target.Owner.lock(); owner && *owner)
    {
        (*owner)->ApplyStateToSimulation(false);
        (*owner)->SyncControlsFromState();
        (*owner)->RefreshReadouts();
    }
    return true;
}

void FireSimulationPanel::EditTarget::Notify(const EditTarget& target, Editor::EditChangeKind /*kind*/)
{
    if (const auto owner = target.Owner.lock(); owner && *owner)
    {
        (*owner)->ApplyStateToSimulation(false);
        (*owner)->SyncControlsFromState();
        (*owner)->RefreshReadouts();
    }
}

FireSimulationPanel::FireSimulationPanel()
    : AssetBoundDockPanel("Fire Simulation", kAssetAlias, kLayoutAssetPath, kStyleAssetPath)
    , m_SelfToken(std::make_shared<FireSimulationPanel*>(this))
    , m_State(std::make_shared<EditableState>())
{
    AddClass("fire-sim-panel");
    const auto presets = MakePresets();
    m_State->SpreadConfig = presets[0].Spread;
    m_State->VolumetricParams = presets[0].Volumetric;
    m_State->PresetIndex = 0;
    ApplyStateToSimulation(true);
}

FireSimulationPanel::~FireSimulationPanel()
{
    if (m_SelfToken)
        *m_SelfToken = nullptr;
}

void FireSimulationPanel::SetUndoRedoService(Editor::UndoRedoService* undo)
{
    m_Undo = undo;
}

void FireSimulationPanel::UpdateSimulation(float deltaSeconds)
{
    if (!std::isfinite(deltaSeconds) || deltaSeconds <= 0.0f)
        return;
    m_ElapsedTime += deltaSeconds;
    m_State->VolumetricParams.TimeSeconds = m_ElapsedTime;
    if (m_Running)
        m_Grid.Advance(deltaSeconds);
    RefreshReadouts();
}

void FireSimulationPanel::StepOnce()
{
    m_Grid.StepFixed();
    m_ElapsedTime += m_State->SpreadConfig.FixedStepSeconds;
    m_State->VolumetricParams.TimeSeconds = m_ElapsedTime;
    RefreshReadouts();
    SetStatus("Stepped 1 fixed tick (60 Hz)");
}

void FireSimulationPanel::ResetToPreset(int presetIndex, bool recordUndo)
{
    const auto presets = MakePresets();
    const int clamped = std::clamp(presetIndex, 0, static_cast<int>(presets.size()) - 1);
    const auto applyPreset = [this, &presets, clamped]() {
        m_State->SpreadConfig = presets[static_cast<std::size_t>(clamped)].Spread;
        m_State->VolumetricParams = presets[static_cast<std::size_t>(clamped)].Volumetric;
        m_State->PresetIndex = clamped;
        ApplyStateToSimulation(true);
        SyncControlsFromState();
        RefreshReadouts();
    };

    if (recordUndo && m_Undo)
    {
        EditTarget target{m_SelfToken, m_State};
        auto edit = m_Undo->BeginInteractiveEdit(
            "Apply Fire Preset",
            Editor::UndoRedoService::SnapshotTarget(target, EditTarget::Capture, EditTarget::Restore, EditTarget::Notify));
        applyPreset();
        if (edit)
            edit.Commit();
    }
    else
    {
        applyPreset();
    }
    SetStatus(std::string("Preset active: ") + presets[static_cast<std::size_t>(clamped)].Label);
}

void FireSimulationPanel::OnLayoutBound()
{
    BindControls();
    BuildInspectorSections();
    SyncControlsFromState();
    RefreshReadouts();
}

void FireSimulationPanel::OnLayoutReconciled()
{
    BindControls();
    BuildInspectorSections();
    SyncControlsFromState();
    RefreshReadouts();
}

void FireSimulationPanel::BindControls()
{
    m_ScrollView = FindById<ScrollView>("FireSimScroll"_sid);
    AdoptScrollViewContent(m_ScrollView.Get());

    m_PlayToggleButton = FindById<Button>("FireSimPlayToggle"_sid);
    m_StepButton = FindById<Button>("FireSimStep"_sid);
    m_IgniteButton = FindById<Button>("FireSimIgnite"_sid);
    m_WaterButton = FindById<Button>("FireSimWater"_sid);
    m_ResetButton = FindById<Button>("FireSimReset"_sid);
    m_PresetDropdown = FindById<Dropdown>("FireSimPreset"_sid);

    m_StatBurning = FindById<Label>("FireSimStatBurning"_sid);
    m_StatBurned = FindById<Label>("FireSimStatBurned"_sid);
    m_StatFuel = FindById<Label>("FireSimStatFuel"_sid);
    m_StatSmoke = FindById<Label>("FireSimStatSmoke"_sid);
    m_StatEmbers = FindById<Label>("FireSimStatEmbers"_sid);
    m_StatTick = FindById<Label>("FireSimStatTick"_sid);
    m_VolumetricReadout = FindById<Label>("FireSimVolumetricReadout"_sid);
    m_StatusLabel = FindById<Label>("FireSimStatus"_sid);
    m_InspectorHost = FindById<UIElement>("FireSimInspectorHost"_sid);

    if (auto* playBtn = m_PlayToggleButton.Get())
    {
        playBtn->SetText(m_Running ? "Pause" : "Play");
        playBtn->SetOnClick([this](UIEvent&) {
            m_Running = !m_Running;
            if (auto* btn = m_PlayToggleButton.Get())
                btn->SetText(m_Running ? "Pause" : "Play");
            SetStatus(m_Running ? "Simulation running (60 Hz)" : "Simulation paused");
        });
    }

    if (auto* stepBtn = m_StepButton.Get())
    {
        stepBtn->SetOnClick([this](UIEvent&) { StepOnce(); });
    }

    if (auto* igniteBtn = m_IgniteButton.Get())
    {
        igniteBtn->SetOnClick([this](UIEvent&) {
            const float cx = static_cast<float>(m_Grid.GetWidth()) * 0.5f;
            const float cy = static_cast<float>(m_Grid.GetHeight()) * 0.5f;
            m_Grid.IgniteRadius(cx, cy, 3.0f, 1.8f);
            RefreshReadouts();
            SetStatus("Ignited center cell cluster");
        });
    }

    if (auto* waterBtn = m_WaterButton.Get())
    {
        waterBtn->SetOnClick([this](UIEvent&) {
            const float cx = static_cast<float>(m_Grid.GetWidth()) * 0.5f;
            const float cy = static_cast<float>(m_Grid.GetHeight()) * 0.5f;
            m_Grid.ApplyWaterRadius(cx, cy, 5.0f, 0.75f);
            RefreshReadouts();
            SetStatus("Applied water dampening at center");
        });
    }

    if (auto* resetBtn = m_ResetButton.Get())
    {
        resetBtn->SetOnClick([this](UIEvent&) {
            ApplyStateToSimulation(true);
            RefreshReadouts();
            SetStatus("Reset grid fuel bed and ignited center");
        });
    }

    if (auto* presetDd = m_PresetDropdown.Get())
    {
        const auto presets = MakePresets();
        std::vector<Dropdown::Option> options;
        options.reserve(presets.size());
        for (const PresetDefinition& preset : presets)
        {
            Dropdown::Option opt{};
            opt.value = preset.Id;
            opt.label = preset.Label;
            options.push_back(std::move(opt));
        }
        presetDd->SetOptions(options, m_State->PresetIndex);
        presetDd->SetOnValueChanged([this](const std::string& value) {
            const auto allPresets = MakePresets();
            for (std::size_t i = 0u; i < allPresets.size(); ++i)
            {
                if (value == allPresets[i].Id)
                {
                    ResetToPreset(static_cast<int>(i), true);
                    break;
                }
            }
        });
    }
}

void FireSimulationPanel::BuildInspectorSections()
{
    m_SliderBindings.clear();
    UIElement* host = m_InspectorHost.Get();
    if (!host)
        return;
    host->RemoveAllChildren();

    auto spreadSection = std::make_unique<InspectorSection>("Wind & Fire Spread");
    UIElement* spreadBody = spreadSection->GetContentRoot();
    AddFloatParameterRow(
        spreadBody, "Wind X", -10.0f, 10.0f, 1.5f,
        "Wind velocity along grid X axis.", "m/s",
        [](const EditableState& s) { return s.SpreadConfig.WindVelocity.x; },
        [](EditableState& s, float v) { s.SpreadConfig.WindVelocity.x = v; });
    AddFloatParameterRow(
        spreadBody, "Wind Z", -10.0f, 10.0f, 0.0f,
        "Wind velocity along grid Z axis.", "m/s",
        [](const EditableState& s) { return s.SpreadConfig.WindVelocity.y; },
        [](EditableState& s, float v) { s.SpreadConfig.WindVelocity.y = v; });
    AddFloatParameterRow(
        spreadBody, "Heat Diffusion", 0.0f, 8.0f, 1.8f,
        "Isotropic heat conduction rate to neighboring cells.", nullptr,
        [](const EditableState& s) { return s.SpreadConfig.HeatDiffusionRate; },
        [](EditableState& s, float v) { s.SpreadConfig.HeatDiffusionRate = v; });
    AddFloatParameterRow(
        spreadBody, "Wind Heat Bias", 0.0f, 10.0f, 2.4f,
        "Directional convective heat transport aligned with wind.", nullptr,
        [](const EditableState& s) { return s.SpreadConfig.WindHeatBias; },
        [](EditableState& s, float v) { s.SpreadConfig.WindHeatBias = v; });
    AddFloatParameterRow(
        spreadBody, "Ignition Temp", 0.1f, 1.8f, 0.55f,
        "Normalized temperature threshold required to ignite dry fuel.", nullptr,
        [](const EditableState& s) { return s.SpreadConfig.IgnitionTemperature; },
        [](EditableState& s, float v) { s.SpreadConfig.IgnitionTemperature = v; });
    AddFloatParameterRow(
        spreadBody, "Burn Rate", 0.02f, 1.0f, 0.22f,
        "Fuel consumed per second while a cell is burning.", nullptr,
        [](const EditableState& s) { return s.SpreadConfig.BurnRate; },
        [](EditableState& s, float v) { s.SpreadConfig.BurnRate = v; });
    host->AddChild(std::move(spreadSection));

    auto moistureSection = std::make_unique<InspectorSection>("Moisture, Smoke & Embers");
    UIElement* moistureBody = moistureSection->GetContentRoot();
    AddFloatParameterRow(
        moistureBody, "Moisture Cooling", 0.0f, 8.0f, 2.2f,
        "Latent-heat cooling multiplier applied by wet cells.", nullptr,
        [](const EditableState& s) { return s.SpreadConfig.MoistureCoolingFactor; },
        [](EditableState& s, float v) { s.SpreadConfig.MoistureCoolingFactor = v; });
    AddFloatParameterRow(
        moistureBody, "Extinguish Level", 0.1f, 1.0f, 0.65f,
        "Moisture threshold that quenches active flames.", nullptr,
        [](const EditableState& s) { return s.SpreadConfig.ExtinguishMoistureThreshold; },
        [](EditableState& s, float v) { s.SpreadConfig.ExtinguishMoistureThreshold = v; });
    AddFloatParameterRow(
        moistureBody, "Smoke Dissipation", 0.0f, 2.0f, 0.25f,
        "Exponential decay rate for advected smoke density.", nullptr,
        [](const EditableState& s) { return s.SpreadConfig.SmokeDissipationRate; },
        [](EditableState& s, float v) { s.SpreadConfig.SmokeDissipationRate = v; });
    AddFloatParameterRow(
        moistureBody, "Ember Chance", 0.0f, 0.5f, 0.025f,
        "Probability per burning cell per second to spawn a deterministic ember hop.", nullptr,
        [](const EditableState& s) { return s.SpreadConfig.EmberSpawnChance; },
        [](EditableState& s, float v) { s.SpreadConfig.EmberSpawnChance = v; });
    host->AddChild(std::move(moistureSection));

    auto volumeSection = std::make_unique<InspectorSection>("Volumetric Flame");
    UIElement* volumeBody = volumeSection->GetContentRoot();
    AddFloatParameterRow(
        volumeBody, "Flame Height", 0.3f, 4.0f, 1.4f,
        "Half-height of the sheared volumetric flame bounding box.", "m",
        [](const EditableState& s) { return s.VolumetricParams.BoxHalfExtents.y; },
        [](EditableState& s, float v) { s.VolumetricParams.BoxHalfExtents.y = v; });
    AddFloatParameterRow(
        volumeBody, "Noise Scale", 0.5f, 8.0f, 2.6f,
        "Spatial frequency of the 3D FBM domain-warped flame noise.", nullptr,
        [](const EditableState& s) { return s.VolumetricParams.NoiseScale; },
        [](EditableState& s, float v) { s.VolumetricParams.NoiseScale = v; });
    AddFloatParameterRow(
        volumeBody, "Warp Strength", 0.0f, 2.0f, 0.55f,
        "Turbulence displacement magnitude applied as flames rise.", nullptr,
        [](const EditableState& s) { return s.VolumetricParams.WarpStrength; },
        [](EditableState& s, float v) { s.VolumetricParams.WarpStrength = v; });
    AddFloatParameterRow(
        volumeBody, "Rise Speed", 0.0f, 6.0f, 1.9f,
        "Vertical advection speed of procedural flame noise.", "m/s",
        [](const EditableState& s) { return s.VolumetricParams.RiseSpeed; },
        [](EditableState& s, float v) { s.VolumetricParams.RiseSpeed = v; });
    AddFloatParameterRow(
        volumeBody, "Density", 0.2f, 8.0f, 2.4f,
        "Optical density scale of the volumetric flame plume.", nullptr,
        [](const EditableState& s) { return s.VolumetricParams.DensityScale; },
        [](EditableState& s, float v) { s.VolumetricParams.DensityScale = v; });
    AddFloatParameterRow(
        volumeBody, "Absorption", 0.0f, 5.0f, 1.15f,
        "Beer-Lambert absorption coefficient for self-occlusion.", nullptr,
        [](const EditableState& s) { return s.VolumetricParams.AbsorptionCoeff; },
        [](EditableState& s, float v) { s.VolumetricParams.AbsorptionCoeff = v; });
    AddFloatParameterRow(
        volumeBody, "Emission", 0.1f, 10.0f, 3.2f,
        "Blackbody emission intensity multiplier.", nullptr,
        [](const EditableState& s) { return s.VolumetricParams.EmissionIntensity; },
        [](EditableState& s, float v) { s.VolumetricParams.EmissionIntensity = v; });
    host->AddChild(std::move(volumeSection));
}

void FireSimulationPanel::AddFloatParameterRow(UIElement* parent,
                                               const std::string& label,
                                               float minValue,
                                               float maxValue,
                                               float defaultValue,
                                               const char* tooltip,
                                               const char* unit,
                                               std::function<float(const EditableState&)> getter,
                                               std::function<void(EditableState&, float)> setter)
{
    if (!parent)
        return;

    auto editHandle = std::make_shared<Editor::UndoRedoService::InteractiveEdit>();
    auto applyValue = [this, editHandle, label, setter](float value, bool commit) {
        if (!m_Undo)
        {
            setter(*m_State, value);
            ApplyStateToSimulation(false);
            RefreshReadouts();
            return;
        }
        if (!*editHandle)
        {
            EditTarget target{m_SelfToken, m_State};
            *editHandle = m_Undo->BeginInteractiveEdit(
                "Change " + label,
                Editor::UndoRedoService::SnapshotTarget(target, EditTarget::Capture, EditTarget::Restore,
                                                        EditTarget::Notify));
        }
        if (!*editHandle)
            return;
        if (commit)
        {
            setter(*m_State, value);
            ApplyStateToSimulation(false);
            RefreshReadouts();
            editHandle->Commit();
        }
        else
        {
            editHandle->Preview([this, setter, value] {
                setter(*m_State, value);
                ApplyStateToSimulation(false);
                RefreshReadouts();
            });
        }
    };

    const float initial = getter(*m_State);
    auto row = InspectorDrag::AddFloatSliderRow(
        parent,
        label,
        initial,
        minValue,
        maxValue,
        [applyValue](float v) { applyValue(v, false); },
        [applyValue](float v) { applyValue(v, true); },
        tooltip,
        unit);
    InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, defaultValue);

    SliderBinding binding{};
    binding.ControlSlider = MakeWeakRef(row.Slider);
    binding.ControlField = MakeWeakRef(row.ValueField);
    binding.Getter = std::move(getter);
    m_SliderBindings.push_back(std::move(binding));
}

void FireSimulationPanel::SyncControlsFromState()
{
    if (auto* presetDd = m_PresetDropdown.Get())
        presetDd->SetSelectedIndexWithoutNotify(m_State->PresetIndex);

    for (const SliderBinding& binding : m_SliderBindings)
    {
        const float value = binding.Getter(*m_State);
        if (auto* slider = binding.ControlSlider.Get())
            slider->SetValueWithoutNotify(value);
        if (auto* field = binding.ControlField.Get())
            field->SetValueWithoutNotify(value);
    }
}

void FireSimulationPanel::RefreshReadouts()
{
    const FireSimulation::FireSpreadStats stats = m_Grid.ComputeStats();
    if (auto* lbl = m_StatBurning.Get())
        lbl->SetText(std::to_string(stats.BurningCellCount));
    if (auto* lbl = m_StatBurned.Get())
        lbl->SetText(std::to_string(stats.BurnedOutCellCount));
    if (auto* lbl = m_StatFuel.Get())
        lbl->SetText(FormatFixed(stats.TotalFuel, 1));
    if (auto* lbl = m_StatSmoke.Get())
        lbl->SetText(FormatFixed(stats.TotalSmoke, 1));
    if (auto* lbl = m_StatEmbers.Get())
        lbl->SetText(std::to_string(stats.TotalEmberHops));
    if (auto* lbl = m_StatTick.Get())
        lbl->SetText(std::to_string(stats.TickCount));

    if (auto* volLbl = m_VolumetricReadout.Get())
    {
        const Mathematics::Vector3 rayOrigin(0.0f, 0.0f, -3.5f);
        const Mathematics::Vector3 rayDir(0.0f, 0.0f, 1.0f);
        const FireSimulation::VolumetricFireSample sample =
            FireSimulation::IntegrateVolumetricFireRay(rayOrigin, rayDir, m_State->VolumetricParams);
        volLbl->SetText("Radiance: (" + FormatFixed(sample.Color.r, 2) + ", " +
                        FormatFixed(sample.Color.g, 2) + ", " + FormatFixed(sample.Color.b, 2) +
                        ") | Alpha: " + FormatFixed(sample.Color.a, 2) +
                        " | Peak: " + std::to_string(static_cast<int>(std::lround(sample.PeakTemperatureKelvin))) + " K");
    }
}

void FireSimulationPanel::ApplyStateToSimulation(bool resetGrid)
{
    if (resetGrid)
    {
        m_Grid.Reset(m_State->SpreadConfig);
        m_Grid.FillDefaultFuelBed();
        const float cx = static_cast<float>(m_Grid.GetWidth()) * 0.5f;
        const float cy = static_cast<float>(m_Grid.GetHeight()) * 0.5f;
        m_Grid.IgniteRadius(cx, cy, 3.0f, 1.6f);
    }
    else
    {
        m_Grid.SetConfig(m_State->SpreadConfig);
    }
}

void FireSimulationPanel::SetStatus(const std::string& message)
{
    if (auto* lbl = m_StatusLabel.Get())
        lbl->SetText(message);
}

} // namespace GameEngine::FireSimulationEditor
