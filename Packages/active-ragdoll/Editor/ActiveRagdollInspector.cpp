#include "ActiveRagdollInspector.h"

#include "ActiveRagdollComponent.h"
#include "BalanceRecovery.h"
#include "FallBracing.h"
#include "ProceduralGait.h"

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
#include "UI/Controls/Toggle.h"
#include "UndoRedo/UndoRedoService.h"

#include <algorithm>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::ActiveRagdoll
{
namespace
{

using Comp = Components::ActiveRagdoll;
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

    const std::string fullKey = "ActiveRagdoll/" + std::string(key);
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

struct PreviewMetrics
{
    BalanceState Balance = BalanceState::Balanced;
    BracingMode Bracing = BracingMode::Inactive;
    float GaitPhase = 0.0f;
    int SteppingLimbs = 0;
    float CaptureOffset = 0.0f;
    float BodySpeed = 0.0f;
    float PeakBrakingForce = 0.0f;
    float LeftHandOpen = 0.0f;
    float RightHandOpen = 0.0f;
};

PreviewMetrics ComputePreviewMetrics(const Comp& comp)
{
    GaitConfig gaitCfg;
    gaitCfg.StepTriggerDistance = comp.StepTriggerDistance;
    gaitCfg.StepHeight = comp.StepHeight;
    gaitCfg.StepDuration = comp.StepDuration;
    gaitCfg.StrideLength = comp.StrideLength;
    gaitCfg.StanceWidth = comp.StanceWidth;
    gaitCfg.HipHeight = comp.HipHeight;
    gaitCfg.HipBobAmplitude = comp.HipBobAmplitude;
    gaitCfg.HipSwayAmplitude = comp.HipSwayAmplitude;
    gaitCfg.MaxSlopeDegrees = comp.MaxSlopeDegrees;

    BalanceConfig balCfg;
    balCfg.MassKg = comp.MassKg;
    balCfg.CenterOfMassHeight = comp.CenterOfMassHeight;
    balCfg.StanceWidthHalf = comp.StanceWidthHalf;
    balCfg.RecoverableCaptureMargin = comp.RecoverableCaptureMargin;
    balCfg.TripCaptureMargin = comp.TripCaptureMargin;
    balCfg.TripDelaySeconds = comp.TripDelaySeconds;
    balCfg.VelocityDecayRate = comp.VelocityDecayRate;
    balCfg.FootChaseRate = comp.FootChaseRate;

    FallBracingConfig braceCfg;
    braceCfg.ArmReachLength = comp.ArmReachLength;
    braceCfg.WristActivationDistance = comp.WristActivationDistance;
    braceCfg.MaxBrakingForce = comp.MaxBrakingForce;
    braceCfg.VelocityMotorGain = comp.VelocityMotorGain;
    braceCfg.HandFlattenSpeed = comp.HandFlattenSpeed;

    ProceduralGaitPlanner gait(gaitCfg);
    if (comp.RigMode == Components::ActiveRagdollRigMode::Quadruped)
        gait.InitializeQuadruped(0.55f);
    else
        gait.InitializeBiped();
    Mathematics::Vector3 rootPos(0.0f, 0.0f, 0.0f);
    const Mathematics::Vector3 walkVel(0.0f, 0.0f, std::max(0.0f, comp.PreviewWalkSpeed));
    gait.Reset(rootPos, Mathematics::Quaternion::Identity());

    BalanceRecoveryController balance(balCfg);
    balance.Reset(Mathematics::Vector3(0.0f, balCfg.CenterOfMassHeight, 0.0f),
                  Mathematics::Vector3(-balCfg.StanceWidthHalf, 0.0f, 0.0f),
                  Mathematics::Vector3(balCfg.StanceWidthHalf, 0.0f, 0.0f));

    FallBracingSolver bracing(braceCfg);
    bracing.Reset();

    SurfacePlane wall{};
    bool wallActive = false;
    const Mathematics::Vector3 com0 = balance.GetSnapshot().CenterOfMass;
    switch (comp.PreviewImpulse)
    {
    case Components::ActiveRagdollImpulsePreset::LightPush:
        balance.ApplyImpulse(ContactImpulse{com0, Mathematics::Vector3(0.0f, 0.0f, 120.0f)});
        break;
    case Components::ActiveRagdollImpulsePreset::MediumShove:
        balance.ApplyImpulse(ContactImpulse{com0, Mathematics::Vector3(0.0f, 0.0f, 280.0f)});
        break;
    case Components::ActiveRagdollImpulsePreset::HardImpact:
        balance.ApplyImpulse(ContactImpulse{com0, Mathematics::Vector3(0.0f, 0.0f, 520.0f)});
        break;
    case Components::ActiveRagdollImpulsePreset::WallStumble:
        wallActive = true;
        wall = SurfacePlane{com0 + Mathematics::Vector3(0.0f, 0.0f, 0.45f),
                            Mathematics::Vector3(0.0f, 0.0f, -1.0f), true};
        balance.ApplyImpulse(ContactImpulse{com0, Mathematics::Vector3(0.0f, 0.0f, 220.0f)});
        break;
    }

    constexpr float kDt = 1.0f / 60.0f;
    for (int i = 0; i < 12; ++i)
    {
        rootPos = rootPos + walkVel * kDt;
        gait.Update(kDt, rootPos, Mathematics::Quaternion::Identity(), walkVel);
        const BalanceSnapshot& bal = balance.Update(kDt);

        FallBracingInput input;
        input.PelvisPosition = bal.CenterOfMass;
        input.BodyVelocity = bal.BodyVelocity;
        input.HasLostSupport = bal.State == BalanceState::LostSupport;
        input.IsStumbling = bal.State == BalanceState::DelayedTrip || wallActive;
        input.InstabilityFactor = bal.InstabilityFactor;
        input.FloorPlane = SurfacePlane{Mathematics::Vector3(0.0f, 0.0f, 0.0f),
                                        Mathematics::Vector3(0.0f, 1.0f, 0.0f), true};
        input.WallPlane = wall;

        const Mathematics::Vector3 leftShoulder = bal.CenterOfMass + Mathematics::Vector3(-0.20f, 0.36f, 0.0f);
        const Mathematics::Vector3 rightShoulder = bal.CenterOfMass + Mathematics::Vector3(0.20f, 0.36f, 0.0f);
        const float wristZ = wallActive ? 0.30f : 0.12f;
        const float wristY = bal.State == BalanceState::LostSupport ? -0.35f : -0.15f;
        input.LeftArm = ArmBracingInput{leftShoulder, leftShoulder + Mathematics::Vector3(-0.08f, wristY, wristZ),
                                        bal.BodyVelocity};
        input.RightArm = ArmBracingInput{rightShoulder, rightShoulder + Mathematics::Vector3(0.08f, wristY, wristZ),
                                         bal.BodyVelocity};
        bracing.Solve(kDt, input);
    }

    const GaitOutput& gOut = gait.GetOutput();
    const BalanceSnapshot& bOut = balance.GetSnapshot();
    const FallBracingOutput& fOut = bracing.GetOutput();

    PreviewMetrics m;
    m.Balance = bOut.State;
    m.Bracing = fOut.ActiveMode;
    m.GaitPhase = gOut.GaitPhase;
    m.SteppingLimbs = gOut.ActiveSteppingLimbs;
    m.CaptureOffset = bOut.CaptureDistanceOutsideSupport;
    m.BodySpeed = bOut.BodyVelocity.Length();
    m.PeakBrakingForce = std::max(fOut.LeftArm.BrakingForce.Length(), fOut.RightArm.BrakingForce.Length());
    m.LeftHandOpen = fOut.LeftArm.HandOpenBlend;
    m.RightHandOpen = fOut.RightArm.HandOpenBlend;
    return m;
}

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
        const Comp* existing = world->GetComponent<Comp>(ctx.Entity);
        if (!existing)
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

void BuildActiveRagdollInspector(const InspectorContext& ctx)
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
        Label* Balance = nullptr;
        Label* Bracing = nullptr;
        Label* GaitPhase = nullptr;
        Label* SteppingLimbs = nullptr;
        Label* CaptureOffset = nullptr;
        Label* BodyVelocity = nullptr;
        Label* BrakingForce = nullptr;
        Label* HandBlend = nullptr;
    };
    auto labels = std::make_shared<ReadoutLabels>();

    auto refreshReadout = [ctx, labels]() {
        ECS::World* w = ResolveWorld(ctx);
        if (!w || !ctx.Entity.IsValid() || !w->IsValid(ctx.Entity))
            return;
        const Comp* current = w->GetComponent<Comp>(ctx.Entity);
        if (!current)
            return;
        const PreviewMetrics m = ComputePreviewMetrics(*current);
        if (labels->Balance)
            labels->Balance->SetText(ToString(m.Balance));
        if (labels->Bracing)
            labels->Bracing->SetText(ToString(m.Bracing));
        if (labels->GaitPhase)
            labels->GaitPhase->SetText(FormatFixed(m.GaitPhase, 2));
        if (labels->SteppingLimbs)
            labels->SteppingLimbs->SetText(std::to_string(m.SteppingLimbs));
        if (labels->CaptureOffset)
            labels->CaptureOffset->SetText(FormatFixed(m.CaptureOffset, 2) + " m");
        if (labels->BodyVelocity)
            labels->BodyVelocity->SetText(FormatFixed(m.BodySpeed, 2) + " m/s");
        if (labels->BrakingForce)
            labels->BrakingForce->SetText(FormatFixed(m.PeakBrakingForce, 1) + " N");
        if (labels->HandBlend)
            labels->HandBlend->SetText(FormatFixed(m.LeftHandOpen, 2) + " / " + FormatFixed(m.RightHandOpen, 2));
    };

    // Core settings
    {
        InspectorDrag::AddToggleRow(
            ctx.Parent, "Enabled", comp.Enabled,
            [ctx, refreshReadout](bool v) {
                ApplyImmediateChange(ctx, "Toggle Active Ragdoll",
                                     [v](Comp& c) { c.Enabled = v; }, refreshReadout);
            },
            "Enable or disable procedural active ragdoll control on this entity.");

        const std::vector<Dropdown::Option> rigOptions = {
            {"0", "Biped (2 limbs)"},
            {"1", "Quadruped (4 limbs)"},
        };
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                ctx.Parent, "Rig Mode", rigOptions, static_cast<int>(comp.RigMode),
                "Limb layout used for procedural gait planning."))
        {
            dd->SetOnValueChanged([ctx, refreshReadout](const std::string& val) {
                const auto mode = (val == "1") ? Components::ActiveRagdollRigMode::Quadruped
                                               : Components::ActiveRagdollRigMode::Biped;
                ApplyImmediateChange(ctx, "Change Rig Mode",
                                     [mode](Comp& c) { c.RigMode = mode; }, refreshReadout);
            });
        }

        const std::vector<Dropdown::Option> impulseOptions = {
            {"0", "Light Push (120 N*s)"},
            {"1", "Medium Shove (280 N*s)"},
            {"2", "Hard Impact (520 N*s)"},
            {"3", "Wall Stumble (220 N*s)"},
        };
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                ctx.Parent, "Preview Impulse", impulseOptions, static_cast<int>(comp.PreviewImpulse),
                "Test impulse preset evaluated in the solver preview readout."))
        {
            dd->SetOnValueChanged([ctx, refreshReadout](const std::string& val) {
                int idx = 0;
                if (val == "1") idx = 1;
                else if (val == "2") idx = 2;
                else if (val == "3") idx = 3;
                const auto preset = static_cast<Components::ActiveRagdollImpulsePreset>(idx);
                ApplyImmediateChange(ctx, "Change Preview Impulse",
                                     [preset](Comp& c) { c.PreviewImpulse = preset; }, refreshReadout);
            });
        }

        AddFloatSlider(ctx.Parent, ctx, "Walk Speed", comp.PreviewWalkSpeed, 0.0f, 4.0f, 1.15f,
                       "Forward velocity sampled by the gait preview.", "m/s",
                       [](Comp& c, float v) { c.PreviewWalkSpeed = v; }, refreshReadout);
    }

    // Procedural Gait
    if (Foldout* sec = AddNativeSection(ctx.Parent, "gait", "Procedural Gait", true))
    {
        UIElement* body = sec->GetContentContainer();
        AddFloatSlider(body, ctx, "Step Trigger", comp.StepTriggerDistance, 0.08f, 0.80f, 0.28f,
                       "Distance from rest foothold before triggering a swing step.", "m",
                       [](Comp& c, float v) { c.StepTriggerDistance = v; }, refreshReadout);
        AddFloatSlider(body, ctx, "Step Height", comp.StepHeight, 0.02f, 0.45f, 0.14f,
                       "Peak parabolic swing arc clearance above the ground surface.", "m",
                       [](Comp& c, float v) { c.StepHeight = v; }, refreshReadout);
        AddFloatSlider(body, ctx, "Step Duration", comp.StepDuration, 0.10f, 0.80f, 0.28f,
                       "Base time to complete a single limb swing arc.", "s",
                       [](Comp& c, float v) { c.StepDuration = v; }, refreshReadout);
        AddFloatSlider(body, ctx, "Stride Length", comp.StrideLength, 0.15f, 1.40f, 0.52f,
                       "Forward predictive lead scaling for landing footholds.", "m",
                       [](Comp& c, float v) { c.StrideLength = v; }, refreshReadout);
        AddFloatSlider(body, ctx, "Stance Width", comp.StanceWidth, 0.08f, 0.60f, 0.22f,
                       "Lateral spacing between rest footholds.", "m",
                       [](Comp& c, float v) { c.StanceWidth = v; }, refreshReadout);
        AddFloatSlider(body, ctx, "Hip Height", comp.HipHeight, 0.40f, 1.80f, 0.92f,
                       "Nominal pelvis height above ground.", "m",
                       [](Comp& c, float v) { c.HipHeight = v; }, refreshReadout);
        AddFloatSlider(body, ctx, "Hip Bob", comp.HipBobAmplitude, 0.0f, 0.15f, 0.035f,
                       "Vertical pelvis oscillation synced to stride cadence.", "m",
                       [](Comp& c, float v) { c.HipBobAmplitude = v; }, refreshReadout);
        AddFloatSlider(body, ctx, "Hip Sway", comp.HipSwayAmplitude, 0.0f, 0.15f, 0.028f,
                       "Lateral pelvis weight shift toward planted support limbs.", "m",
                       [](Comp& c, float v) { c.HipSwayAmplitude = v; }, refreshReadout);
        AddFloatSlider(body, ctx, "Max Slope", comp.MaxSlopeDegrees, 0.0f, 70.0f, 45.0f,
                       "Maximum clamped terrain slope adaptation angle.", "deg",
                       [](Comp& c, float v) { c.MaxSlopeDegrees = v; }, refreshReadout);
    }

    // Balance Recovery
    if (Foldout* sec = AddNativeSection(ctx.Parent, "balance", "Balance Recovery", true))
    {
        UIElement* body = sec->GetContentContainer();
        AddFloatSlider(body, ctx, "Body Mass", comp.MassKg, 20.0f, 180.0f, 75.0f,
                       "Effective character mass used to convert contact impulses to velocity.", "kg",
                       [](Comp& c, float v) { c.MassKg = v; }, refreshReadout);
        AddFloatSlider(body, ctx, "CoM Height", comp.CenterOfMassHeight, 0.40f, 2.00f, 1.0f,
                       "Center-of-mass height used for capture-point extrapolation.", "m",
                       [](Comp& c, float v) { c.CenterOfMassHeight = v; }, refreshReadout);
        AddFloatSlider(body, ctx, "Stance Half Width", comp.StanceWidthHalf, 0.08f, 0.50f, 0.18f,
                       "Half width of the resting support stance.", "m",
                       [](Comp& c, float v) { c.StanceWidthHalf = v; }, refreshReadout);
        AddFloatSlider(body, ctx, "Recover Margin", comp.RecoverableCaptureMargin, 0.10f, 1.50f, 0.60f,
                       "Capture point offset outside support that remains recoverable by stepping.", "m",
                       [](Comp& c, float v) { c.RecoverableCaptureMargin = v; }, refreshReadout);
        AddFloatSlider(body, ctx, "Trip Margin", comp.TripCaptureMargin, 0.40f, 3.00f, 1.35f,
                       "Capture point offset beyond which support is immediately lost.", "m",
                       [](Comp& c, float v) { c.TripCaptureMargin = v; }, refreshReadout);
        AddFloatSlider(body, ctx, "Trip Delay", comp.TripDelaySeconds, 0.05f, 1.00f, 0.28f,
                       "Time spent in DelayedTrip before escalating to LostSupport.", "s",
                       [](Comp& c, float v) { c.TripDelaySeconds = v; }, refreshReadout);
        AddFloatSlider(body, ctx, "Velocity Decay", comp.VelocityDecayRate, 0.50f, 8.00f, 2.8f,
                       "Exponential damping rate applied to residual disturbance velocity.", "1/s",
                       [](Comp& c, float v) { c.VelocityDecayRate = v; }, refreshReadout);
        AddFloatSlider(body, ctx, "Foot Chase Rate", comp.FootChaseRate, 1.0f, 20.0f, 9.0f,
                       "Responsiveness with which feet chase the decaying capture point.", "1/s",
                       [](Comp& c, float v) { c.FootChaseRate = v; }, refreshReadout);
    }

    // Protective Fall Bracing
    if (Foldout* sec = AddNativeSection(ctx.Parent, "bracing", "Protective Fall Bracing", false))
    {
        UIElement* body = sec->GetContentContainer();
        AddFloatSlider(body, ctx, "Arm Reach", comp.ArmReachLength, 0.30f, 1.10f, 0.62f,
                       "Maximum world-space reach distance from each shoulder to wrist target.", "m",
                       [](Comp& c, float v) { c.ArmReachLength = v; }, refreshReadout);
        AddFloatSlider(body, ctx, "Wrist Activation", comp.WristActivationDistance, 0.10f, 0.80f, 0.35f,
                       "Proximity threshold from wrist to wall or floor where braking engages.", "m",
                       [](Comp& c, float v) { c.WristActivationDistance = v; }, refreshReadout);
        AddFloatSlider(body, ctx, "Max Brake Force", comp.MaxBrakingForce, 50.0f, 1200.0f, 450.0f,
                       "Peak resistive braking force emitted along the contact surface normal.", "N",
                       [](Comp& c, float v) { c.MaxBrakingForce = v; }, refreshReadout);
        AddFloatSlider(body, ctx, "Motor Gain", comp.VelocityMotorGain, 2.0f, 30.0f, 14.0f,
                       "Proportional velocity-motor gain driving arms toward bracing targets.", "1/s",
                       [](Comp& c, float v) { c.VelocityMotorGain = v; }, refreshReadout);
        AddFloatSlider(body, ctx, "Hand Flatten", comp.HandFlattenSpeed, 1.0f, 25.0f, 10.0f,
                       "Blend speed opening palms flat toward the wall or floor normal.", "1/s",
                       [](Comp& c, float v) { c.HandFlattenSpeed = v; }, refreshReadout);
    }

    // Solver preview readout (read-only)
    if (Foldout* sec = AddNativeSection(ctx.Parent, "preview", "Solver Preview (12 ticks)", true))
    {
        UIElement* body = sec->GetContentContainer();
        labels->Balance = InspectorUI::AddReadoutRow(body, "Balance State", nullptr, "Balanced", nullptr);
        labels->Bracing = InspectorUI::AddReadoutRow(body, "Bracing Mode", nullptr, "Inactive", nullptr);
        labels->GaitPhase = InspectorUI::AddReadoutRow(body, "Gait Phase", nullptr, "0.00", nullptr);
        labels->SteppingLimbs = InspectorUI::AddReadoutRow(body, "Stepping Limbs", nullptr, "0", nullptr);
        labels->CaptureOffset = InspectorUI::AddReadoutRow(body, "Capture Offset", nullptr, "0.00 m", nullptr);
        labels->BodyVelocity = InspectorUI::AddReadoutRow(body, "Body Velocity", nullptr, "0.00 m/s", nullptr);
        labels->BrakingForce = InspectorUI::AddReadoutRow(body, "Peak Braking", nullptr, "0.0 N", nullptr);
        labels->HandBlend = InspectorUI::AddReadoutRow(body, "Hand Open (L / R)", nullptr, "0.00 / 0.00", nullptr);
        refreshReadout();
    }

    InspectorUI::AddActionButton(
        ctx.Parent, "active-ragdoll-reset-row", "Reset Defaults",
        [ctx, refreshReadout] {
            ApplyImmediateChange(ctx, "Reset Active Ragdoll Defaults",
                                 [](Comp& c) { c = Comp{}; }, refreshReadout);
            if (ctx.RequestInspectorRefresh)
                ctx.RequestInspectorRefresh();
        },
        "Restore default gait, balance recovery, and fall bracing parameters.");
}

} // namespace GameEngine::ActiveRagdoll
