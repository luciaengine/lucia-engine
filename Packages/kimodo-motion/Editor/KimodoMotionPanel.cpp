#include "KimodoMotionPanel.h"

#include "KimodoBridge.h"
#include "KimodoDemoSpawner.h"
#include "KimodoMotionComponent.h"

#include "Assets/AssetManager.h"
#include "Components/HierarchyQueries.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Editor/Registries/EditorSceneCommands.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/ScrollView.h"
#include "UndoRedo/History/EditChangeKind.h"
#include "UndoRedo/IEditorCommand.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <memory>
#include <type_traits>

namespace GameEngine::KimodoMotion
{
namespace
{

using Comp = Components::KimodoMotion;

static_assert(std::is_trivially_copyable_v<Comp>,
              "Components::KimodoMotion must be trivially copyable for snapshot undo/redo.");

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

void DestroyEntitySubtree(ECS::World* world, ECS::EntityHandle root)
{
    if (!world || !root.IsValid() || !world->IsValid(root))
        return;
    Components::DestroySubtree(*world, root);
    Editor::EditorSceneCommands::Get().NotifyWorldStructureChanged(world);
}

std::filesystem::path GetKimodoExportDir()
{
    return EngineCore::GetInstance().GetAssetManager().GetAssetRoot() / "Exports" / "KimodoMotion";
}

} // namespace

struct KimodoMotionPanel::StateSnapshotTarget
{
    std::weak_ptr<Comp> Target;
    std::weak_ptr<bool> Alive;
    KimodoMotionPanel* Panel = nullptr;

    static bool Capture(const StateSnapshotTarget& st,
                        Editor::UndoRedoService::SnapshotTarget::Snapshot& outBytes)
    {
        const auto ptr = st.Target.lock();
        if (!ptr)
            return false;
        outBytes.resize(sizeof(Comp));
        std::memcpy(outBytes.data(), ptr.get(), sizeof(Comp));
        return true;
    }

    static bool Apply(const StateSnapshotTarget& st,
                      const Editor::UndoRedoService::SnapshotTarget::Snapshot& bytes)
    {
        const auto ptr = st.Target.lock();
        if (!ptr || bytes.size() != sizeof(Comp))
            return false;
        std::memcpy(ptr.get(), bytes.data(), sizeof(Comp));
        return true;
    }

    static void Notify(const StateSnapshotTarget& st, Editor::EditChangeKind kind)
    {
        if (kind != Editor::EditChangeKind::UndoRedo || !st.Alive.lock() || !st.Panel)
            return;
        st.Panel->PostSafeAction([alive = st.Alive, panel = st.Panel] {
            if (alive.lock())
            {
                panel->SyncToTargetEntity(/*forceRegenerate=*/true);
                panel->RebuildControls();
                panel->RegenerateClip();
            }
        });
    }
};

struct KimodoMotionPanel::SpawnDemoCommand final : public Editor::IEditorCommand
{
    std::weak_ptr<bool> Alive;
    KimodoMotionPanel* Panel = nullptr;
    bool SpawnAllFive = false;
    KimodoSkeletonKind Kind = KimodoSkeletonKind::Soma;
    bool Core30Only = true;
    std::string Prompt;
    ECS::EntityHandle SpawnedRoot{};

    const char* GetName() const override
    {
        return SpawnAllFive ? "Spawn All 5 Animation Demos" : "Spawn Kimodo Demo Humanoid";
    }
    std::string GetDescription() const override { return GetName(); }

    void Do() override
    {
        ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
        if (!world)
            return;
        const KimodoSpawnReport report = SpawnAllFive
            ? SpawnAllFiveAnimationDemos(*world)
            : SpawnKimodoDemoHumanoid(*world, Mathematics::Vector3(0.0f, 0.0f, 0.0f), Kind, Core30Only, Prompt);
        SpawnedRoot = report.RootEntity;
        if (Alive.lock() && Panel)
        {
            if (!SpawnAllFive)
            {
                Panel->m_SpawnedRoot = SpawnedRoot;
                Panel->SyncToTargetEntity(/*forceRegenerate=*/true);
            }
            Panel->SetStatus(report.Summary);
        }
    }

    void Undo() override
    {
        ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
        DestroyEntitySubtree(world, SpawnedRoot);
        SpawnedRoot = {};
        if (Alive.lock() && Panel)
        {
            if (!SpawnAllFive)
                Panel->m_SpawnedRoot = {};
            Panel->SetStatus(SpawnAllFive ? "Removed 5-demo showcase stage." : "Removed Kimodo demo humanoid.");
        }
    }
};

KimodoMotionPanel::KimodoMotionPanel()
    : AssetBoundDockPanel("Kimodo Motion", kAssetSourceAlias, kLayoutAssetPath, kStyleAssetPath),
      m_State(std::make_shared<Comp>()),
      m_Alive(std::make_shared<bool>(true))
{
    m_State->ApplyRootMotion = true;
}

KimodoMotionPanel::~KimodoMotionPanel()
{
    if (m_Alive)
        *m_Alive = false;
}

void KimodoMotionPanel::OnLayoutBound()
{
    MountScrollContent(FindById<ScrollView>("KmScroll"_sid).Get(),
                       FindById<UIElement>("KmControlsHost"_sid).Get());

    PullFromTargetEntity();

    if (auto* prevBtn = FindById<Button>("KmPrevFrameButton"_sid).Get())
        prevBtn->SetOnClick([this](UIEvent&) { StepTimelineFrame(-1); });

    if (auto* playBtn = FindById<Button>("KmPlayButton"_sid).Get())
    {
        playBtn->SetOnClick([this](UIEvent&) {
            Comp next = *m_State;
            next.Playing = !next.Playing;
            ApplyStateEdit("Toggle Playback", next, true);
            RebuildControls();
            RefreshDiagnostics();
            SetStatus(next.Playing ? "Preview playback enabled." : "Preview playback paused.");
        });
    }

    if (auto* nextBtn = FindById<Button>("KmNextFrameButton"_sid).Get())
        nextBtn->SetOnClick([this](UIEvent&) { StepTimelineFrame(1); });

    if (auto* genBtn = FindById<Button>("KmGenerateButton"_sid).Get())
    {
        genBtn->SetOnClick([this](UIEvent&) {
            Comp next = *m_State;
            ++next.DirtyRevision;
            ApplyStateEdit("Generate Kimodo Motion", next, true);
            RegenerateClip();
            SetStatus("Synthesized two-stage kinematic motion clip.");
        });
    }

    if (auto* resetBtn = FindById<Button>("KmResetButton"_sid).Get())
    {
        resetBtn->SetOnClick([this](UIEvent&) {
            Comp defaults{};
            defaults.ApplyRootMotion = true;
            ApplyStateEdit("Reset Kimodo Motion Defaults", defaults, true);
            RebuildControls();
            RegenerateClip();
            SetStatus("Restored default Kimodo Motion parameters.");
        });
    }

    if (auto* spawnOne = FindById<Button>("KmSpawnHumanoidButton"_sid).Get())
    {
        spawnOne->SetOnClick([this](UIEvent&) {
            auto cmd = std::make_unique<SpawnDemoCommand>();
            cmd->Alive = m_Alive;
            cmd->Panel = this;
            cmd->SpawnAllFive = false;
            cmd->Kind = m_State->SkeletonKind;
            cmd->Core30Only = m_State->Core30Only;
            cmd->Prompt = std::string(m_State->GetPromptView());
            if (m_Undo)
                m_Undo->Execute(std::move(cmd));
            else
                cmd->Do();
        });
    }

    if (auto* spawnFive = FindById<Button>("KmSpawnAllFiveButton"_sid).Get())
    {
        spawnFive->SetOnClick([this](UIEvent&) {
            auto cmd = std::make_unique<SpawnDemoCommand>();
            cmd->Alive = m_Alive;
            cmd->Panel = this;
            cmd->SpawnAllFive = true;
            if (m_Undo)
                m_Undo->Execute(std::move(cmd));
            else
                cmd->Do();
        });
    }

    RebuildControls();
    RegenerateClip();
}

void KimodoMotionPanel::OnLayoutReconciled()
{
    OnLayoutBound();
}

ECS::EntityHandle KimodoMotionPanel::ResolveTargetEntity(ECS::World* world) const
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

void KimodoMotionPanel::PullFromTargetEntity()
{
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    const ECS::EntityHandle entity = ResolveTargetEntity(world);
    if (!world || !entity.IsValid())
        return;
    if (const Comp* existing = world->GetComponent<Comp>(entity))
        *m_State = *existing;
}

void KimodoMotionPanel::SyncToTargetEntity(bool forceRegenerate)
{
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    const ECS::EntityHandle entity = ResolveTargetEntity(world);
    if (!world || !entity.IsValid())
        return;
    const Comp* existing = world->GetComponent<Comp>(entity);
    if (!existing)
        return;

    Comp next = *m_State;
    if (forceRegenerate)
        next.DirtyRevision = std::max(existing->DirtyRevision, m_State->DirtyRevision) + 1u;
    else if (next.DirtyRevision < existing->DirtyRevision)
        next.DirtyRevision = existing->DirtyRevision;
    m_State->DirtyRevision = next.DirtyRevision;
    world->AddComponentImmediate(entity, next);
}

void KimodoMotionPanel::ApplyStateEdit(const std::string& label, const Comp& next, bool commit)
{
    if (!m_ActiveEdit && std::memcmp(m_State.get(), &next, sizeof(Comp)) == 0)
        return;

    auto write = [this, next]() {
        *m_State = next;
        SyncToTargetEntity();
    };

    if (!m_Undo)
    {
        write();
        return;
    }

    StateSnapshotTarget target{m_State, m_Alive, this};
    if (!m_ActiveEdit)
    {
        m_ActiveEdit = m_Undo->BeginInteractiveEdit(
            label,
            Editor::UndoRedoService::SnapshotTarget(
                target, &StateSnapshotTarget::Capture,
                &StateSnapshotTarget::Apply, &StateSnapshotTarget::Notify));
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
        m_ActiveEdit = Editor::UndoRedoService::InteractiveEdit{};
    }
    else
    {
        m_ActiveEdit.Preview(write);
    }
}

void KimodoMotionPanel::StepTimelineFrame(int deltaFrames)
{
    Comp next = *m_State;
    const float duration = std::max(0.25f, next.DurationSeconds);
    const float fps = std::clamp(next.ModelFps, 15.0f, 60.0f);
    const int totalFrames = std::max(2, static_cast<int>(std::round(duration * fps)) + 1);
    const int maxFrame = totalFrames - 1;
    const int curFrame = std::clamp(static_cast<int>(std::lround((next.PlaybackTime / duration) * static_cast<float>(maxFrame))), 0, maxFrame);
    int targetFrame = curFrame + deltaFrames;
    if (next.Looping && maxFrame > 0)
    {
        if (targetFrame < 0) targetFrame = maxFrame;
        else if (targetFrame > maxFrame) targetFrame = 0;
    }
    else
    {
        targetFrame = std::clamp(targetFrame, 0, maxFrame);
    }
    next.Playing = false;
    next.PlaybackTime = std::clamp(static_cast<float>(targetFrame) / fps, 0.0f, duration);
    ApplyStateEdit(deltaFrames < 0 ? "Previous Frame" : "Next Frame", next, true);
    RebuildControls();
    RefreshDiagnostics();
}

void KimodoMotionPanel::RebuildControls()
{
    auto* host = FindById<UIElement>("KmControlsHost"_sid).Get();
    if (!host)
        return;
    InspectorDrag::FinalizeAndClearLabelDragState();
    m_Diagnostics = KimodoMotionDiagnosticsRefs{};
    host->RemoveAllChildren();

    KimodoMotionUiCallbacks callbacks;
    callbacks.Read = [this](Comp& outComp) -> bool {
        outComp = *m_State;
        return true;
    };
    callbacks.Edit = [this](const std::string& undoLabel,
                            std::function<void(Comp&)> mutate,
                            bool commit,
                            bool regenerate,
                            bool rebuildUi) {
        Comp next = *m_State;
        mutate(next);
        if (regenerate)
            ++next.DirtyRevision;
        ApplyStateEdit(undoLabel, next, commit);
        if (regenerate)
            RegenerateClip();
        else
            RefreshDiagnostics();
        if (commit && rebuildUi)
        {
            std::weak_ptr<bool> weakAlive = m_Alive;
            PostSafeAction([weakAlive, this] {
                if (const auto alive = weakAlive.lock(); alive && *alive)
                {
                    RebuildControls();
                    RefreshDiagnostics();
                }
            });
        }
    };
    callbacks.OnGenerate = [this](const std::string& statusMessage) {
        Comp next = *m_State;
        ++next.DirtyRevision;
        ApplyStateEdit("Generate Kimodo Motion", next, true);
        RegenerateClip();
        SetStatus(statusMessage);
    };
    callbacks.OnMotionIo = [this](bool isLoad) { HandleMotionIo(isLoad); };
    callbacks.OnExportBvh = [this]() { ExportBvh(); };
    callbacks.OnConstraintsIo = [this](bool isLoad) { HandleConstraintsIo(isLoad); };
    callbacks.OnStatus = [this](const std::string& msg) { SetStatus(msg); };

    BuildKimodoMotionSections(host, "KimodoPanel", *m_State, callbacks, m_Diagnostics);
    RefreshDiagnostics();
}

void KimodoMotionPanel::RegenerateClip()
{
    const KimodoMotionRequest req = BuildKimodoRequestFromComponent(*m_State);

    RemoteKimodoMotionProvider provider;
    KimodoRemoteEndpointConfig cfg;
    cfg.EndpointUrl = std::string(m_State->GetEndpointView());
    cfg.Enabled = (m_State->ModelVersion == KimodoModelVersion::RemotePyTorchServer) && !cfg.EndpointUrl.empty();
    cfg.SkeletonKind = m_State->SkeletonKind;
    cfg.Core30Only = m_State->Core30Only;
    provider.SetConfig(cfg);
    provider.GenerateClip(req, m_CurrentClip, nullptr);

    RefreshDiagnostics();
}

void KimodoMotionPanel::RefreshDiagnostics()
{
    UpdateKimodoDiagnosticsLabels(*m_State, &m_CurrentClip, m_Diagnostics, &m_LastStatus);
}

void KimodoMotionPanel::HandleMotionIo(bool isLoad)
{
    const char* ext = (m_State->ExportFormat == KimodoMotionExportFormat::Json) ? ".json" : ".bvh";
    const std::filesystem::path ioPath =
        ResolveKimodoExportPath(GetKimodoExportDir(), m_State->GetMotionIoNameView(), "kimodo_motion", ext);

    std::string err;
    if (!isLoad)
    {
        if (m_CurrentClip.Frames.empty())
            RegenerateClip();
        if (SaveKimodoMotionFile(m_CurrentClip, ioPath, m_State->ExportFormat, m_State->StandardTPoseBvh, &err))
            SetStatus("Saved motion to " + ioPath.generic_string());
        else
            SetStatus(err.empty() ? "Failed to save motion file." : err);
        return;
    }

    KimodoMotionClip loaded{};
    if (!LoadKimodoMotionFile(ioPath, loaded, &err))
    {
        SetStatus(err.empty() ? ("Could not load " + ioPath.generic_string()) : err);
        return;
    }

    Comp next = *m_State;
    next.SkeletonKind = loaded.SkeletonKind;
    next.Core30Only = loaded.Core30Only;
    next.DurationSeconds = std::clamp(loaded.DurationSeconds, 0.25f, 12.0f);
    next.ModelFps = std::clamp(loaded.Fps, 15.0f, 60.0f);
    next.Seed = loaded.Seed;
    next.RealRobotRotations = loaded.RealRobotRotations;
    next.PlaybackTime = 0.0f;
    ++next.DirtyRevision;
    ApplyStateEdit("Load Kimodo Motion", next, true);
    m_CurrentClip = std::move(loaded);
    RebuildControls();
    RefreshDiagnostics();
    SetStatus("Loaded " + ioPath.filename().string() + " (" + std::to_string(m_CurrentClip.Frames.size()) + " frames).");
}

void KimodoMotionPanel::HandleConstraintsIo(bool isLoad)
{
    const std::filesystem::path ioPath =
        ResolveKimodoExportPath(GetKimodoExportDir(), m_State->GetConstraintsIoNameView(), "kimodo_constraints", ".json");

    std::string err;
    if (!isLoad)
    {
        if (SaveKimodoConstraintsFile(*m_State, ioPath, &err))
            SetStatus("Saved constraints JSON to " + ioPath.generic_string());
        else
            SetStatus(err.empty() ? "Failed to save constraints JSON." : err);
        return;
    }

    Comp next = *m_State;
    if (!LoadKimodoConstraintsFile(ioPath, next, &err))
    {
        SetStatus(err.empty() ? ("Could not load " + ioPath.generic_string()) : err);
        return;
    }
    ApplyStateEdit("Load Constraints JSON", next, true);
    RebuildControls();
    RegenerateClip();
    SetStatus("Loaded " + std::to_string(next.ConstraintCount) + " constraints from " + ioPath.filename().string());
}

void KimodoMotionPanel::ExportBvh()
{
    if (m_CurrentClip.Frames.empty())
        RegenerateClip();
    const std::filesystem::path outPath =
        ResolveKimodoExportPath(GetKimodoExportDir(), m_State->GetMotionIoNameView(), "kimodo_panel_export", ".bvh");
    std::string err;
    if (SaveKimodoMotionFile(m_CurrentClip, outPath, KimodoMotionExportFormat::Bvh, m_State->StandardTPoseBvh, &err))
        SetStatus("Exported BVH to " + outPath.generic_string());
    else
        SetStatus(err.empty() ? "Failed to write BVH file." : err);
}

void KimodoMotionPanel::SetStatus(const std::string& message)
{
    m_LastStatus = message;
    if (auto* l = FindById<Label>("KmStatusLabel"_sid).Get())
        l->SetText(message);
    if (m_Diagnostics.Status)
        m_Diagnostics.Status->SetText(message);
}

} // namespace GameEngine::KimodoMotion
