#include "NekoAnimatorPanel.h"

#include "Components/HierarchyQueries.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "Editor/Registries/EditorSceneCommands.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "NekoAnimatorDemoRig.h"
#include "NekoAnimatorRuntimeBridge.h"
#include "NekoAnimatorSections.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/ScrollView.h"
#include "UndoRedo/IEditorCommand.h"

#include <cstring>
#include <memory>
#include <string>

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
            Panel->SetStatus("Removed Neko Animator rig.");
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
            Panel->SetStatus("Cleared Neko Animator rig.");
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
            Panel->SetStatus("Restored Neko Animator rig.");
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
    if (auto* btn = FindById<Button>("NekoFirstFrameButton"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { JumpFirstFrame(); });
    if (auto* btn = FindById<Button>("NekoPrevKeyButton"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { JumpPrevKey(); });
    if (auto* btn = FindById<Button>("NekoStepBackButton"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { StepFrames(-1); });
    if (auto* btn = FindById<Button>("NekoPlayPauseButton"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { TogglePlayPause(); });
    if (auto* btn = FindById<Button>("NekoStepFwdButton"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { StepFrames(1); });
    if (auto* btn = FindById<Button>("NekoNextKeyButton"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { JumpNextKey(); });
    if (auto* btn = FindById<Button>("NekoLastFrameButton"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { JumpLastFrame(); });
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

Comp NekoAnimatorPanel::ReadEffectiveComponent()
{
    if (ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld())
    {
        const ECS::EntityHandle entity = ResolveTargetEntity(world);
        if (entity.IsValid())
        {
            if (const Comp* c = world->GetComponent<Comp>(entity))
            {
                m_Draft = *c;
                return *c;
            }
        }
    }
    return m_Draft;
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
    const bool nextPlaying = !ReadEffectiveComponent().Playing;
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

void NekoAnimatorPanel::JumpFirstFrame()
{
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    const ECS::EntityHandle entity = ResolveTargetEntity(world);
    if (!world || !entity.IsValid())
        return;
    ApplyParamEdit("Jump First Frame", [](Comp& c) { c.Playing = false; c.ScrubTimeSeconds = 0.0f; ++c.ScrubSerial; }, true);
    if (const auto* api = ResolveNekoRuntimeApi(world, entity); api && api->JumpFirstFrame)
        api->JumpFirstFrame(world->GetWorldId(), entity);
    if (auto* btn = FindById<Button>("NekoPlayPauseButton"_sid).Get())
        btn->SetText("Play");
    SetStatus("Jumped to first frame.");
}

void NekoAnimatorPanel::JumpLastFrame()
{
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    const ECS::EntityHandle entity = ResolveTargetEntity(world);
    if (!world || !entity.IsValid())
        return;
    ApplyParamEdit("Jump Last Frame", [](Comp& c) { c.Playing = false; }, true);
    if (const auto* api = ResolveNekoRuntimeApi(world, entity); api && api->JumpLastFrame)
        api->JumpLastFrame(world->GetWorldId(), entity);
    if (auto* btn = FindById<Button>("NekoPlayPauseButton"_sid).Get())
        btn->SetText("Play");
    SetStatus("Jumped to last frame.");
}

void NekoAnimatorPanel::JumpPrevKey()
{
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    const ECS::EntityHandle entity = ResolveTargetEntity(world);
    if (!world || !entity.IsValid())
        return;
    ApplyParamEdit("Jump Previous Key", [](Comp& c) { c.Playing = false; }, true);
    if (const auto* api = ResolveNekoRuntimeApi(world, entity); api && api->JumpPrevKey)
        api->JumpPrevKey(world->GetWorldId(), entity);
    if (auto* btn = FindById<Button>("NekoPlayPauseButton"_sid).Get())
        btn->SetText("Play");
    SetStatus("Jumped to previous keyframe.");
}

void NekoAnimatorPanel::JumpNextKey()
{
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    const ECS::EntityHandle entity = ResolveTargetEntity(world);
    if (!world || !entity.IsValid())
        return;
    ApplyParamEdit("Jump Next Key", [](Comp& c) { c.Playing = false; }, true);
    if (const auto* api = ResolveNekoRuntimeApi(world, entity); api && api->JumpNextKey)
        api->JumpNextKey(world->GetWorldId(), entity);
    if (auto* btn = FindById<Button>("NekoPlayPauseButton"_sid).Get())
        btn->SetText("Play");
    SetStatus("Jumped to next keyframe.");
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
    auto* hostEl = FindById<UIElement>("NekoControlsHost"_sid).Get();
    if (!hostEl)
        return;
    InspectorDrag::FinalizeAndClearLabelDragState();
    hostEl->RemoveAllChildren();

    NekoSectionHost sectionHost;
    sectionHost.SectionKeyPrefix = "NekoAnimatorPanel";
    sectionHost.ResolveWorld = []() { return EngineCore::GetInstance().EnsurePrimaryWorld(); };
    sectionHost.ResolveEntity = [this](ECS::World* world) { return ResolveTargetEntity(world); };
    sectionHost.ReadComponent = [this]() { return ReadEffectiveComponent(); };
    sectionHost.ApplyEdit = [this](const std::string& label, const std::function<void(Comp&)>& mutate, bool commit) {
        ApplyParamEdit(label, mutate, commit);
    };
    sectionHost.ReportStatus = [this](const std::string& msg) { SetStatus(msg); };
    sectionHost.OnRigReplaced = [this](ECS::EntityHandle newRoot) { m_SpawnedRoot = newRoot; };

    BuildNekoAnimatorSections(hostEl, sectionHost);
}

} // namespace GameEngine::NekoAnimator
