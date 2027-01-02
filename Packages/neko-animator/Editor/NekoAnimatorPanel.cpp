#include "NekoAnimatorPanel.h"

#include "Components/HierarchyQueries.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "Editor/Registries/EditorSceneCommands.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "NekoAnimatorDemoRig.h"
#include "Types/FormatNumber.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Foldout.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/ScrollView.h"
#include "UndoRedo/IEditorCommand.h"

#include <algorithm>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace GameEngine::NekoAnimator
{
namespace
{

using Comp = Components::NekoAnimator;
using History = Editor::UndoRedoService;
using Snapshot = History::SnapshotTarget::Snapshot;

void MountScrollContent(ScrollView* scroll, UIElement* content)
{
    if (!scroll)
        return;
    scroll->AddClass("inspector-scrollview");
    if (content && content->GetParent() == scroll)
    {
        if (auto owned = scroll->TakeChild(content))
            scroll->AddContent(std::move(owned));
    }
}

struct PanelEditTarget
{
    ECS::World* World = nullptr;
    ECS::EntityHandle Entity{};

    static bool Capture(const PanelEditTarget& t, Snapshot& bytes)
    {
        if (!t.World || !t.Entity.IsValid() || !t.World->IsValid(t.Entity))
            return false;
        const Comp* c = t.World->GetComponent<Comp>(t.Entity);
        if (!c)
            return false;
        bytes.resize(sizeof(Comp));
        std::memcpy(bytes.data(), c, sizeof(Comp));
        return true;
    }

    static bool Restore(const PanelEditTarget& t, const Snapshot& bytes)
    {
        if (!t.World || !t.Entity.IsValid() || !t.World->IsValid(t.Entity) || bytes.size() != sizeof(Comp))
            return false;
        Comp restored{};
        std::memcpy(&restored, bytes.data(), sizeof(Comp));
        t.World->AddComponentImmediate(t.Entity, restored);
        return true;
    }

    static void Notify(const PanelEditTarget&, Editor::EditChangeKind) {}
};

} // namespace

struct NekoAnimatorPanel::SpawnCommand final : public Editor::IEditorCommand
{
    std::weak_ptr<bool> Alive;
    NekoAnimatorPanel* Panel = nullptr;
    Comp InitialState{};
    ECS::EntityHandle Spawned{};

    const char* GetName() const override { return "Spawn Neko Animator Rig"; }
    std::string GetDescription() const override { return "Spawn Neko Animator Rig"; }

    void Do() override
    {
        ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
        if (!world)
            return;
        const NekoDemoSpawnReport report = SpawnNekoDemoEntity(*world, {}, InitialState);
        Spawned = report.RootEntity;
        if (Alive.lock() && Panel)
        {
            Panel->m_SpawnedRoot = Spawned;
            Panel->SetStatus(report.Message);
        }
    }

    void Undo() override
    {
        ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
        if (world && Spawned.IsValid() && world->IsValid(Spawned))
        {
            Components::DestroySubtree(*world, Spawned);
            Editor::EditorSceneCommands::Get().NotifyWorldStructureChanged(world);
        }
        Spawned = {};
        if (Alive.lock() && Panel)
        {
            Panel->m_SpawnedRoot = {};
            Panel->SetStatus("Removed Neko Animator demo rig.");
        }
    }
};

struct NekoAnimatorPanel::ClearCommand final : public Editor::IEditorCommand
{
    std::weak_ptr<bool> Alive;
    NekoAnimatorPanel* Panel = nullptr;
    ECS::EntityHandle Target{};
    Comp SavedState{};

    const char* GetName() const override { return "Clear Neko Animator Rig"; }
    std::string GetDescription() const override { return "Clear Neko Animator Rig"; }

    void Do() override
    {
        ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
        if (world && Target.IsValid() && world->IsValid(Target))
        {
            if (const Comp* c = world->GetComponent<Comp>(Target))
                SavedState = *c;
            Components::DestroySubtree(*world, Target);
            Editor::EditorSceneCommands::Get().NotifyWorldStructureChanged(world);
        }
        Target = {};
        if (Alive.lock() && Panel)
        {
            Panel->m_SpawnedRoot = {};
            Panel->SetStatus("Cleared Neko Animator demo rig.");
        }
    }

    void Undo() override
    {
        ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
        if (!world)
            return;
        const NekoDemoSpawnReport report = SpawnNekoDemoEntity(*world, {}, SavedState);
        Target = report.RootEntity;
        if (Alive.lock() && Panel)
        {
            Panel->m_SpawnedRoot = Target;
            Panel->SetStatus("Restored Neko Animator demo rig.");
        }
    }
};

NekoAnimatorPanel::NekoAnimatorPanel()
    : AssetBoundDockPanel("Neko Animator", kAssetSourceAlias, kLayoutAssetPath, kStyleAssetPath),
      m_Alive(std::make_shared<bool>(true))
{
}

NekoAnimatorPanel::~NekoAnimatorPanel()
{
    if (m_Alive)
        *m_Alive = false;
}

void NekoAnimatorPanel::OnLayoutBound()
{
    MountScrollContent(FindById<ScrollView>("NekoScroll"_sid).Get(),
                       FindById<UIElement>("NekoControlsHost"_sid).Get());

    if (auto* btn = FindById<Button>("NekoSpawnButton"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { SpawnDemoRig(); });
    if (auto* btn = FindById<Button>("NekoClearButton"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { ClearDemoRig(); });
    if (auto* btn = FindById<Button>("NekoStepBackButton"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { StepFrames(-1); });
    if (auto* btn = FindById<Button>("NekoPlayPauseButton"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { TogglePlayPause(); });
    if (auto* btn = FindById<Button>("NekoStepFwdButton"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { StepFrames(1); });
    if (auto* btn = FindById<Button>("NekoAddKeyButton"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { AddKeyframe(); });
    if (auto* btn = FindById<Button>("NekoDeleteKeyButton"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { DeleteKeyframe(); });

    RebuildControls();
}

void NekoAnimatorPanel::OnLayoutReconciled()
{
    OnLayoutBound();
}

void NekoAnimatorPanel::SetStatus(const std::string& message)
{
    if (auto* label = FindById<Label>("NekoStatusLabel"_sid).Get())
        label->SetText(message);
}

ECS::EntityHandle NekoAnimatorPanel::ResolveTargetEntity(ECS::World* world)
{
    if (!world)
        return {};
    if (m_SpawnedRoot.IsValid() && world->IsValid(m_SpawnedRoot) && world->HasComponent<Comp>(m_SpawnedRoot))
        return m_SpawnedRoot;
    ECS::EntityHandle found{};
    world->Query<ECS::Read<Comp>>().Each([&](ECS::EntityHandle e, const Comp&) {
        if (!found.IsValid())
            found = e;
    });
    return found;
}

void NekoAnimatorPanel::ApplyParamEdit(const std::string& label,
                                       const std::function<void(Comp&)>& mutate,
                                       bool commit)
{
    mutate(m_Draft);
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    const ECS::EntityHandle entity = ResolveTargetEntity(world);
    if (!world || !entity.IsValid())
        return;

    auto write = [world, entity, mutate]() {
        if (const Comp* cur = world->GetComponent<Comp>(entity))
        {
            Comp next = *cur;
            mutate(next);
            world->AddComponentImmediate(entity, next);
        }
    };
    if (!m_Undo)
    {
        write();
        return;
    }

    PanelEditTarget target{world, entity};
    if (!m_ActiveEdit)
    {
        m_ActiveEdit = m_Undo->BeginInteractiveEdit(
            label,
            History::SnapshotTarget(target, PanelEditTarget::Capture,
                                    PanelEditTarget::Restore, PanelEditTarget::Notify));
    }
    if (!m_ActiveEdit)
    {
        write();
        return;
    }
    if (commit)
    {
        write();
        m_ActiveEdit.Commit();
        m_ActiveEdit = History::InteractiveEdit{};
    }
    else
    {
        m_ActiveEdit.Preview([write] { write(); });
    }
}

void NekoAnimatorPanel::SpawnDemoRig()
{
    auto cmd = std::make_unique<SpawnCommand>();
    cmd->Alive = m_Alive;
    cmd->Panel = this;
    cmd->InitialState = m_Draft;
    if (m_Undo)
        m_Undo->Execute(std::move(cmd));
    else
        cmd->Do();
}

void NekoAnimatorPanel::ClearDemoRig()
{
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    const ECS::EntityHandle target = ResolveTargetEntity(world);
    if (!world || !target.IsValid())
    {
        SetStatus("No Neko Animator rig found to clear.");
        return;
    }
    auto cmd = std::make_unique<ClearCommand>();
    cmd->Alive = m_Alive;
    cmd->Panel = this;
    cmd->Target = target;
    if (m_Undo)
        m_Undo->Execute(std::move(cmd));
    else
        cmd->Do();
}

void NekoAnimatorPanel::TogglePlayPause()
{
    const bool nextPlaying = !m_Draft.Playing;
    ApplyParamEdit("Toggle Neko Playback", [nextPlaying](Comp& c) { c.Playing = nextPlaying; }, true);
    if (auto* btn = FindById<Button>("NekoPlayPauseButton"_sid).Get())
        btn->SetText(nextPlaying ? "Pause" : "Play");
    SetStatus(nextPlaying ? "Timeline playing." : "Timeline paused.");
}

void NekoAnimatorPanel::StepFrames(int delta)
{
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    const ECS::EntityHandle entity = ResolveTargetEntity(world);
    if (!world || !entity.IsValid())
    {
        SetStatus("Spawn or select a NekoAnimator entity first.");
        return;
    }
    ApplyParamEdit("Pause for Frame Step", [delta](Comp& c) {
        c.Playing = false;
        c.StepFramesDelta = delta;
        ++c.StepSerial;
    }, true);
    if (auto* btn = FindById<Button>("NekoPlayPauseButton"_sid).Get())
        btn->SetText("Play");
    SetStatus(std::string("Stepped ") + (delta >= 0 ? "+" : "") + std::to_string(delta) + " frame(s).");
}

void NekoAnimatorPanel::AddKeyframe()
{
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    const ECS::EntityHandle entity = ResolveTargetEntity(world);
    if (!world || !entity.IsValid())
    {
        SetStatus("Spawn or select a NekoAnimator entity first.");
        return;
    }
    ApplyParamEdit("Add Timeline Keyframe", [](Comp& c) { ++c.AddKeyframeSerial; }, true);
    SetStatus("Queued keyframe at current playback time.");
}

void NekoAnimatorPanel::DeleteKeyframe()
{
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    const ECS::EntityHandle entity = ResolveTargetEntity(world);
    if (!world || !entity.IsValid())
    {
        SetStatus("Spawn or select a NekoAnimator entity first.");
        return;
    }
    ApplyParamEdit("Delete Nearest Keyframe", [](Comp& c) { ++c.DeleteKeyframeSerial; }, true);
    SetStatus("Removed nearest keyframe at current playback time.");
}

void NekoAnimatorPanel::RebuildControls()
{
    auto* host = FindById<UIElement>("NekoControlsHost"_sid).Get();
    if (!host)
        return;
    InspectorDrag::FinalizeAndClearLabelDragState();
    host->RemoveAllChildren();

    auto makeFoldout = [&](const char* title) -> UIElement* {
        auto fold = std::make_unique<Foldout>();
        fold->SetTitle(title);
        fold->AddClass("rp-foldout");
        fold->AddClass("inspector-component-section");
        fold->SetExpanded(true);
        UIElement* body = fold->GetContentContainer();
        host->AddChild(std::move(fold));
        return body;
    };

    if (UIElement* body = makeFoldout("Timeline & State"))
    {
        const std::vector<Dropdown::Option> presets = {
            {"0", "Idle"}, {"1", "Alert"}, {"2", "Wave"}, {"3", "Crouch"},
        };
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body, "State Preset", presets, static_cast<int>(m_Draft.StatePreset),
                "Active pose state blended with timeline keyframes."))
        {
            dd->SetOnValueChanged([this](const std::string& val) {
                int idx = 0;
                try { idx = std::stoi(val); } catch (...) { idx = 0; }
                const auto preset = static_cast<Components::NekoAnimatorStatePreset>(std::clamp(idx, 0, 3));
                ApplyParamEdit("Change Neko State", [preset](Comp& c) { c.StatePreset = preset; }, true);
            });
        }

        const auto scrubRow = InspectorDrag::AddFloatSliderRow(
            body, "Scrub Time", 0.0f, 0.0f, 2.4f,
            [this](float v) {
                ApplyParamEdit("Scrub Timeline", [v](Comp& c) {
                    c.ScrubTimeSeconds = v;
                    ++c.ScrubSerial;
                }, false);
            },
            [this](float v) {
                ApplyParamEdit("Scrub Timeline", [v](Comp& c) {
                    c.Playing = false;
                    c.ScrubTimeSeconds = v;
                    ++c.ScrubSerial;
                }, true);
                if (auto* btn = FindById<Button>("NekoPlayPauseButton"_sid).Get())
                    btn->SetText("Play");
            },
            "Scrub timeline playback cursor.", "s");
        InspectorDrag::SetupLabelDragSlider(scrubRow.Label, scrubRow.Slider, nullptr, nullptr, 0.0f);

        auto addSlider = [&](const char* label, float initial, float minV, float maxV, float defV,
                             const char* unit, const char* tip,
                             std::function<void(Comp&, float)> setter) {
            const auto row = InspectorDrag::AddFloatSliderRow(
                body, label, initial, minV, maxV,
                [this, label, setter](float v) {
                    ApplyParamEdit(std::string("Change ") + label, [setter, v](Comp& c) { setter(c, v); }, false);
                },
                [this, label, setter](float v) {
                    ApplyParamEdit(std::string("Change ") + label, [setter, v](Comp& c) { setter(c, v); }, true);
                },
                tip, unit);
            InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, defV);
        };

        addSlider("Breathing Amp", m_Draft.BreathingAmplitudeDegrees, 0.0f, 12.0f, 2.4f, "deg",
                  "Chest breathing amplitude.", [](Comp& c, float v) { c.BreathingAmplitudeDegrees = v; });
        addSlider("Breathing Rate", m_Draft.BreathingFrequencyHz, 0.0f, 1.5f, 0.30f, "Hz",
                  "Chest breathing frequency.", [](Comp& c, float v) { c.BreathingFrequencyHz = v; });
        addSlider("Head Yaw", m_Draft.HeadYawDegrees, -70.0f, 70.0f, 0.0f, "deg",
                  "Procedural head-look yaw.", [](Comp& c, float v) { c.HeadYawDegrees = v; });
        addSlider("Head Pitch", m_Draft.HeadPitchDegrees, -45.0f, 45.0f, 0.0f, "deg",
                  "Procedural head-look pitch.", [](Comp& c, float v) { c.HeadPitchDegrees = v; });
        addSlider("Spine Lean", m_Draft.SpineLeanDegrees, -30.0f, 30.0f, 0.0f, "deg",
                  "Additive spine lean angle.", [](Comp& c, float v) { c.SpineLeanDegrees = v; });
    }

    if (UIElement* body = makeFoldout("Limb Pinning (2-Bone IK)"))
    {
        InspectorDrag::AddToggleRow(
            body, "Pin Left Foot", m_Draft.PinLeftFoot,
            [this](bool v) { ApplyParamEdit("Toggle Pin Left Foot", [v](Comp& c) { c.PinLeftFoot = v; }, true); },
            "Anchor left foot in world space.");
        InspectorDrag::AddToggleRow(
            body, "Pin Right Foot", m_Draft.PinRightFoot,
            [this](bool v) { ApplyParamEdit("Toggle Pin Right Foot", [v](Comp& c) { c.PinRightFoot = v; }, true); },
            "Anchor right foot in world space.");
        InspectorDrag::AddToggleRow(
            body, "Pin Left Hand", m_Draft.PinLeftHand,
            [this](bool v) { ApplyParamEdit("Toggle Pin Left Hand", [v](Comp& c) { c.PinLeftHand = v; }, true); },
            "Anchor left hand in world space.");
        InspectorDrag::AddToggleRow(
            body, "Pin Right Hand", m_Draft.PinRightHand,
            [this](bool v) { ApplyParamEdit("Toggle Pin Right Hand", [v](Comp& c) { c.PinRightHand = v; }, true); },
            "Anchor right hand in world space.");
    }
}

} // namespace GameEngine::NekoAnimator
