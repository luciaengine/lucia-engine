#include "FluidPhysicsPanel.h"

#include "Inspectors/InspectorDragHelpers.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/ScrollView.h"
#include "UI/InspectorSection.h"
#include "UndoRedo/UndoRedoService.h"

#include <cmath>
#include <cstring>
#include <iomanip>
#include <sstream>

namespace GameEngine::FluidPhysics
{
namespace
{

std::string FormatFloat(float value, int precision = 3)
{
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(precision) << value;
    return oss.str();
}

struct FloatEditTarget
{
    std::weak_ptr<bool> Alive;
    std::function<float()> Getter;
    std::function<void(float)> Setter;
    std::function<void()> RefreshTelemetryOnly;
    std::function<void()> RefreshAll;

    static bool Capture(const FloatEditTarget& target,
                        Editor::UndoRedoService::SnapshotTarget::Snapshot& bytes)
    {
        if (target.Alive.expired() || !target.Getter)
        {
            return false;
        }
        const float value = target.Getter();
        bytes.resize(sizeof(float));
        std::memcpy(bytes.data(), &value, sizeof(float));
        return true;
    }

    static bool Restore(const FloatEditTarget& target,
                        const Editor::UndoRedoService::SnapshotTarget::Snapshot& bytes)
    {
        if (target.Alive.expired() || !target.Setter || bytes.size() != sizeof(float))
        {
            return false;
        }
        float value = 0.0f;
        std::memcpy(&value, bytes.data(), sizeof(float));
        target.Setter(value);
        return true;
    }

    static void Notify(const FloatEditTarget& target, Editor::EditChangeKind kind)
    {
        if (target.Alive.expired())
        {
            return;
        }
        if (kind == Editor::EditChangeKind::UndoRedo)
        {
            if (target.RefreshAll)
            {
                target.RefreshAll();
            }
        }
        else if (target.RefreshTelemetryOnly)
        {
            target.RefreshTelemetryOnly();
        }
    }
};

} // namespace

FluidPhysicsPanel::FluidPhysicsPanel()
    : Editor::AssetBoundDockPanel("Fluid Physics",
                                  std::string(kAssetSourceAlias),
                                  kLayoutAssetPath,
                                  kStyleAssetPath),
      m_AliveToken(std::make_shared<bool>(true))
{
    ResetSph();
    ResetFlip();
    ResetSoil();
    ResetRod();
}

void FluidPhysicsPanel::OnLayoutBound()
{
    auto* scroll = dynamic_cast<ScrollView*>(FindById("ControlsScroll"_sid));
    auto* content = FindById("ControlsContent"_sid);
    if (scroll && content)
    {
        scroll->AddContent(scroll->TakeChild(content));
    }
    BindStaticControls();
    UpdateModeButtons();
    RebuildDynamicControls();
    RefreshTelemetry();
}

void FluidPhysicsPanel::OnLayoutReconciled()
{
    BindStaticControls();
    UpdateModeButtons();
    RebuildDynamicControls();
    RefreshTelemetry();
}

void FluidPhysicsPanel::BindStaticControls()
{
    m_PlayButton = dynamic_cast<Button*>(FindById("PlayToggle"_sid));
    m_StepButton = dynamic_cast<Button*>(FindById("StepOnce"_sid));
    m_ResetButton = dynamic_cast<Button*>(FindById("ResetSim"_sid));
    m_ModeSphButton = dynamic_cast<Button*>(FindById("ModeSph"_sid));
    m_ModeFlipButton = dynamic_cast<Button*>(FindById("ModeFlip"_sid));
    m_ModeSoilButton = dynamic_cast<Button*>(FindById("ModeSoil"_sid));
    m_ModeRodButton = dynamic_cast<Button*>(FindById("ModeRod"_sid));
    m_TelemetryTitle = dynamic_cast<Label*>(FindById("TelemetryTitle"_sid));
    m_TelemetryLine1 = dynamic_cast<Label*>(FindById("TelemetryLine1"_sid));
    m_TelemetryLine2 = dynamic_cast<Label*>(FindById("TelemetryLine2"_sid));
    m_TelemetryLine3 = dynamic_cast<Label*>(FindById("TelemetryLine3"_sid));
    m_StatusLabel = dynamic_cast<Label*>(FindById("StatusLabel"_sid));
    m_DynamicHost = FindById("DynamicSectionsHost"_sid);

    if (m_PlayButton)
    {
        m_PlayButton->SetOnClick([this](UIEvent&)
        {
            m_Playing = !m_Playing;
            m_PlayButton->SetText(m_Playing ? "Pause" : "Play");
            if (m_Playing)
            {
                StepActiveSolver(1.0f / 60.0f);
                SetStatus("Stepped solver (preview mode active).");
            }
            else
            {
                SetStatus("Paused.");
            }
        });
    }
    if (m_StepButton)
    {
        m_StepButton->SetOnClick([this](UIEvent&)
        {
            StepActiveSolver(1.0f / 60.0f);
            SetStatus("Advanced 1 simulation step (dt = 16.7 ms).");
        });
    }
    if (m_ResetButton)
    {
        m_ResetButton->SetOnClick([this](UIEvent&)
        {
            ResetActiveSolver();
            SetStatus("Reset active solver to initial test configuration.");
        });
    }
    if (m_ModeSphButton)
    {
        m_ModeSphButton->SetOnClick([this](UIEvent&) { SetActiveMode(SimulationMode::Sph); });
    }
    if (m_ModeFlipButton)
    {
        m_ModeFlipButton->SetOnClick([this](UIEvent&) { SetActiveMode(SimulationMode::Flip); });
    }
    if (m_ModeSoilButton)
    {
        m_ModeSoilButton->SetOnClick([this](UIEvent&) { SetActiveMode(SimulationMode::Soil); });
    }
    if (m_ModeRodButton)
    {
        m_ModeRodButton->SetOnClick([this](UIEvent&) { SetActiveMode(SimulationMode::Rod); });
    }
}

void FluidPhysicsPanel::SetActiveMode(SimulationMode mode)
{
    if (m_Mode == mode)
    {
        return;
    }
    m_Mode = mode;
    UpdateModeButtons();
    RebuildDynamicControls();
    RefreshTelemetry();
    SetStatus("Switched solver mode.");
}

void FluidPhysicsPanel::UpdateModeButtons()
{
    auto mark = [](Button* button, bool selected)
    {
        if (!button)
        {
            return;
        }
        if (selected)
        {
            button->AddClass("segmented-button-selected");
        }
        else
        {
            button->RemoveClass("segmented-button-selected");
        }
    };
    mark(m_ModeSphButton, m_Mode == SimulationMode::Sph);
    mark(m_ModeFlipButton, m_Mode == SimulationMode::Flip);
    mark(m_ModeSoilButton, m_Mode == SimulationMode::Soil);
    mark(m_ModeRodButton, m_Mode == SimulationMode::Rod);
}

void FluidPhysicsPanel::AddUndoableFloatSlider(UIElement* parent,
                                                const std::string& label,
                                                float currentValue,
                                                float minValue,
                                                float maxValue,
                                                float defaultValue,
                                                std::function<float()> getter,
                                                std::function<void(float)> setter,
                                                const char* tooltip,
                                                const char* unit)
{
    if (!parent)
    {
        return;
    }

    FloatEditTarget target{
        m_AliveToken,
        std::move(getter),
        std::move(setter),
        [this]
        {
            RefreshTelemetry();
        },
        [this]
        {
            RebuildDynamicControls();
            RefreshTelemetry();
        }};

    auto edit = std::make_shared<Editor::UndoRedoService::InteractiveEdit>();
    auto apply = [this, target, edit, label](float value, bool commit)
    {
        if (!m_Undo)
        {
            target.Setter(value);
            if (commit)
            {
                RefreshTelemetry();
            }
            return;
        }
        if (!*edit)
        {
            *edit = m_Undo->BeginInteractiveEdit(
                "Change " + label,
                Editor::UndoRedoService::SnapshotTarget(
                    target, FloatEditTarget::Capture, FloatEditTarget::Restore, FloatEditTarget::Notify));
        }
        if (!*edit)
        {
            target.Setter(value);
            return;
        }
        if (commit)
        {
            target.Setter(value);
            edit->Commit();
            RefreshTelemetry();
        }
        else
        {
            edit->Preview([target, value] { target.Setter(value); });
            RefreshTelemetry();
        }
    };

    auto row = InspectorDrag::AddFloatSliderRow(
        parent,
        label,
        currentValue,
        minValue,
        maxValue,
        [apply](float v) { apply(v, false); },
        [apply](float v) { apply(v, true); },
        tooltip,
        unit);
    InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, defaultValue);
}

void FluidPhysicsPanel::RebuildDynamicControls()
{
    if (!m_DynamicHost)
    {
        return;
    }
    m_DynamicHost->RemoveAllChildren();

    switch (m_Mode)
    {
    case SimulationMode::Sph:
        BuildSphControls(*m_DynamicHost);
        break;
    case SimulationMode::Flip:
        BuildFlipControls(*m_DynamicHost);
        break;
    case SimulationMode::Soil:
        BuildSoilControls(*m_DynamicHost);
        break;
    case SimulationMode::Rod:
        BuildRodControls(*m_DynamicHost);
        break;
    }
}

void FluidPhysicsPanel::BuildSphControls(UIElement& host)
{
    auto section = std::make_unique<InspectorSection>("SPH Liquid Parameters");
    section->SetShowEnabledToggle(false);
    section->HideOptions();
    UIElement* root = section->GetContentRoot();

    const SphParameters params = m_Sph.GetParameters();
    AddUndoableFloatSlider(
        root, "Smoothing Radius", params.SmoothingRadius, 0.08f, 0.5f, 0.2f,
        [this] { return m_Sph.GetParameters().SmoothingRadius; },
        [this](float v) { auto p = m_Sph.GetParameters(); p.SmoothingRadius = v; m_Sph.SetParameters(p); m_Sph.RecomputeDensities(); },
        "Kernel support radius h for poly6, spiky, and viscosity kernels.", "m");
    AddUndoableFloatSlider(
        root, "Rest Density", params.RestDensity, 200.0f, 2000.0f, 1000.0f,
        [this] { return m_Sph.GetParameters().RestDensity; },
        [this](float v) { auto p = m_Sph.GetParameters(); p.RestDensity = v; m_Sph.SetParameters(p); m_Sph.RecomputeDensities(); },
        "Reference liquid density.", "kg/m^3");
    AddUndoableFloatSlider(
        root, "Pressure Stiffness", params.PressureStiffness, 0.2f, 20.0f, 3.0f,
        [this] { return m_Sph.GetParameters().PressureStiffness; },
        [this](float v) { auto p = m_Sph.GetParameters(); p.PressureStiffness = v; m_Sph.SetParameters(p); },
        "Gas equation-of-state stiffness constant.");
    AddUndoableFloatSlider(
        root, "Viscosity", params.Viscosity, 0.0f, 2.0f, 0.18f,
        [this] { return m_Sph.GetParameters().Viscosity; },
        [this](float v) { auto p = m_Sph.GetParameters(); p.Viscosity = v; m_Sph.SetParameters(p); },
        "Velocity diffusion coefficient.");
    AddUndoableFloatSlider(
        root, "Surface Tension", params.SurfaceTension, 0.0f, 1.0f, 0.0728f,
        [this] { return m_Sph.GetParameters().SurfaceTension; },
        [this](float v) { auto p = m_Sph.GetParameters(); p.SurfaceTension = v; m_Sph.SetParameters(p); },
        "Color-field surface tension strength.");

    host.AddChild(std::move(section));
}

void FluidPhysicsPanel::BuildFlipControls(UIElement& host)
{
    auto section = std::make_unique<InspectorSection>("FLIP/PIC MAC-Grid Parameters");
    section->SetShowEnabledToggle(false);
    section->HideOptions();
    UIElement* root = section->GetContentRoot();

    const FlipParameters params = m_Flip.GetParameters();
    AddUndoableFloatSlider(
        root, "FLIP Ratio", params.FlipRatio, 0.0f, 1.0f, 0.9f,
        [this] { return m_Flip.GetParameters().FlipRatio; },
        [this](float v) { auto p = m_Flip.GetParameters(); p.FlipRatio = v; m_Flip.Configure(p); ResetFlip(); },
        "0 = damped PIC, 1 = lively FLIP velocity delta.");
    AddUndoableFloatSlider(
        root, "Over-Relaxation", params.OverRelaxation, 1.0f, 1.9f, 1.7f,
        [this] { return m_Flip.GetParameters().OverRelaxation; },
        [this](float v) { auto p = m_Flip.GetParameters(); p.OverRelaxation = v; m_Flip.Configure(p); ResetFlip(); },
        "SOR relaxation factor for pressure projection.");
    AddUndoableFloatSlider(
        root, "Gravity Y", params.Gravity.y, -25.0f, 0.0f, -9.81f,
        [this] { return m_Flip.GetParameters().Gravity.y; },
        [this](float v) { auto p = m_Flip.GetParameters(); p.Gravity.y = v; m_Flip.Configure(p); ResetFlip(); },
        "Vertical gravitational acceleration.", "m/s^2");

    host.AddChild(std::move(section));
}

void FluidPhysicsPanel::BuildSoilControls(UIElement& host)
{
    auto section = std::make_unique<InspectorSection>("Granular Soil Deposition Parameters");
    section->SetShowEnabledToggle(false);
    section->HideOptions();
    UIElement* root = section->GetContentRoot();

    const SoilDepositionParameters params = m_Soil.GetParameters();
    AddUndoableFloatSlider(
        root, "Angle of Repose", params.AngleOfReposeDeg, 10.0f, 70.0f, 35.0f,
        [this] { return m_Soil.GetParameters().AngleOfReposeDeg; },
        [this](float v) { auto p = m_Soil.GetParameters(); p.AngleOfReposeDeg = v; m_Soil.Configure(p); ResetSoil(); },
        "Maximum stable slope angle before grains slump downhill.", "deg");
    AddUndoableFloatSlider(
        root, "Voxel Size", params.VoxelSize, 0.05f, 1.0f, 0.25f,
        [this] { return m_Soil.GetParameters().VoxelSize; },
        [this](float v) { auto p = m_Soil.GetParameters(); p.VoxelSize = v; m_Soil.Configure(p); ResetSoil(); },
        "Grid cell size in world meters.", "m");

    host.AddChild(std::move(section));
}

void FluidPhysicsPanel::BuildRodControls(UIElement& host)
{
    auto section = std::make_unique<InspectorSection>("Stiff Rod Chain Parameters");
    section->SetShowEnabledToggle(false);
    section->HideOptions();
    UIElement* root = section->GetContentRoot();

    const RodSolverParameters params = m_Rod.GetParameters();
    AddUndoableFloatSlider(
        root, "Gravity Y", params.Gravity.y, -25.0f, 0.0f, -9.81f,
        [this] { return m_Rod.GetParameters().Gravity.y; },
        [this](float v) { auto p = m_Rod.GetParameters(); p.Gravity.y = v; m_Rod.SetParameters(p); },
        "Vertical gravitational acceleration.", "m/s^2");
    AddUndoableFloatSlider(
        root, "Linear Damping", params.LinearDamping, 0.0f, 0.25f, 0.02f,
        [this] { return m_Rod.GetParameters().LinearDamping; },
        [this](float v) { auto p = m_Rod.GetParameters(); p.LinearDamping = v; m_Rod.SetParameters(p); },
        "Per-step velocity damping.");
    AddUndoableFloatSlider(
        root, "Angular Damping", params.AngularDamping, 0.0f, 0.25f, 0.04f,
        [this] { return m_Rod.GetParameters().AngularDamping; },
        [this](float v) { auto p = m_Rod.GetParameters(); p.AngularDamping = v; m_Rod.SetParameters(p); },
        "Per-step angular velocity damping.");

    host.AddChild(std::move(section));
}

void FluidPhysicsPanel::ResetSph()
{
    SphParameters params;
    params.SmoothingRadius = 0.2f;
    params.BoundsMin = Mathematics::Vector3{-0.8f, 0.0f, -0.8f};
    params.BoundsMax = Mathematics::Vector3{0.8f, 1.6f, 0.8f};
    m_Sph.SetParameters(params);
    m_Sph.InitializeBlock(Mathematics::Vector3{-0.25f, 0.1f, -0.25f},
                          Mathematics::Vector3{0.25f, 0.6f, 0.25f},
                          0.1f,
                          true);
}

void FluidPhysicsPanel::ResetFlip()
{
    FlipParameters params;
    params.Nx = 12;
    params.Ny = 12;
    params.Nz = 12;
    params.CellSize = 0.1f;
    m_Flip.Configure(params);
    m_Flip.InitializeBlock(Mathematics::Vector3{0.2f, 0.2f, 0.2f},
                           Mathematics::Vector3{0.6f, 0.7f, 0.6f},
                           2);
}

void FluidPhysicsPanel::ResetSoil()
{
    SoilDepositionParameters params;
    params.Nx = 21;
    params.Ny = 18;
    params.Nz = 21;
    params.AngleOfReposeDeg = m_Soil.GetParameters().AngleOfReposeDeg;
    params.VoxelSize = m_Soil.GetParameters().VoxelSize;
    m_Soil.Configure(params);
    m_Soil.FillBedrockFloor(1);
    m_SoilSourceX = params.Nx / 2;
    m_SoilSourceZ = params.Nz / 2;
    m_Soil.DepositFromSource(m_SoilSourceX, m_SoilSourceZ, 120);
}

void FluidPhysicsPanel::ResetRod()
{
    m_Rod.BuildCantileverChain(
        8,
        0.35f,
        Mathematics::Vector3{0.0f, 3.0f, 0.0f},
        Mathematics::Vector3{1.0f, 0.0f, 0.0f},
        0.4f,
        1.0e-6f,
        2.0e-4f,
        2.0e-4f);
}

void FluidPhysicsPanel::StepActiveSolver(float dt)
{
    ++m_StepCount;
    switch (m_Mode)
    {
    case SimulationMode::Sph:
        m_Sph.StepSubsteps(dt, 2);
        break;
    case SimulationMode::Flip:
        m_Flip.Step(dt);
        break;
    case SimulationMode::Soil:
        m_Soil.DepositFromSource(m_SoilSourceX, m_SoilSourceZ, 8);
        break;
    case SimulationMode::Rod:
        m_Rod.Step(dt);
        break;
    }
    RefreshTelemetry();
}

void FluidPhysicsPanel::ResetActiveSolver()
{
    m_StepCount = 0;
    switch (m_Mode)
    {
    case SimulationMode::Sph:
        ResetSph();
        break;
    case SimulationMode::Flip:
        ResetFlip();
        break;
    case SimulationMode::Soil:
        ResetSoil();
        break;
    case SimulationMode::Rod:
        ResetRod();
        break;
    }
    RefreshTelemetry();
}

std::string FluidPhysicsPanel::GetTelemetrySummary() const
{
    switch (m_Mode)
    {
    case SimulationMode::Sph:
    {
        const SphDiagnostics d = m_Sph.ComputeDiagnostics();
        return "SPH | particles=" + std::to_string(d.ParticleCount) +
               " avgRho=" + FormatFloat(d.AverageDensity, 1) +
               " maxSpeed=" + FormatFloat(d.MaxSpeed, 2) +
               " oob=" + std::to_string(d.OutOfBoundsCount);
    }
    case SimulationMode::Flip:
    {
        const FlipDiagnostics d = m_Flip.ComputeDiagnostics();
        return "FLIP/PIC | particles=" + std::to_string(d.ParticleCount) +
               " fluidCells=" + std::to_string(d.FluidCellCount) +
               " maxDiv=" + FormatFloat(d.MaxDivergence, 4);
    }
    case SimulationMode::Soil:
    {
        const SoilDiagnostics d = m_Soil.ComputeDiagnostics(m_SoilSourceX, m_SoilSourceZ);
        return "Soil | voxels=" + std::to_string(d.SoilVoxelCount) +
               " maxH=" + std::to_string(d.MaxHeight) +
               " needles=" + std::to_string(d.NeedleSpikeCount) +
               " slope=" + FormatFloat(d.EstimatedSlopeDeg, 1) + "deg";
    }
    case SimulationMode::Rod:
    {
        const RodDiagnostics d = m_Rod.ComputeDiagnostics();
        return "Rod | segments=" + std::to_string(d.SegmentCount) +
               " stretchErr=" + FormatFloat(d.MaxStretchError, 5) +
               " bendErr=" + FormatFloat(d.MaxBendTwistError, 4) +
               " iters=" + std::to_string(d.LastNewtonIterations);
    }
    }
    return {};
}

void FluidPhysicsPanel::RefreshTelemetry()
{
    if (!m_TelemetryTitle || !m_TelemetryLine1 || !m_TelemetryLine2 || !m_TelemetryLine3)
    {
        return;
    }

    switch (m_Mode)
    {
    case SimulationMode::Sph:
    {
        const SphDiagnostics d = m_Sph.ComputeDiagnostics();
        m_TelemetryTitle->SetText("SPH Liquid Telemetry (Step " + std::to_string(m_StepCount) + ")");
        m_TelemetryLine1->SetText("Particles: " + std::to_string(d.ParticleCount) +
                                  " | Out of bounds: " + std::to_string(d.OutOfBoundsCount));
        m_TelemetryLine2->SetText("Density avg/max: " + FormatFloat(d.AverageDensity, 1) +
                                  " / " + FormatFloat(d.MaxDensity, 1) + " kg/m^3");
        m_TelemetryLine3->SetText("Kinetic E: " + FormatFloat(d.KineticEnergy, 3) +
                                  " J | Max speed: " + FormatFloat(d.MaxSpeed, 2) + " m/s");
        break;
    }
    case SimulationMode::Flip:
    {
        const FlipDiagnostics d = m_Flip.ComputeDiagnostics();
        m_TelemetryTitle->SetText("FLIP/PIC Grid Telemetry (Step " + std::to_string(m_StepCount) + ")");
        m_TelemetryLine1->SetText("Particles: " + std::to_string(d.ParticleCount) +
                                  " | Fluid cells: " + std::to_string(d.FluidCellCount));
        m_TelemetryLine2->SetText("Divergence max/rms: " + FormatFloat(d.MaxDivergence, 4) +
                                  " / " + FormatFloat(d.RmsDivergence, 4));
        m_TelemetryLine3->SetText("Total mass: " + FormatFloat(d.TotalMass, 1) + " kg");
        break;
    }
    case SimulationMode::Soil:
    {
        const SoilDiagnostics d = m_Soil.ComputeDiagnostics(m_SoilSourceX, m_SoilSourceZ);
        m_TelemetryTitle->SetText("Granular Soil Telemetry (Step " + std::to_string(m_StepCount) + ")");
        m_TelemetryLine1->SetText("Soil voxels: " + std::to_string(d.SoilVoxelCount) +
                                  " | Max height: " + std::to_string(d.MaxHeight));
        m_TelemetryLine2->SetText("Needle spikes: " + std::to_string(d.NeedleSpikeCount) +
                                  " | Floating: " + std::to_string(d.FloatingSoilCount));
        m_TelemetryLine3->SetText("Slope: " + FormatFloat(d.EstimatedSlopeDeg, 1) +
                                  " deg | Cache valid: " + (d.ColumnCacheValid ? "Yes" : "No"));
        break;
    }
    case SimulationMode::Rod:
    {
        const RodDiagnostics d = m_Rod.ComputeDiagnostics();
        m_TelemetryTitle->SetText("Stiff Rod Telemetry (Step " + std::to_string(m_StepCount) + ")");
        m_TelemetryLine1->SetText("Segments: " + std::to_string(d.SegmentCount) +
                                  " | Topology valid: " + (d.TopologyValid ? "Yes" : "No"));
        m_TelemetryLine2->SetText("Max stretch err: " + FormatFloat(d.MaxStretchError, 5) +
                                  " m | Max bend/twist: " + FormatFloat(d.MaxBendTwistError, 4));
        m_TelemetryLine3->SetText("Newton iterations: " + std::to_string(d.LastNewtonIterations) +
                                  " | Residual: " + FormatFloat(d.TotalPotentialResidual, 4));
        break;
    }
    }
}

void FluidPhysicsPanel::SetStatus(const std::string& message)
{
    if (m_StatusLabel)
    {
        m_StatusLabel->SetText(message);
    }
}

} // namespace GameEngine::FluidPhysics
