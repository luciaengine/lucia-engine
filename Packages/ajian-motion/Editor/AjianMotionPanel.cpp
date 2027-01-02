#include "AjianMotionPanel.h"

#include "AjianExport.h"
#include "AjianGaitController.h"
#include "AjianMotionDemoRig.h"
#include "AjianMotionLibrary.h"

#include "Assets/AssetManager.h"
#include "Components/HierarchyQueries.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "Editor/Registries/EditorSceneCommands.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "Platform/Clipboard.h"
#include "Types/FormatNumber.h"
#include "Types/StringUtils.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/CollapsibleInfoCard.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Foldout.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/ScrollView.h"
#include "UI/Controls/SearchFieldWithFilter.h"
#include "UI/Controls/TextField.h"
#include "UndoRedo/IEditorCommand.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::AjianMotion
{
namespace
{

using Comp = Components::AjianMotion;
using History = Editor::UndoRedoService;
using Snapshot = History::SnapshotTarget::Snapshot;

constexpr std::array<float, 5> kSpeedPresets = {0.25f, 0.5f, 0.75f, 1.0f, 1.5f};

int NearestSpeedPresetIndex(float speed)
{
    int bestIdx = 3;
    float bestDist = 1e9f;
    for (int i = 0; i < static_cast<int>(kSpeedPresets.size()); ++i)
    {
        const float d = std::abs(speed - kSpeedPresets[static_cast<std::size_t>(i)]);
        if (d < bestDist)
        {
            bestDist = d;
            bestIdx = i;
        }
    }
    return bestIdx;
}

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

std::vector<Dropdown::Option> BuildCategoryFilterOptions()
{
    std::vector<Dropdown::Option> options;
    options.push_back({"all", "All Categories"});
    for (int i = 0; i <= static_cast<int>(AjianSkillCategory::SittingAndIdle); ++i)
    {
        const auto cat = static_cast<AjianSkillCategory>(i);
        options.push_back({std::to_string(i), AjianSkillCategoryToString(cat)});
    }
    return options;
}

bool MatchesSkillFilter(const AjianSkillPreset& preset,
                        std::string_view query,
                        std::string_view categoryFilter)
{
    if (!categoryFilter.empty() && categoryFilter != "all")
    {
        const std::string catStr = std::to_string(static_cast<int>(preset.Category));
        if (categoryFilter != catStr)
            return false;
    }
    const std::string_view trimmed = TrimWhitespaceView(query);
    if (trimmed.empty())
        return true;
    return ContainsIgnoreCase(preset.Id, trimmed) ||
           ContainsIgnoreCase(preset.Title, trimmed) ||
           ContainsIgnoreCase(AjianSkillCategoryToString(preset.Category), trimmed) ||
           ContainsIgnoreCase(preset.SolverTag, trimmed) ||
           ContainsIgnoreCase(preset.Caption, trimmed) ||
           ContainsIgnoreCase(preset.Note, trimmed);
}

std::string FormatActiveMotionNote(const Comp& comp)
{
    if (comp.SparseReconstructionMode)
    {
        return "Sparse pose reconstruction (" +
               std::to_string(static_cast<int>(comp.SparsePoseCount)) +
               " input poses): drag Head, Hands, and Feet targets to drive live analytical IK reconstruction.";
    }
    if (comp.UseClipPlayback && !comp.GetClipPathView().empty())
    {
        return "Imported motion track (" + std::string(comp.GetClipPathView()) +
               "): playback scrubs the loaded 51-joint JSON or BVH keyframes with optional gesture overlays.";
    }
    if (comp.UseSkillPreset)
    {
        if (const AjianSkillPreset* preset = FindAjianSkillByIndex(comp.SkillPresetIndex))
        {
            return std::string(preset->Caption) + " — " + preset->Note +
                   " (" + preset->Id + ", solver: " + preset->SolverTag + ").";
        }
    }
    const auto mode = static_cast<AjianGaitMode>(
        std::clamp(static_cast<int>(comp.Mode), 0, static_cast<int>(AjianGaitMode::Turn)));
    return "Freeform procedural gait (" + std::string(AjianGaitModeToString(mode)) + ", " +
           AjianTravelDirectionToString(static_cast<AjianTravelDirection>(comp.TravelDirection)) +
           "): tune stride, steering, and additive gestures live.";
}

AjianMotionClip BuildExportClipForComponent(const Comp& comp, std::string& outFileStem)
{
    const AjianGaitParams params = ExtractGaitParamsFromComponent(comp);
    if (comp.SparseReconstructionMode)
    {
        outFileStem = "ajian_sparse_" + std::to_string(static_cast<int>(comp.SparsePoseCount));
        AjianMotionClip clip;
        clip.Name = outFileStem;
        clip.Looping = comp.Looping;
        const float duration = std::clamp(comp.DurationSeconds, 0.25f, 15.0f);
        const float fps = std::clamp(comp.ExportFps, 12.0f, 120.0f);
        const int frames = std::max(2, static_cast<int>(std::round(duration * fps)) + 1);
        const float dt = duration / static_cast<float>(frames - 1);
        clip.Frames.reserve(static_cast<std::size_t>(frames));
        for (int i = 0; i < frames; ++i)
        {
            AjianMotionFrame f;
            f.TimeSeconds = static_cast<float>(i) * dt;
            EvaluateComponentPose(comp, f.TimeSeconds, f.Pose);
            clip.Frames.push_back(std::move(f));
        }
        return clip;
    }

    if (comp.UseSkillPreset)
    {
        if (const AjianSkillPreset* preset = FindAjianSkillByIndex(comp.SkillPresetIndex))
        {
            outFileStem = "ajian_" + ReplaceAll(std::string(preset->Id), "/", "_");
            return BuildClipFromSkill(*preset, params, comp.ExportFps);
        }
    }

    const auto mode = static_cast<AjianGaitMode>(
        std::clamp(static_cast<int>(comp.Mode), 0, static_cast<int>(AjianGaitMode::Turn)));
    outFileStem = std::string("ajian_") + AjianGaitModeToString(mode);
    return BuildClipFromGait(mode, params, std::clamp(comp.DurationSeconds, 0.5f, 15.0f),
                             comp.ExportFps, outFileStem);
}

std::filesystem::path ResolveImportPath(std::string_view rawPath)
{
    const std::string_view trimmed = TrimWhitespaceView(rawPath);
    const std::filesystem::path p(trimmed);
    std::error_code ec;
    if (std::filesystem::exists(p, ec))
        return p;
    const std::filesystem::path assetRoot = EngineCore::GetInstance().GetAssetManager().GetAssetRoot();
    const std::filesystem::path underAssetRoot = assetRoot / p;
    if (std::filesystem::exists(underAssetRoot, ec))
        return underAssetRoot;
    if (assetRoot.has_parent_path())
    {
        const std::filesystem::path underProject = assetRoot.parent_path() / p;
        if (std::filesystem::exists(underProject, ec))
            return underProject;
    }
    return underAssetRoot;
}

} // namespace

struct AjianMotionPanel::PanelEditTarget
{
    ECS::World* World = nullptr;
    ECS::EntityHandle Entity{};
    std::weak_ptr<bool> Alive;
    AjianMotionPanel* Panel = nullptr;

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

    static void Notify(const PanelEditTarget& t, Editor::EditChangeKind kind)
    {
        if (kind != Editor::EditChangeKind::UndoRedo || !t.Alive.lock() || !t.Panel)
            return;
        t.Panel->PostSafeAction([alive = t.Alive, panel = t.Panel] {
            if (alive.lock())
            {
                panel->SyncDraftFromEntity();
                panel->RebuildControls();
                panel->RefreshTransportChrome();
            }
        });
    }
};

struct AjianMotionPanel::SpawnCommand final : public Editor::IEditorCommand
{
    std::weak_ptr<bool> Alive;
    AjianMotionPanel* Panel = nullptr;
    Comp InitialState{};
    ECS::EntityHandle Spawned{};

    const char* GetName() const override { return "Spawn Ajian Motion Rig"; }
    std::string GetDescription() const override { return "Spawn Ajian Motion Rig"; }

    void Do() override
    {
        ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
        if (!world)
            return;
        const AjianDemoSpawnReport report = SpawnAjianDemoEntity(*world, {}, InitialState);
        Spawned = report.RootEntity;
        if (Alive.lock() && Panel)
        {
            Panel->m_SpawnedRoot = Spawned;
            Panel->SetStatus(report.Message);
            Panel->RefreshTransportChrome();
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
            Panel->SetStatus("Removed Ajian Motion demo rig.");
        }
    }
};

struct AjianMotionPanel::ClearCommand final : public Editor::IEditorCommand
{
    std::weak_ptr<bool> Alive;
    AjianMotionPanel* Panel = nullptr;
    ECS::EntityHandle Target{};
    Comp SavedState{};

    const char* GetName() const override { return "Clear Ajian Motion Rig"; }
    std::string GetDescription() const override { return "Clear Ajian Motion Rig"; }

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
            Panel->SetStatus("Cleared Ajian Motion demo rig.");
        }
    }

    void Undo() override
    {
        ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
        if (!world)
            return;
        const AjianDemoSpawnReport report = SpawnAjianDemoEntity(*world, {}, SavedState);
        Target = report.RootEntity;
        if (Alive.lock() && Panel)
        {
            Panel->m_SpawnedRoot = Target;
            Panel->SetStatus("Restored Ajian Motion demo rig.");
        }
    }
};

AjianMotionPanel::AjianMotionPanel()
    : AssetBoundDockPanel("Ajian Motion", kAssetSourceAlias, kLayoutAssetPath, kStyleAssetPath),
      m_Alive(std::make_shared<bool>(true))
{
    m_SectionExpanded["library"] = true;
    m_SectionExpanded["catalog"] = true;
    m_SectionExpanded["playback"] = true;
    m_SectionExpanded["stride"] = true;
    m_SectionExpanded["gestures"] = true;
    m_SectionExpanded["sparse"] = false;
    m_SectionExpanded["stage"] = true;
    m_SectionExpanded["io"] = true;
}

AjianMotionPanel::~AjianMotionPanel()
{
    if (m_Alive)
        *m_Alive = false;
}

void AjianMotionPanel::OnLayoutBound()
{
    MountScrollContent(FindById<ScrollView>("AjianScroll"_sid).Get(),
                       FindById<UIElement>("AjianControlsHost"_sid).Get());

    SyncDraftFromEntity();

    if (auto* btn = FindById<Button>("AjianSpawnButton"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { SpawnDemoRig(); });
    if (auto* btn = FindById<Button>("AjianClearButton"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { ClearDemoRig(); });
    if (auto* btn = FindById<Button>("AjianRestartButton"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { RestartPlayback(); });
    if (auto* btn = FindById<Button>("AjianPrevFrameButton"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { StepFrame(-1); });
    if (auto* btn = FindById<Button>("AjianPlayPauseButton"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { TogglePlayPause(); });
    if (auto* btn = FindById<Button>("AjianNextFrameButton"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { StepFrame(1); });
    if (auto* btn = FindById<Button>("AjianLoopButton"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { ToggleLooping(); });

    if (auto* search = FindById<SearchFieldWithFilter>("AjianLibrarySearch"_sid).Get())
    {
        search->SetFilterOptions(BuildCategoryFilterOptions(), 0);
        search->SetValue(m_SearchQuery);
        search->SetOnQueryChanging([this](const std::string& q) {
            m_SearchQuery = q;
            PopulateMotionList();
        });
        search->SetOnQueryChanged([this](const std::string& q) {
            m_SearchQuery = q;
            PopulateMotionList();
        });
        search->SetOnFilterChanged([this](const std::string& cat) {
            m_CategoryFilter = cat.empty() ? "all" : cat;
            PopulateMotionList();
        });
    }

    RebuildControls();
    RefreshTransportChrome();
}

void AjianMotionPanel::OnLayoutReconciled()
{
    OnLayoutBound();
}

void AjianMotionPanel::SyncDraftFromEntity()
{
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    const ECS::EntityHandle entity = ResolveTargetEntity(world);
    if (world && entity.IsValid())
    {
        if (const Comp* c = world->GetComponent<Comp>(entity))
        {
            m_Draft = *c;
            m_OpenPathDraft = std::string(c->GetClipPathView());
        }
    }
}

void AjianMotionPanel::SetStatus(const std::string& message)
{
    if (auto* label = FindById<Label>("AjianStatusLabel"_sid).Get())
        label->SetText(message);
}

void AjianMotionPanel::RefreshTransportChrome()
{
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    const ECS::EntityHandle entity = ResolveTargetEntity(world);
    float elapsed = m_Draft.ElapsedSeconds;
    float duration = std::max(0.25f, m_Draft.DurationSeconds);
    std::uint32_t mappedBones = m_Draft.MappedBoneCount;
    if (world && entity.IsValid())
    {
        if (const Comp* c = world->GetComponent<Comp>(entity))
        {
            elapsed = c->ElapsedSeconds;
            duration = std::max(0.25f, c->DurationSeconds);
            mappedBones = c->MappedBoneCount;
        }
    }

    const std::string clockText = FormatFixed(elapsed, 2) + " / " + FormatFixed(duration, 2) + " s";
    if (auto* clock = FindById<Label>("AjianClockLabel"_sid).Get())
        clock->SetText(clockText);
    if (auto* btn = FindById<Button>("AjianPlayPauseButton"_sid).Get())
        btn->SetText(m_Draft.Playing ? "Pause" : "Play");
    if (auto* loopBtn = FindById<Button>("AjianLoopButton"_sid).Get())
    {
        loopBtn->SetText(m_Draft.Looping ? "Loop: On" : "Loop: Off");
        if (m_Draft.Looping)
            loopBtn->AddClass("ajian-btn-active");
        else
            loopBtn->RemoveClass("ajian-btn-active");
    }
    if (m_ElapsedReadout)
        m_ElapsedReadout->SetText(clockText);
    if (m_MappedBonesReadout)
        m_MappedBonesReadout->SetText(std::to_string(mappedBones) + " bones");
    if (m_MotionNoteCard)
        m_MotionNoteCard->SetText(FormatActiveMotionNote(m_Draft));
    if (m_SolverReadout)
    {
        if (m_Draft.SparseReconstructionMode)
            m_SolverReadout->SetText("Sparse IK (" + std::to_string(static_cast<int>(m_Draft.SparsePoseCount)) + " poses)");
        else if (m_Draft.UseClipPlayback && !m_Draft.GetClipPathView().empty())
            m_SolverReadout->SetText("Imported 51-Joint Track");
        else if (m_Draft.UseSkillPreset)
        {
            if (const AjianSkillPreset* p = FindAjianSkillByIndex(m_Draft.SkillPresetIndex))
                m_SolverReadout->SetText(std::string(p->SolverTag) + " · " + AjianSkillCategoryToString(p->Category));
        }
        else
            m_SolverReadout->SetText("Procedural Gait · " + std::string(AjianGaitModeToString(static_cast<AjianGaitMode>(m_Draft.Mode))));
    }
    if (m_PromptReadout)
        m_PromptReadout->SetText(BuildAjianPromptSummary(m_Draft));
}

ECS::EntityHandle AjianMotionPanel::ResolveTargetEntity(ECS::World* world)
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

void AjianMotionPanel::ApplyParamEdit(const std::string& label,
                                      const std::function<void(Comp&)>& mutate,
                                      bool commit)
{
    mutate(m_Draft);
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    const ECS::EntityHandle entity = ResolveTargetEntity(world);
    if (!world || !entity.IsValid())
    {
        RefreshTransportChrome();
        return;
    }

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
        RefreshTransportChrome();
        return;
    }

    PanelEditTarget target{world, entity, m_Alive, this};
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
        RefreshTransportChrome();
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
    RefreshTransportChrome();
}

void AjianMotionPanel::SpawnDemoRig()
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

void AjianMotionPanel::ClearDemoRig()
{
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    const ECS::EntityHandle target = ResolveTargetEntity(world);
    if (!world || !target.IsValid())
    {
        SetStatus("No Ajian Motion rig found to clear.");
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

void AjianMotionPanel::RestartPlayback()
{
    ApplyParamEdit("Restart Ajian Playback", [](Comp& c) {
        c.RequestSeek(0.0f);
        c.ElapsedSeconds = 0.0f;
    }, true);
    SetStatus("Seeked to 0.00 s.");
}

void AjianMotionPanel::StepFrame(int deltaFrames)
{
    SyncDraftFromEntity();
    const float fps = std::clamp(m_Draft.ExportFps, 12.0f, 120.0f);
    const float dur = std::max(0.25f, m_Draft.DurationSeconds);
    float targetSec = m_Draft.ElapsedSeconds + static_cast<float>(deltaFrames) / fps;
    if (m_Draft.Looping)
    {
        targetSec = std::fmod(targetSec, dur);
        if (targetSec < 0.0f)
            targetSec += dur;
    }
    else
    {
        targetSec = std::clamp(targetSec, 0.0f, dur);
    }

    ApplyParamEdit(deltaFrames < 0 ? "Step Previous Frame" : "Step Next Frame",
                   [targetSec](Comp& c) {
                       c.Playing = false;
                       c.RequestSeek(targetSec);
                       c.ElapsedSeconds = targetSec;
                   },
                   true);
    SetStatus("Stepped to " + FormatFixed(targetSec, 2) + " s.");
}

void AjianMotionPanel::TogglePlayPause()
{
    const bool nextPlaying = !m_Draft.Playing;
    ApplyParamEdit("Toggle Ajian Playback", [nextPlaying](Comp& c) { c.Playing = nextPlaying; }, true);
    SetStatus(nextPlaying ? "Playback resumed." : "Playback paused.");
}

void AjianMotionPanel::ToggleLooping()
{
    const bool nextLoop = !m_Draft.Looping;
    ApplyParamEdit("Toggle Ajian Looping", [nextLoop](Comp& c) { c.Looping = nextLoop; }, true);
    SetStatus(nextLoop ? "Looping enabled." : "Looping disabled.");
}

void AjianMotionPanel::SelectSkillPreset(std::int32_t skillIndex)
{
    const AjianSkillPreset* preset = FindAjianSkillByIndex(skillIndex);
    if (!preset)
        return;
    ApplyParamEdit(std::string("Select Skill ") + preset->Title,
                   [preset](Comp& c) { ApplySkillPresetToComponent(*preset, c); }, true);
    SetStatus(std::string("Loaded skill: ") + preset->Title + " (" + preset->Id + ")");
    ScheduleRebuild();
}

void AjianMotionPanel::SetFreeformGaitMode()
{
    ApplyParamEdit("Switch to Freeform Gait",
                   [](Comp& c) {
                       c.UseSkillPreset = false;
                       c.UseClipPlayback = false;
                       c.SparseReconstructionMode = false;
                       c.SkillPresetIndex = -1;
                   }, true);
    SetStatus("Switched to freeform procedural gait mode.");
    ScheduleRebuild();
}

void AjianMotionPanel::LoadMotionFromPath(const std::string& rawPath)
{
    const std::filesystem::path resolved = ResolveImportPath(rawPath);
    AjianMotionClip clip;
    std::string err;
    if (!LoadAjianClipFromFile(resolved, clip, &err))
    {
        SetStatus("Load failed: " + err);
        if (m_ExportStatusReadout)
            m_ExportStatusReadout->SetText("Load failed: " + err);
        return;
    }

    std::string storedPath = resolved.generic_string();
    const std::filesystem::path assetRoot = EngineCore::GetInstance().GetAssetManager().GetAssetRoot();
    std::error_code relEc;
    const std::filesystem::path rel = std::filesystem::relative(resolved, assetRoot, relEc);
    if (!relEc && !rel.empty() && !rel.generic_string().starts_with(".."))
        storedPath = rel.generic_string();
    const float duration = std::max(0.25f, clip.GetDurationSeconds());
    const std::size_t frameCount = clip.Frames.size();
    m_OpenPathDraft = storedPath;
    ApplyParamEdit("Load Ajian Motion File",
                   [storedPath, duration](Comp& c) {
                       c.SetClipPath(storedPath);
                       c.UseClipPlayback = true;
                       c.UseSkillPreset = false;
                       c.SparseReconstructionMode = false;
                       c.DurationSeconds = duration;
                       c.RequestSeek(0.0f);
                   }, true);
    const std::string msg = "Loaded " + resolved.filename().string() + " (" +
                            std::to_string(frameCount) + " frames, " + FormatFixed(duration, 2) + " s).";
    SetStatus(msg);
    if (m_ExportStatusReadout)
        m_ExportStatusReadout->SetText(msg);
}

void AjianMotionPanel::ClearLoadedMotion()
{
    m_OpenPathDraft.clear();
    ApplyParamEdit("Clear Imported Motion",
                   [](Comp& c) {
                       c.SetClipPath("");
                       c.UseClipPlayback = false;
                   }, true);
    SetStatus("Cleared imported clip; returned to procedural evaluation.");
    ScheduleRebuild();
}

void AjianMotionPanel::ScheduleRebuild()
{
    PostSafeAction([alive = std::weak_ptr<bool>(m_Alive), this] {
        if (alive.lock())
        {
            RebuildControls();
            RefreshTransportChrome();
        }
    });
}

void AjianMotionPanel::ExportClip(bool asJson)
{
    std::string stem;
    const AjianMotionClip clip = BuildExportClipForComponent(m_Draft, stem);
    const std::filesystem::path dir =
        EngineCore::GetInstance().GetAssetManager().GetAssetRoot() / "Exports" / "AjianMotion";
    const std::filesystem::path outPath = dir / (stem + (asJson ? ".json" : ".bvh"));

    std::string err;
    if (!SaveAjianClipToFile(clip, outPath, asJson, m_Draft.ExportFps, &err))
    {
        SetStatus("Export failed: " + err);
        if (m_ExportStatusReadout)
            m_ExportStatusReadout->SetText("Export failed: " + err);
        return;
    }

    const std::string msg = "Exported " + outPath.filename().string() +
                            " (" + std::to_string(clip.Frames.size()) + " frames).";
    SetStatus("Exported " + outPath.generic_string());
    if (m_ExportStatusReadout)
        m_ExportStatusReadout->SetText(msg);
}

void AjianMotionPanel::CopyPromptSummary()
{
    const std::string prompt = BuildAjianPromptSummary(m_Draft);
    Platform::SetClipboardText(prompt.c_str());
    if (m_PromptReadout)
        m_PromptReadout->SetText(prompt);
    SetStatus("Copied motion prompt summary to clipboard.");
}

void AjianMotionPanel::PopulateMotionList()
{
    if (!m_MotionListHost)
        return;
    m_MotionListHost->RemoveAllChildren();

    const auto library = GetAjianSkillLibrary();
    std::size_t visible = 0u;
    for (const AjianSkillPreset& preset : library)
    {
        if (!MatchesSkillFilter(preset, m_SearchQuery, m_CategoryFilter))
            continue;
        ++visible;

        auto item = std::make_unique<Button>();
        item->AddClass("small");
        item->AddClass("secondary");
        item->AddClass("ajian-motion-item");
        if (m_Draft.UseSkillPreset && m_Draft.SkillPresetIndex == preset.Index)
            item->AddClass("ajian-motion-item-active");

        const std::string label =
            "[" + std::string(AjianSkillCategoryToString(preset.Category)) + "] " +
            preset.Title + " · " + FormatFixed(preset.DurationSeconds, 1) + "s";
        item->SetText(label);
        item->SetTooltip(std::string(preset.Id) + " — " + preset.Note);
        const std::int32_t presetIdx = preset.Index;
        item->SetOnClick([this, presetIdx](UIEvent&) { SelectSkillPreset(presetIdx); });
        m_MotionListHost->AddChild(std::move(item));
    }

    if (visible == 0u)
    {
        auto empty = std::make_unique<Label>();
        empty->AddClass("ajian-empty-list");
        empty->SetText("No matching skills found.");
        m_MotionListHost->AddChild(std::move(empty));
    }

    if (auto* countLabel = FindById<Label>("AjianLibraryCount"_sid).Get())
    {
        countLabel->SetText(std::to_string(visible) + " / " + std::to_string(library.size()) + " motions");
    }
}

void AjianMotionPanel::SelectCatalogMotion(const std::string& motionId)
{
    const auto& catalog = GetAjianCatalogMotions();
    const auto it = std::find_if(catalog.begin(), catalog.end(),
                                 [&](const AjianCatalogMotion& m) { return m.Id == motionId; });
    if (it == catalog.end())
        return;
    const AjianCatalogMotion item = *it;
    if (IsAjianLibraryMotionCached(item))
    {
        LoadMotionFromPath(GetAjianLibraryCachePath(item).generic_string());
        PopulateCatalogList();
        return;
    }

    SetStatus("Downloading MIT motion " + item.Title + "…");
    std::weak_ptr<bool> alive = m_Alive;
    FetchAjianLibraryMotionAsync(
        item,
        [this, alive, item](bool ok, const std::filesystem::path& localPath, const std::string& error) {
            PostSafeAction([this, alive, item, ok, localPath, error] {
                if (!alive.lock())
                    return;
                if (!ok)
                {
                    SetStatus("Download failed for " + item.Title + ": " + error);
                    return;
                }
                Editor::EditorSceneCommands::Get().RegisterImportedAssets({localPath});
                LoadMotionFromPath(localPath.generic_string());
                PopulateCatalogList();
            });
        });
}

void AjianMotionPanel::PopulateCatalogList()
{
    if (!m_CatalogListHost)
        return;
    m_CatalogListHost->RemoveAllChildren();

    const auto& catalog = GetAjianCatalogMotions();
    constexpr std::size_t kMaxShown = 60u;
    std::size_t totalMatches = 0u;
    std::size_t shown = 0u;
    for (const AjianCatalogMotion& item : catalog)
    {
        if (!MatchesAjianCatalogFilter(item, m_CatalogSearchQuery, m_CatalogCategoryFilter))
            continue;
        ++totalMatches;
        if (shown >= kMaxShown)
            continue;
        ++shown;

        const bool cached = IsAjianLibraryMotionCached(item);
        auto btn = std::make_unique<Button>();
        btn->AddClass("small");
        btn->AddClass("secondary");
        btn->AddClass("ajian-motion-item");
        if (m_Draft.UseClipPlayback && !m_Draft.GetClipPathView().empty() &&
            m_Draft.GetClipPathView().find(item.BvhRelPath) != std::string_view::npos)
            btn->AddClass("ajian-motion-item-active");
        std::string label = "[" + item.Category + "] " + item.Title + " · " +
                            FormatFixed(item.DurationSeconds, 1) + "s";
        if (cached)
            label += " [Cached]";
        btn->SetText(label);
        btn->SetTooltip(item.Id + " (MIT) — " + item.Description +
                        (cached ? " (Click to play)" : " (Click to download & play)"));
        const std::string id = item.Id;
        btn->SetOnClick([this, id](UIEvent&) { SelectCatalogMotion(id); });
        m_CatalogListHost->AddChild(std::move(btn));
    }

    if (totalMatches == 0u)
    {
        auto empty = std::make_unique<Label>();
        empty->AddClass("ajian-empty-list");
        empty->SetText(catalog.empty() ? "Catalog index.csv not found." : "No matching MIT library motions.");
        m_CatalogListHost->AddChild(std::move(empty));
    }
    if (m_CatalogCountReadout)
    {
        std::string text = std::to_string(totalMatches) + " / " + std::to_string(catalog.size()) + " motions";
        if (totalMatches > kMaxShown)
            text += " (showing first " + std::to_string(kMaxShown) + ")";
        m_CatalogCountReadout->SetText(text);
    }
}

void AjianMotionPanel::RebuildControls()
{
    auto* host = FindById<UIElement>("AjianControlsHost"_sid).Get();
    if (!host)
        return;
    InspectorDrag::FinalizeAndClearLabelDragState();
    m_MotionListHost = nullptr;
    m_CatalogListHost = nullptr;
    m_CatalogCountReadout = nullptr;
    m_MotionNoteCard = nullptr;
    m_ElapsedReadout = nullptr;
    m_MappedBonesReadout = nullptr;
    m_SolverReadout = nullptr;
    m_PromptReadout = nullptr;
    m_ExportStatusReadout = nullptr;
    host->RemoveAllChildren();

    auto makeFoldout = [&](const std::string& key, const char* title) -> UIElement* {
        auto fold = std::make_unique<Foldout>();
        fold->SetTitle(title);
        fold->AddClass("rp-foldout");
        fold->AddClass("inspector-component-section");
        if (key == "library" || key == "catalog") fold->SetIconClass("ajian-sec-icon-library");
        else if (key == "playback") fold->SetIconClass("ajian-sec-icon-playback");
        else if (key == "stride") fold->SetIconClass("ajian-sec-icon-stride");
        else if (key == "gestures") fold->SetIconClass("ajian-sec-icon-gestures");
        else if (key == "sparse") fold->SetIconClass("ajian-sec-icon-sparse");
        else if (key == "stage") fold->SetIconClass("ajian-sec-icon-stage");
        else if (key == "io") fold->SetIconClass("ajian-sec-icon-io");
        if (UIElement* titleEl = InspectorDrag::FindChildByClass(fold->GetHeader(), "foldout-title"))
            titleEl->AddClass("inspector-component-section-title");
        const bool expanded = m_SectionExpanded.contains(key) ? m_SectionExpanded[key] : true;
        fold->SetExpanded(expanded);
        fold->SetOnExpandedChanged([this, key](Foldout&, bool nowExpanded) {
            m_SectionExpanded[key] = nowExpanded;
        });
        UIElement* body = fold->GetContentContainer();
        host->AddChild(std::move(fold));
        return body;
    };

    auto addSlider = [&](UIElement* parent, const char* label, float initial, float minV, float maxV, float defV,
                         const char* unit, const char* tip,
                         std::function<void(Comp&, float)> setter) {
        const auto row = InspectorDrag::AddFloatSliderRow(
            parent, label, initial, minV, maxV,
            [this, label, setter](float v) {
                ApplyParamEdit(std::string("Change ") + label, [setter, v](Comp& c) { setter(c, v); }, false);
            },
            [this, label, setter](float v) {
                ApplyParamEdit(std::string("Change ") + label, [setter, v](Comp& c) { setter(c, v); }, true);
            },
            tip, unit);
        InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, defV);
    };

    // 1. Motion & Skills65 Library
    if (UIElement* body = makeFoldout("library", "Motion & Skills Library"))
    {
        auto listScroll = std::make_unique<ScrollView>();
        listScroll->AddClass("ajian-motion-scroll");
        auto listContainer = std::make_unique<UIElement>();
        listContainer->AddClass("ajian-motion-list");
        m_MotionListHost = listContainer.get();
        listScroll->AddContent(std::move(listContainer));
        body->AddChild(std::move(listScroll));
        PopulateMotionList();

        if (UIElement* cell = InspectorUI::AddActionRowButtons(
                body, "ajian-library-actions",
                {
                    {"Freeform Gait", "Exit preset mode and evaluate procedural gait directly", [this] {
                        SetFreeformGaitMode();
                    }},
                }))
            cell->AddClass("ajian-button-group");

        m_MotionNoteCard = InspectorUI::AddInfoCard(body, FormatActiveMotionNote(m_Draft));
        m_SolverReadout = InspectorUI::AddReadoutRow(body, "Active Solver", nullptr, "Procedural Gait", nullptr);
    }

    // 1b. Upstream 500-Motion MIT Library (commercial use permitted, fetched on demand)
    if (UIElement* body = makeFoldout("catalog", "Motion Library (500 MIT Motions)"))
    {
        InspectorUI::AddInfoCard(
            body,
            "All 500 standalone BVH motion tracks are MIT-licensed (commercial use allowed). Clicking an uncached clip downloads it once into Assets/Exports/AjianMotion/Library/.");
        auto search = std::make_unique<SearchFieldWithFilter>();
        SearchFieldWithFilter* searchRaw = search.get();
        searchRaw->AddClass("ajian-inspector-search");
        searchRaw->SetPlaceholder("Search 500 MIT motions (e.g. swim, vault, wave)");
        searchRaw->SetFilterOptions(BuildAjianCatalogCategoryOptions(), 0);
        searchRaw->SetValue(m_CatalogSearchQuery);
        searchRaw->SetOnQueryChanging([this](const std::string& q) {
            m_CatalogSearchQuery = q;
            PopulateCatalogList();
        });
        searchRaw->SetOnQueryChanged([this](const std::string& q) {
            m_CatalogSearchQuery = q;
            PopulateCatalogList();
        });
        searchRaw->SetOnFilterChanged([this](const std::string& cat) {
            m_CatalogCategoryFilter = cat.empty() ? "all" : cat;
            PopulateCatalogList();
        });
        body->AddChild(std::move(search));
        m_CatalogCountReadout = InspectorUI::AddReadoutRow(body, "Catalog Matches", nullptr, "500 motions", nullptr);

        auto catScroll = std::make_unique<ScrollView>();
        catScroll->AddClass("ajian-motion-scroll");
        auto catList = std::make_unique<UIElement>();
        catList->AddClass("ajian-motion-list");
        m_CatalogListHost = catList.get();
        catScroll->AddContent(std::move(catList));
        body->AddChild(std::move(catScroll));
        PopulateCatalogList();
    }

    // 2. Timeline & Playback
    if (UIElement* body = makeFoldout("playback", "Timeline & Playback"))
    {
        const std::vector<Dropdown::Option> speedOptions = {
            {"0.25", "0.25x"},
            {"0.50", "0.5x"},
            {"0.75", "0.75x"},
            {"1.00", "1.0x"},
            {"1.50", "1.5x"},
        };
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body, "Playback Speed", speedOptions, NearestSpeedPresetIndex(m_Draft.PlaybackSpeed),
                "Playback speed multiplier matching upstream viewer presets."))
        {
            dd->SetOnValueChanged([this](const std::string& val) {
                float speed = 1.0f;
                try { speed = std::stof(val); } catch (...) { speed = 1.0f; }
                ApplyParamEdit("Change Playback Speed", [speed](Comp& c) { c.PlaybackSpeed = speed; }, true);
            });
        }

        const float maxDur = std::max(0.25f, m_Draft.DurationSeconds);
        addSlider(body, "Scrub Time", std::clamp(m_Draft.ElapsedSeconds, 0.0f, maxDur), 0.0f, maxDur, 0.0f, "s",
                  "Seek directly to a timestamp along the active clip or procedural cycle.",
                  [](Comp& c, float v) {
                      c.RequestSeek(v);
                      c.ElapsedSeconds = v;
                  });

        m_ElapsedReadout = InspectorUI::AddReadoutRow(body, "Elapsed / Length", nullptr, "0.00 / 4.00 s", nullptr);
        m_MappedBonesReadout = InspectorUI::AddReadoutRow(body, "Mapped Bones", nullptr, "0 bones", nullptr);
    }

    // 3. Stride & Steering (upstream strideBar)
    if (UIElement* body = makeFoldout("stride", "Stride & Steering"))
    {
        UIElement* travelRow = InspectorUI::AddRow(body);
        InspectorUI::AddLabel(travelRow, "Travel Direction",
                              "Steer locomotion path straight, turning left, or turning right.");
        UIElement* travelCell = InspectorUI::AddFieldContainer(travelRow);
        auto seg = std::make_unique<UIElement>();
        seg->AddClass("ajian-segmented-row");

        const std::array<std::pair<Components::AjianTravelDirection, const char*>, 3> dirs = {{
            {Components::AjianTravelDirection::Straight, "Straight"},
            {Components::AjianTravelDirection::TurnLeft, "Turn Left"},
            {Components::AjianTravelDirection::TurnRight, "Turn Right"},
        }};
        for (const auto& [dir, text] : dirs)
        {
            auto btn = std::make_unique<Button>();
            btn->AddClass("small");
            btn->AddClass("secondary");
            btn->AddClass("ajian-action-btn");
            if (m_Draft.TravelDirection == dir)
                btn->AddClass("ajian-btn-active");
            btn->SetText(text);
            btn->SetOnClick([this, dir](UIEvent&) {
                ApplyParamEdit("Change Travel Direction", [dir](Comp& c) { c.TravelDirection = dir; }, true);
                ScheduleRebuild();
            });
            seg->AddChild(std::move(btn));
        }
        travelCell->AddChild(std::move(seg));

        const std::vector<Dropdown::Option> modes = {
            {"0", "Idle"}, {"1", "Walk"}, {"2", "Run"}, {"3", "Sprint"},
            {"4", "Wave"}, {"5", "Reach"}, {"6", "Turn"},
        };
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body, "Gait Mode", modes, static_cast<int>(m_Draft.Mode),
                "Base procedural locomotion or stance mode."))
        {
            dd->SetOnValueChanged([this](const std::string& val) {
                int idx = 1;
                try { idx = std::stoi(val); } catch (...) { idx = 1; }
                const auto mode = static_cast<Components::AjianGaitModeId>(std::clamp(idx, 0, 6));
                ApplyParamEdit("Change Gait Mode", [mode](Comp& c) {
                    c.Mode = mode;
                    c.UseSkillPreset = false;
                    c.UseClipPlayback = false;
                    c.SparseReconstructionMode = false;
                    c.SkillPresetIndex = -1;
                }, true);
                SetStatus(std::string("Gait mode: ") + AjianGaitModeToString(static_cast<AjianGaitMode>(idx)));
                PopulateMotionList();
            });
        }

        addSlider(body, "Stride Length", m_Draft.StrideLength, 0.0f, 1.8f, 0.72f, "m",
                  "Forward stride scaling.", [](Comp& c, float v) { c.StrideLength = v; });
        addSlider(body, "Cadence", m_Draft.CadenceHz, 0.1f, 4.5f, 1.65f, "Hz",
                  "Gait cycle frequency.", [](Comp& c, float v) { c.CadenceHz = v; });
        addSlider(body, "Step Height", m_Draft.StepHeight, 0.0f, 0.45f, 0.14f, "m",
                  "Swing-phase knee lift.", [](Comp& c, float v) { c.StepHeight = v; });
        addSlider(body, "Arm Swing", m_Draft.ArmSwing, 0.0f, 1.8f, 0.65f, "",
                  "Opposite-phase arm swing.", [](Comp& c, float v) { c.ArmSwing = v; });
        addSlider(body, "Hip Bounce", m_Draft.HipBounce, 0.0f, 0.15f, 0.04f, "m",
                  "Vertical pelvis oscillation.", [](Comp& c, float v) { c.HipBounce = v; });
        addSlider(body, "Hip Sway", m_Draft.HipSway, 0.0f, 0.15f, 0.03f, "m",
                  "Lateral pelvis weight shift.", [](Comp& c, float v) { c.HipSway = v; });
        addSlider(body, "Torso Lean", m_Draft.TorsoLeanDegrees, -20.0f, 35.0f, 6.0f, "deg",
                  "Forward spine lean.", [](Comp& c, float v) { c.TorsoLeanDegrees = v; });
        addSlider(body, "Turn Rate", m_Draft.TurnRateDegreesPerSec, -180.0f, 180.0f, 45.0f, "deg/s",
                  "Angular turn rate for Turn mode and curved travel arcs.",
                  [](Comp& c, float v) { c.TurnRateDegreesPerSec = v; });
    }

    // 4. Editable Gestures
    if (UIElement* body = makeFoldout("gestures", "Editable Gestures"))
    {
        const std::vector<Dropdown::Option> gestures = {
            {"0", "None"},
            {"1", "Wave"},
            {"2", "Point"},
            {"3", "Beckon"},
            {"4", "Salute"},
            {"5", "Chop / Cut"},
            {"6", "Cheer"},
            {"7", "Think"},
        };
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body, "Gesture Preset", gestures, static_cast<int>(m_Draft.GesturePreset),
                "Upper-body gesture layered additively onto the active motion."))
        {
            dd->SetOnValueChanged([this](const std::string& val) {
                int idx = 0;
                try { idx = std::stoi(val); } catch (...) { idx = 0; }
                const auto preset = static_cast<Components::AjianGesturePreset>(std::clamp(idx, 0, 7));
                ApplyParamEdit("Change Gesture Preset", [preset](Comp& c) {
                    c.GesturePreset = preset;
                    if (preset != Components::AjianGesturePreset::None && c.GestureWeight <= 0.01f)
                        c.GestureWeight = 0.85f;
                }, true);
                ScheduleRebuild();
            });
        }

        addSlider(body, "Gesture Weight", m_Draft.GestureWeight, 0.0f, 1.0f, 0.0f, "",
                  "Blend weight of the editable gesture overlay.",
                  [](Comp& c, float v) { c.GestureWeight = v; });
        addSlider(body, "Gesture Speed", m_Draft.GestureSpeed, 0.2f, 4.0f, 1.25f, "Hz",
                  "Oscillation tempo of the gesture overlay.",
                  [](Comp& c, float v) { c.GestureSpeed = v; });
    }

    // 5. Sparse Pose Reconstruction (7 / 13 / 21)
    if (UIElement* body = makeFoldout("sparse", "Sparse Pose Reconstruction (7 / 13 / 21)"))
    {
        InspectorDrag::AddToggleRow(
            body, "Sparse Mode", m_Draft.SparseReconstructionMode,
            [this](bool v) {
                ApplyParamEdit("Toggle Sparse Reconstruction", [v](Comp& c) {
                    c.SparseReconstructionMode = v;
                    if (v)
                    {
                        c.UseSkillPreset = false;
                        c.UseClipPlayback = false;
                    }
                }, true);
                ScheduleRebuild();
            },
            "Reconstruct full-body pose live from sparse Head, Hands, and Feet targets.");

        UIElement* densityRow = InspectorUI::AddRow(body);
        InspectorUI::AddLabel(densityRow, "Input Poses",
                              "Select sparse input pose density: 7 (core), 13 (+clavicles/ankles), or 21 (full conditioning).");
        UIElement* densityCell = InspectorUI::AddFieldContainer(densityRow);
        auto seg = std::make_unique<UIElement>();
        seg->AddClass("ajian-segmented-row");

        const std::array<std::pair<Components::AjianSparseInputDensity, const char*>, 3> densities = {{
            {Components::AjianSparseInputDensity::Poses7, "7 Poses"},
            {Components::AjianSparseInputDensity::Poses13, "13 Poses"},
            {Components::AjianSparseInputDensity::Poses21, "21 Poses"},
        }};
        for (const auto& [d, text] : densities)
        {
            auto btn = std::make_unique<Button>();
            btn->AddClass("small");
            btn->AddClass("secondary");
            btn->AddClass("ajian-action-btn");
            if (m_Draft.SparsePoseCount == d)
                btn->AddClass("ajian-btn-active");
            btn->SetText(text);
            btn->SetOnClick([this, d](UIEvent&) {
                ApplyParamEdit("Change Sparse Pose Count", [d](Comp& c) { c.SparsePoseCount = d; }, true);
                ScheduleRebuild();
            });
            seg->AddChild(std::move(btn));
        }
        densityCell->AddChild(std::move(seg));

        addSlider(body, "Head X", m_Draft.SparseHeadTarget.x, -0.6f, 0.6f, 0.0f, "m", nullptr,
                  [](Comp& c, float v) { c.SparseHeadTarget.x = v; });
        addSlider(body, "Head Y", m_Draft.SparseHeadTarget.y, 0.9f, 2.1f, 1.62f, "m", nullptr,
                  [](Comp& c, float v) { c.SparseHeadTarget.y = v; });
        addSlider(body, "Head Z", m_Draft.SparseHeadTarget.z, -0.6f, 0.8f, 0.0f, "m", nullptr,
                  [](Comp& c, float v) { c.SparseHeadTarget.z = v; });

        addSlider(body, "Left Hand X", m_Draft.SparseLeftHandTarget.x, -1.0f, 0.5f, -0.35f, "m", nullptr,
                  [](Comp& c, float v) { c.SparseLeftHandTarget.x = v; });
        addSlider(body, "Left Hand Y", m_Draft.SparseLeftHandTarget.y, 0.2f, 2.1f, 1.12f, "m", nullptr,
                  [](Comp& c, float v) { c.SparseLeftHandTarget.y = v; });
        addSlider(body, "Left Hand Z", m_Draft.SparseLeftHandTarget.z, -0.6f, 0.9f, 0.25f, "m", nullptr,
                  [](Comp& c, float v) { c.SparseLeftHandTarget.z = v; });

        addSlider(body, "Right Hand X", m_Draft.SparseRightHandTarget.x, -0.5f, 1.0f, 0.35f, "m", nullptr,
                  [](Comp& c, float v) { c.SparseRightHandTarget.x = v; });
        addSlider(body, "Right Hand Y", m_Draft.SparseRightHandTarget.y, 0.2f, 2.1f, 1.12f, "m", nullptr,
                  [](Comp& c, float v) { c.SparseRightHandTarget.y = v; });
        addSlider(body, "Right Hand Z", m_Draft.SparseRightHandTarget.z, -0.6f, 0.9f, 0.25f, "m", nullptr,
                  [](Comp& c, float v) { c.SparseRightHandTarget.z = v; });

        addSlider(body, "Left Foot X", m_Draft.SparseLeftFootTarget.x, -0.6f, 0.3f, -0.10f, "m", nullptr,
                  [](Comp& c, float v) { c.SparseLeftFootTarget.x = v; });
        addSlider(body, "Left Foot Y", m_Draft.SparseLeftFootTarget.y, 0.0f, 0.7f, 0.06f, "m", nullptr,
                  [](Comp& c, float v) { c.SparseLeftFootTarget.y = v; });
        addSlider(body, "Left Foot Z", m_Draft.SparseLeftFootTarget.z, -0.6f, 0.6f, 0.0f, "m", nullptr,
                  [](Comp& c, float v) { c.SparseLeftFootTarget.z = v; });

        addSlider(body, "Right Foot X", m_Draft.SparseRightFootTarget.x, -0.3f, 0.6f, 0.10f, "m", nullptr,
                  [](Comp& c, float v) { c.SparseRightFootTarget.x = v; });
        addSlider(body, "Right Foot Y", m_Draft.SparseRightFootTarget.y, 0.0f, 0.7f, 0.06f, "m", nullptr,
                  [](Comp& c, float v) { c.SparseRightFootTarget.y = v; });
        addSlider(body, "Right Foot Z", m_Draft.SparseRightFootTarget.z, -0.6f, 0.6f, 0.0f, "m", nullptr,
                  [](Comp& c, float v) { c.SparseRightFootTarget.z = v; });

        if (UIElement* cell = InspectorUI::AddActionRowButtons(
                body, "ajian-sparse-reset-row",
                {
                    {"Reset Sparse Targets", "Restore default neutral sparse effector targets", [this] {
                        ApplyParamEdit("Reset Sparse Targets", [](Comp& c) {
                            const Comp defaults{};
                            c.SparseHeadTarget = defaults.SparseHeadTarget;
                            c.SparseLeftHandTarget = defaults.SparseLeftHandTarget;
                            c.SparseRightHandTarget = defaults.SparseRightHandTarget;
                            c.SparseLeftFootTarget = defaults.SparseLeftFootTarget;
                            c.SparseRightFootTarget = defaults.SparseRightFootTarget;
                        }, true);
                        ScheduleRebuild();
                    }},
                }))
            cell->AddClass("ajian-button-group");
    }

    // 6. Stage View & Display
    if (UIElement* body = makeFoldout("stage", "Stage View & Display"))
    {
        InspectorDrag::AddToggleRow(
            body, "Show Skeleton", m_Draft.ShowSkeleton,
            [this](bool v) { ApplyParamEdit("Toggle Show Skeleton", [v](Comp& c) { c.ShowSkeleton = v; }, true); },
            "Draw live 3D skeleton rig lines in Scene View gizmos.");
        InspectorDrag::AddToggleRow(
            body, "Show Actor", m_Draft.ShowActor,
            [this](bool v) { ApplyParamEdit("Toggle Show Actor", [v](Comp& c) { c.ShowActor = v; }, true); },
            "Toggle actor mesh presentation versus skeleton-focus gizmo styling.");
        InspectorDrag::AddToggleRow(
            body, "Show Scenery / Path", m_Draft.ShowSceneryPath,
            [this](bool v) { ApplyParamEdit("Toggle Scenery Path", [v](Comp& c) { c.ShowSceneryPath = v; }, true); },
            "Draw stride trajectory curve and footstep strike rings on the ground.");
        InspectorDrag::AddToggleRow(
            body, "Show Prop Trail", m_Draft.ShowPropTrail,
            [this](bool v) { ApplyParamEdit("Toggle Prop Trail", [v](Comp& c) { c.ShowPropTrail = v; }, true); },
            "Draw live 3D wrist/prop motion arc in Scene View.");
        InspectorDrag::AddToggleRow(
            body, "Focus Mode", m_Draft.FocusMode,
            [this](bool v) { ApplyParamEdit("Toggle Focus Mode", [v](Comp& c) { c.FocusMode = v; }, true); },
            "Flag stage metadata for uncluttered focus preview.");

        const std::vector<Dropdown::Option> camOptions = {
            {"0", "Front 0 deg"},
            {"1", "Angle 42 deg"},
            {"2", "Side 90 deg"},
            {"3", "Back 180 deg"},
        };
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body, "Camera Angle", camOptions, static_cast<int>(m_Draft.CameraPreset),
                "Recommended stage camera azimuth metadata."))
        {
            dd->SetOnValueChanged([this](const std::string& val) {
                int idx = 1;
                try { idx = std::stoi(val); } catch (...) { idx = 1; }
                const auto preset = static_cast<Components::AjianCameraPreset>(std::clamp(idx, 0, 3));
                ApplyParamEdit("Change Camera Preset", [preset](Comp& c) { c.CameraPreset = preset; }, true);
            });
        }
    }

    // 7. Import, Export & Prompt
    if (UIElement* body = makeFoldout("io", "Import, Export & Prompt"))
    {
        if (TextField* pathField = InspectorUI::AddTextRow(
                body, "Open Motion Path", m_OpenPathDraft,
                "Path to a 51-joint .json or .bvh motion file (absolute or relative to Assets/)."))
        {
            pathField->SetPlaceholder("Exports/AjianMotion/ajian_Walk.json");
            pathField->SetOnValueChanging([this](const std::string& v) { m_OpenPathDraft = v; });
            pathField->SetOnValueChanged([this](const std::string& v) { m_OpenPathDraft = v; });
        }

        if (UIElement* cell = InspectorUI::AddActionRowButtons(
                body, "ajian-import-row",
                {
                    {"Load Motion", "Import the specified 51-joint .json or .bvh clip onto the active rig", [this] {
                        LoadMotionFromPath(m_OpenPathDraft);
                    }},
                    {"Clear Clip", "Return from imported clip playback to procedural evaluation", [this] {
                        ClearLoadedMotion();
                    }},
                }))
            cell->AddClass("ajian-button-group");

        addSlider(body, "Export FPS", m_Draft.ExportFps, 12.0f, 120.0f, 30.0f, "fps",
                  "Frame rate for 51-joint JSON and BVH export.",
                  [](Comp& c, float v) { c.ExportFps = v; });

        if (UIElement* cell = InspectorUI::AddActionRowButtons(
                body, "ajian-export-row",
                {
                    {"Export 51-Joint JSON", "Write a 51-joint JSON clip under Assets/Exports/AjianMotion/", [this] {
                        ExportClip(true);
                    }},
                    {"Export BVH", "Write a BVH clip under Assets/Exports/AjianMotion/", [this] {
                        ExportClip(false);
                    }},
                    {"Copy Prompt Summary", "Copy structured motion prompt summary to clipboard", [this] {
                        CopyPromptSummary();
                    }},
                }))
            cell->AddClass("ajian-button-group");

        m_PromptReadout = InspectorUI::AddReadoutRow(
            body, "Prompt Summary", nullptr, BuildAjianPromptSummary(m_Draft), nullptr);
        m_ExportStatusReadout = InspectorUI::AddReadoutRow(body, "I/O Status", nullptr, "Ready", nullptr);
    }

    RefreshTransportChrome();
}

} // namespace GameEngine::AjianMotion
