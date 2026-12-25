#include "ActiveRagdollPanel.h"

#include "Inspectors/InspectorDragHelpers.h"
#include "Logger/Logger.h"
#include "Types/FormatNumber.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/FloatField.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/ScrollView.h"
#include "UI/Controls/Slider.h"
#include "UI/InspectorSection.h"
#include "UndoRedo/UndoRedoService.h"

#include <algorithm>
#include <cstring>

namespace GameEngine::ActiveRagdoll
{
namespace
{

constexpr const char* kBadgeDone = "active-ragdoll-badge-done";
constexpr const char* kBadgeBusy = "active-ragdoll-badge-busy";
constexpr const char* kBadgeAttention = "active-ragdoll-badge-attention";
constexpr const char* kBadgeFailed = "active-ragdoll-badge-failed";

void ClearBadgeClasses(Label* badge)
{
    if (!badge)
        return;
    badge->RemoveClass(kBadgeDone);
    badge->RemoveClass(kBadgeBusy);
    badge->RemoveClass(kBadgeAttention);
    badge->RemoveClass(kBadgeFailed);
}

void ApplyBalanceBadge(Label* badge, BalanceState state)
{
    if (!badge)
        return;
    ClearBadgeClasses(badge);
    badge->SetText(ToString(state));
    switch (state)
    {
    case BalanceState::Balanced:
        badge->AddClass(kBadgeDone);
        break;
    case BalanceState::Recovering:
        badge->AddClass(kBadgeBusy);
        break;
    case BalanceState::DelayedTrip:
        badge->AddClass(kBadgeAttention);
        break;
    case BalanceState::LostSupport:
        badge->AddClass(kBadgeFailed);
        break;
    }
}

void ApplyBracingBadge(Label* badge, BracingMode mode)
{
    if (!badge)
        return;
    ClearBadgeClasses(badge);
    badge->SetText(ToString(mode));
    switch (mode)
    {
    case BracingMode::Inactive:
        break;
    case BracingMode::FloorBrace:
        badge->AddClass(kBadgeAttention);
        break;
    case BracingMode::WallBrace:
        badge->AddClass(kBadgeBusy);
        break;
    }
}

struct FloatParamEditTarget
{
    std::weak_ptr<bool> Alive;
    std::function<float()> Getter;
    std::function<void(float)> Setter;
    std::function<void()> RefreshUi;

    bool IsValid() const
    {
        const auto token = Alive.lock();
        return token && *token;
    }

    static bool Capture(const FloatParamEditTarget& target, Editor::UndoRedoService::SnapshotTarget::Snapshot& bytes)
    {
        if (!target.IsValid())
            return false;
        const float value = target.Getter();
        bytes.resize(sizeof(float));
        std::memcpy(bytes.data(), &value, sizeof(float));
        return true;
    }

    static bool Restore(const FloatParamEditTarget& target, const Editor::UndoRedoService::SnapshotTarget::Snapshot& bytes)
    {
        if (!target.IsValid() || bytes.size() != sizeof(float))
            return false;
        float value = 0.0f;
        std::memcpy(&value, bytes.data(), sizeof(float));
        target.Setter(value);
        return true;
    }

    static void Notify(const FloatParamEditTarget& target, Editor::EditChangeKind /*kind*/)
    {
        if (target.IsValid() && target.RefreshUi)
            target.RefreshUi();
    }
};

} // namespace

ActiveRagdollPanel::ActiveRagdollPanel()
    : Editor::AssetBoundDockPanel("Active Ragdoll", std::string(kAssetSourceAlias), kLayoutAssetPath, kStyleAssetPath),
      m_Alive(std::make_shared<bool>(true))
{
    m_GaitConfig = m_GaitPlanner.GetConfig();
    m_BalanceConfig = m_BalanceController.GetConfig();
    m_BracingConfig = m_BracingSolver.GetConfig();
    ResetSimulation();
}

ActiveRagdollPanel::~ActiveRagdollPanel()
{
    if (m_Alive)
        *m_Alive = false;
}

void ActiveRagdollPanel::OnLayoutBound()
{
    auto* scroll = dynamic_cast<ScrollView*>(FindById("SettingsScroll"_sid));
    auto* content = FindById("SettingsContent"_sid);
    if (!scroll || !content)
    {
        Logger::Log::Error("ActiveRagdollPanel layout requires SettingsScroll and SettingsContent.");
        return;
    }
    scroll->AddContent(scroll->TakeChild(content));

    m_PlayPauseButton = dynamic_cast<Button*>(FindById("PlayPauseButton"_sid));
    m_BalanceBadge = dynamic_cast<Label*>(FindById("BalanceBadge"_sid));
    m_BracingBadge = dynamic_cast<Label*>(FindById("BracingBadge"_sid));
    m_MetricGaitPhase = dynamic_cast<Label*>(FindById("MetricGaitPhase"_sid));
    m_MetricSteppingLimbs = dynamic_cast<Label*>(FindById("MetricSteppingLimbs"_sid));
    m_MetricCaptureOffset = dynamic_cast<Label*>(FindById("MetricCaptureOffset"_sid));
    m_MetricBodyVelocity = dynamic_cast<Label*>(FindById("MetricBodyVelocity"_sid));
    m_MetricBrakingForce = dynamic_cast<Label*>(FindById("MetricBrakingForce"_sid));
    m_MetricHandBlend = dynamic_cast<Label*>(FindById("MetricHandBlend"_sid));
    m_StatusLabel = dynamic_cast<Label*>(FindById("StatusLabel"_sid));

    if (m_PlayPauseButton)
    {
        m_PlayPauseButton->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) {
            m_Paused = !m_Paused;
            m_HasLastTick = false;
            m_PlayPauseButton->SetText(m_Paused ? "Play" : "Pause");
            SetStatus(m_Paused ? "Preview paused." : "Preview running.");
        });
    }
    if (auto* stepButton = FindById("StepButton"_sid))
    {
        stepButton->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) {
            SimulateStep(1.0f / 60.0f);
            SetStatus("Stepped simulation by 16.7 ms.");
        });
    }
    if (auto* resetButton = FindById("ResetButton"_sid))
    {
        resetButton->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) {
            ResetSimulation();
            SetStatus("Reset gait, balance recovery, and fall bracing.");
        });
    }
    if (auto* lightPush = FindById("LightPushButton"_sid))
    {
        lightPush->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) {
            ApplyImpulsePreset(ImpulsePreset::LightPush);
        });
    }
    if (auto* mediumShove = FindById("MediumShoveButton"_sid))
    {
        mediumShove->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) {
            ApplyImpulsePreset(ImpulsePreset::MediumShove);
        });
    }
    if (auto* hardImpact = FindById("HardImpactButton"_sid))
    {
        hardImpact->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) {
            ApplyImpulsePreset(ImpulsePreset::HardImpact);
        });
    }
    if (auto* wallStumble = FindById("WallStumbleButton"_sid))
    {
        wallStumble->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) {
            ApplyImpulsePreset(ImpulsePreset::WallStumble);
        });
    }

    m_FloatBindings.clear();
    BuildGaitSection(FindById("GaitSectionHost"_sid));
    BuildBalanceSection(FindById("BalanceSectionHost"_sid));
    BuildBracingSection(FindById("BracingSectionHost"_sid));

    RefreshTelemetry();
}

void ActiveRagdollPanel::OnPostLayout()
{
    Editor::AssetBoundDockPanel::OnPostLayout();
    if (!IsLayoutBound() || m_Paused)
        return;

    const auto now = std::chrono::steady_clock::now();
    if (!m_HasLastTick)
    {
        m_LastTick = now;
        m_HasLastTick = true;
        return;
    }

    const float elapsed = std::chrono::duration<float>(now - m_LastTick).count();
    m_LastTick = now;
    if (elapsed > 0.0f)
        SimulateStep(std::min(elapsed, 0.05f));
}

void ActiveRagdollPanel::BuildGaitSection(UIElement* host)
{
    if (!host)
        return;
    auto section = std::make_unique<InspectorSection>("Procedural Gait");
    section->SetShowEnabledToggle(false);
    UIElement* body = section->GetContentRoot();

    auto applyGait = [this] { m_GaitPlanner.Configure(m_GaitConfig); };
    AddEditableFloatRow(body, "Step Trigger", 0.08f, 0.80f, m_GaitConfig.StepTriggerDistance,
                        "Distance from rest foothold before triggering a swing step.", "m",
                        [this] { return m_GaitConfig.StepTriggerDistance; },
                        [this, applyGait](float v) { m_GaitConfig.StepTriggerDistance = v; applyGait(); },
                        [this] { SyncAllParameterControls(); });
    AddEditableFloatRow(body, "Step Height", 0.02f, 0.45f, m_GaitConfig.StepHeight,
                        "Peak parabolic swing arc clearance above the ground surface.", "m",
                        [this] { return m_GaitConfig.StepHeight; },
                        [this, applyGait](float v) { m_GaitConfig.StepHeight = v; applyGait(); },
                        [this] { SyncAllParameterControls(); });
    AddEditableFloatRow(body, "Step Duration", 0.10f, 0.80f, m_GaitConfig.StepDuration,
                        "Base time to complete a single limb swing arc.", "s",
                        [this] { return m_GaitConfig.StepDuration; },
                        [this, applyGait](float v) { m_GaitConfig.StepDuration = v; applyGait(); },
                        [this] { SyncAllParameterControls(); });
    AddEditableFloatRow(body, "Stride Length", 0.15f, 1.40f, m_GaitConfig.StrideLength,
                        "Forward predictive lead scaling for landing footholds.", "m",
                        [this] { return m_GaitConfig.StrideLength; },
                        [this, applyGait](float v) { m_GaitConfig.StrideLength = v; applyGait(); },
                        [this] { SyncAllParameterControls(); });
    AddEditableFloatRow(body, "Hip Bob", 0.0f, 0.15f, m_GaitConfig.HipBobAmplitude,
                        "Vertical pelvis oscillation synced to stride cadence.", "m",
                        [this] { return m_GaitConfig.HipBobAmplitude; },
                        [this, applyGait](float v) { m_GaitConfig.HipBobAmplitude = v; applyGait(); },
                        [this] { SyncAllParameterControls(); });
    AddEditableFloatRow(body, "Hip Sway", 0.0f, 0.15f, m_GaitConfig.HipSwayAmplitude,
                        "Lateral pelvis weight shift toward planted support limbs.", "m",
                        [this] { return m_GaitConfig.HipSwayAmplitude; },
                        [this, applyGait](float v) { m_GaitConfig.HipSwayAmplitude = v; applyGait(); },
                        [this] { SyncAllParameterControls(); });
    AddEditableFloatRow(body, "Max Slope", 0.0f, 70.0f, m_GaitConfig.MaxSlopeDegrees,
                        "Maximum clamped terrain slope adaptation angle.", "deg",
                        [this] { return m_GaitConfig.MaxSlopeDegrees; },
                        [this, applyGait](float v) { m_GaitConfig.MaxSlopeDegrees = v; applyGait(); },
                        [this] { SyncAllParameterControls(); });

    host->AddChild(std::move(section));
}

void ActiveRagdollPanel::BuildBalanceSection(UIElement* host)
{
    if (!host)
        return;
    auto section = std::make_unique<InspectorSection>("Balance Recovery");
    section->SetShowEnabledToggle(false);
    UIElement* body = section->GetContentRoot();

    auto applyBalance = [this] { m_BalanceController.Configure(m_BalanceConfig); };
    AddEditableFloatRow(body, "Body Mass", 20.0f, 180.0f, m_BalanceConfig.MassKg,
                        "Effective character mass used to convert contact impulses to velocity.", "kg",
                        [this] { return m_BalanceConfig.MassKg; },
                        [this, applyBalance](float v) { m_BalanceConfig.MassKg = v; applyBalance(); },
                        [this] { SyncAllParameterControls(); });
    AddEditableFloatRow(body, "Recover Margin", 0.10f, 1.50f, m_BalanceConfig.RecoverableCaptureMargin,
                        "Capture point offset outside support that remains recoverable by stepping.", "m",
                        [this] { return m_BalanceConfig.RecoverableCaptureMargin; },
                        [this, applyBalance](float v) { m_BalanceConfig.RecoverableCaptureMargin = v; applyBalance(); },
                        [this] { SyncAllParameterControls(); });
    AddEditableFloatRow(body, "Trip Margin", 0.40f, 3.00f, m_BalanceConfig.TripCaptureMargin,
                        "Capture point offset beyond which support is immediately lost.", "m",
                        [this] { return m_BalanceConfig.TripCaptureMargin; },
                        [this, applyBalance](float v) { m_BalanceConfig.TripCaptureMargin = v; applyBalance(); },
                        [this] { SyncAllParameterControls(); });
    AddEditableFloatRow(body, "Trip Delay", 0.05f, 1.00f, m_BalanceConfig.TripDelaySeconds,
                        "Time spent in DelayedTrip before escalating to LostSupport.", "s",
                        [this] { return m_BalanceConfig.TripDelaySeconds; },
                        [this, applyBalance](float v) { m_BalanceConfig.TripDelaySeconds = v; applyBalance(); },
                        [this] { SyncAllParameterControls(); });
    AddEditableFloatRow(body, "Velocity Decay", 0.50f, 8.00f, m_BalanceConfig.VelocityDecayRate,
                        "Exponential damping rate applied to residual disturbance velocity.", "1/s",
                        [this] { return m_BalanceConfig.VelocityDecayRate; },
                        [this, applyBalance](float v) { m_BalanceConfig.VelocityDecayRate = v; applyBalance(); },
                        [this] { SyncAllParameterControls(); });
    AddEditableFloatRow(body, "Foot Chase Rate", 1.0f, 20.0f, m_BalanceConfig.FootChaseRate,
                        "Responsiveness with which feet chase the decaying capture point.", "1/s",
                        [this] { return m_BalanceConfig.FootChaseRate; },
                        [this, applyBalance](float v) { m_BalanceConfig.FootChaseRate = v; applyBalance(); },
                        [this] { SyncAllParameterControls(); });

    host->AddChild(std::move(section));
}

void ActiveRagdollPanel::BuildBracingSection(UIElement* host)
{
    if (!host)
        return;
    auto section = std::make_unique<InspectorSection>("Protective Fall Bracing");
    section->SetShowEnabledToggle(false);
    UIElement* body = section->GetContentRoot();

    auto applyBracing = [this] { m_BracingSolver.Configure(m_BracingConfig); };
    AddEditableFloatRow(body, "Arm Reach", 0.30f, 1.10f, m_BracingConfig.ArmReachLength,
                        "Maximum world-space reach distance from each shoulder to wrist target.", "m",
                        [this] { return m_BracingConfig.ArmReachLength; },
                        [this, applyBracing](float v) { m_BracingConfig.ArmReachLength = v; applyBracing(); },
                        [this] { SyncAllParameterControls(); });
    AddEditableFloatRow(body, "Wrist Activation", 0.10f, 0.80f, m_BracingConfig.WristActivationDistance,
                        "Proximity threshold from wrist to wall or floor where braking engages.", "m",
                        [this] { return m_BracingConfig.WristActivationDistance; },
                        [this, applyBracing](float v) { m_BracingConfig.WristActivationDistance = v; applyBracing(); },
                        [this] { SyncAllParameterControls(); });
    AddEditableFloatRow(body, "Max Brake Force", 50.0f, 1200.0f, m_BracingConfig.MaxBrakingForce,
                        "Peak resistive braking force emitted along the contact surface normal.", "N",
                        [this] { return m_BracingConfig.MaxBrakingForce; },
                        [this, applyBracing](float v) { m_BracingConfig.MaxBrakingForce = v; applyBracing(); },
                        [this] { SyncAllParameterControls(); });
    AddEditableFloatRow(body, "Motor Gain", 2.0f, 30.0f, m_BracingConfig.VelocityMotorGain,
                        "Proportional velocity-motor gain driving arms toward bracing targets.", "1/s",
                        [this] { return m_BracingConfig.VelocityMotorGain; },
                        [this, applyBracing](float v) { m_BracingConfig.VelocityMotorGain = v; applyBracing(); },
                        [this] { SyncAllParameterControls(); });
    AddEditableFloatRow(body, "Hand Flatten", 1.0f, 25.0f, m_BracingConfig.HandFlattenSpeed,
                        "Blend speed opening palms flat toward the wall or floor normal.", "1/s",
                        [this] { return m_BracingConfig.HandFlattenSpeed; },
                        [this, applyBracing](float v) { m_BracingConfig.HandFlattenSpeed = v; applyBracing(); },
                        [this] { SyncAllParameterControls(); });

    host->AddChild(std::move(section));
}

void ActiveRagdollPanel::AddEditableFloatRow(UIElement* parent,
                                             const std::string& label,
                                             float minValue,
                                             float maxValue,
                                             float defaultValue,
                                             const char* tooltip,
                                             const char* unit,
                                             std::function<float()> getter,
                                             std::function<void(float)> setter,
                                             std::function<void()> onApplied)
{
    auto edit = std::make_shared<Editor::UndoRedoService::InteractiveEdit>();
    const FloatParamEditTarget target{m_Alive, getter, setter, onApplied};

    auto apply = [this, target, edit, label](float value, bool commit) {
        if (!m_Undo)
        {
            target.Setter(value);
            return;
        }
        if (!*edit)
        {
            *edit = m_Undo->BeginInteractiveEdit(
                "Change " + label,
                Editor::UndoRedoService::SnapshotTarget(target,
                                                        FloatParamEditTarget::Capture,
                                                        FloatParamEditTarget::Restore,
                                                        FloatParamEditTarget::Notify));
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
            *edit = Editor::UndoRedoService::InteractiveEdit{};
        }
        else
        {
            edit->Preview([target, value] { target.Setter(value); });
        }
    };

    const auto row = InspectorDrag::AddFloatSliderRow(
        parent, label, getter(), minValue, maxValue,
        [apply](float v) { apply(v, false); },
        [apply](float v) { apply(v, true); },
        tooltip, unit);
    InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, defaultValue);
    m_FloatBindings.push_back(FloatBinding{row.Slider, row.ValueField, std::move(getter)});
}

void ActiveRagdollPanel::SyncAllParameterControls()
{
    for (const FloatBinding& binding : m_FloatBindings)
    {
        if (!binding.ReadValue)
            continue;
        const float value = binding.ReadValue();
        if (binding.SliderControl)
            binding.SliderControl->SetValueWithoutNotify(value);
        if (binding.FieldControl)
            binding.FieldControl->SetValueWithoutNotify(value);
    }
}

void ActiveRagdollPanel::ResetSimulation()
{
    m_RootPosition = Mathematics::Vector3(0.0f, 0.0f, 0.0f);
    m_PreviewVelocity = Mathematics::Vector3(0.0f, 0.0f, 1.15f);
    m_PreviewWall = SurfacePlane{};
    m_WallActive = false;
    m_PreviewTime = 0.0f;

    m_GaitPlanner.Configure(m_GaitConfig);
    m_GaitPlanner.Reset(m_RootPosition, Mathematics::Quaternion::Identity());

    m_BalanceController.Configure(m_BalanceConfig);
    m_BalanceController.Reset(Mathematics::Vector3(0.0f, m_BalanceConfig.CenterOfMassHeight, 0.0f),
                              Mathematics::Vector3(-m_BalanceConfig.StanceWidthHalf, 0.0f, 0.0f),
                              Mathematics::Vector3(m_BalanceConfig.StanceWidthHalf, 0.0f, 0.0f));

    m_BracingSolver.Configure(m_BracingConfig);
    m_BracingSolver.Reset();

    RefreshTelemetry();
}

void ActiveRagdollPanel::ApplyImpulsePreset(ImpulsePreset preset)
{
    const auto& snapshot = m_BalanceController.GetSnapshot();
    m_WallActive = false;
    m_PreviewWall = SurfacePlane{};

    switch (preset)
    {
    case ImpulsePreset::LightPush:
        m_BalanceController.ApplyImpulse(
            ContactImpulse{snapshot.CenterOfMass, Mathematics::Vector3(0.0f, 0.0f, 120.0f)});
        SetStatus("Applied light push (120 N*s) — expecting recovery.");
        break;
    case ImpulsePreset::MediumShove:
        m_BalanceController.ApplyImpulse(
            ContactImpulse{snapshot.CenterOfMass, Mathematics::Vector3(0.0f, 0.0f, 280.0f)});
        SetStatus("Applied medium shove (280 N*s) — triggering delayed trip.");
        break;
    case ImpulsePreset::HardImpact:
        m_BalanceController.ApplyImpulse(
            ContactImpulse{snapshot.CenterOfMass, Mathematics::Vector3(0.0f, 0.0f, 520.0f)});
        SetStatus("Applied hard impact (520 N*s) — lost support, floor brace engaged.");
        break;
    case ImpulsePreset::WallStumble:
        m_WallActive = true;
        m_PreviewWall = SurfacePlane{
            snapshot.CenterOfMass + Mathematics::Vector3(0.0f, 0.0f, 0.45f),
            Mathematics::Vector3(0.0f, 0.0f, -1.0f),
            true};
        m_BalanceController.ApplyImpulse(
            ContactImpulse{snapshot.CenterOfMass, Mathematics::Vector3(0.0f, 0.0f, 220.0f)});
        SetStatus("Placed wall plane ahead and applied forward stumble impulse.");
        break;
    }

    RefreshTelemetry();
}

void ActiveRagdollPanel::SimulateStep(float deltaSeconds)
{
    if (deltaSeconds <= 0.0f)
        return;

    m_PreviewTime += deltaSeconds;
    m_RootPosition = m_RootPosition + m_PreviewVelocity * deltaSeconds;
    m_GaitPlanner.Update(deltaSeconds, m_RootPosition, Mathematics::Quaternion::Identity(), m_PreviewVelocity);

    const BalanceSnapshot& balance = m_BalanceController.Update(deltaSeconds);

    FallBracingInput braceInput;
    braceInput.PelvisPosition = balance.CenterOfMass;
    braceInput.BodyVelocity = balance.BodyVelocity;
    braceInput.HasLostSupport = balance.State == BalanceState::LostSupport;
    braceInput.IsStumbling = balance.State == BalanceState::DelayedTrip || m_WallActive;
    braceInput.InstabilityFactor = balance.InstabilityFactor;
    braceInput.FloorPlane = SurfacePlane{Mathematics::Vector3(0.0f, 0.0f, 0.0f),
                                         Mathematics::Vector3(0.0f, 1.0f, 0.0f), true};
    braceInput.WallPlane = m_PreviewWall;

    const Mathematics::Vector3 leftShoulder = balance.CenterOfMass + Mathematics::Vector3(-0.20f, 0.36f, 0.0f);
    const Mathematics::Vector3 rightShoulder = balance.CenterOfMass + Mathematics::Vector3(0.20f, 0.36f, 0.0f);
    const float wristOffsetZ = m_WallActive ? 0.30f : 0.12f;
    const float wristOffsetY = balance.State == BalanceState::LostSupport ? -0.35f : -0.15f;

    braceInput.LeftArm = ArmBracingInput{
        leftShoulder,
        leftShoulder + Mathematics::Vector3(-0.08f, wristOffsetY, wristOffsetZ),
        balance.BodyVelocity};
    braceInput.RightArm = ArmBracingInput{
        rightShoulder,
        rightShoulder + Mathematics::Vector3(0.08f, wristOffsetY, wristOffsetZ),
        balance.BodyVelocity};

    m_BracingSolver.Solve(deltaSeconds, braceInput);
    RefreshTelemetry();
}

void ActiveRagdollPanel::RefreshTelemetry()
{
    const GaitOutput& gait = m_GaitPlanner.GetOutput();
    const BalanceSnapshot& balance = m_BalanceController.GetSnapshot();
    const FallBracingOutput& bracing = m_BracingSolver.GetOutput();

    ApplyBalanceBadge(m_BalanceBadge, balance.State);
    ApplyBracingBadge(m_BracingBadge, bracing.ActiveMode);

    if (m_MetricGaitPhase)
        m_MetricGaitPhase->SetText(FormatFixed(gait.GaitPhase, 2));
    if (m_MetricSteppingLimbs)
        m_MetricSteppingLimbs->SetText(std::to_string(gait.ActiveSteppingLimbs));
    if (m_MetricCaptureOffset)
        m_MetricCaptureOffset->SetText(FormatFixed(balance.CaptureDistanceOutsideSupport, 2) + " m");
    if (m_MetricBodyVelocity)
        m_MetricBodyVelocity->SetText(FormatFixed(balance.BodyVelocity.Length(), 2) + " m/s");
    if (m_MetricBrakingForce)
    {
        const float peakForce =
            std::max(bracing.LeftArm.BrakingForce.Length(), bracing.RightArm.BrakingForce.Length());
        m_MetricBrakingForce->SetText(FormatFixed(peakForce, 1) + " N");
    }
    if (m_MetricHandBlend)
    {
        m_MetricHandBlend->SetText(FormatFixed(bracing.LeftArm.HandOpenBlend, 2) + " / " +
                                   FormatFixed(bracing.RightArm.HandOpenBlend, 2));
    }
}

void ActiveRagdollPanel::SetStatus(const std::string& message)
{
    if (m_StatusLabel)
        m_StatusLabel->SetText(message);
}

} // namespace GameEngine::ActiveRagdoll
