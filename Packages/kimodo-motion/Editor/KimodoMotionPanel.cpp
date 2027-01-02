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
#include "Inspectors/InspectorUIHelpers.h"
#include "Types/FormatNumber.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Foldout.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/ScrollView.h"
#include "UI/Controls/TextField.h"
#include "UndoRedo/History/EditChangeKind.h"
#include "UndoRedo/IEditorCommand.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <type_traits>
#include <vector>

namespace GameEngine::KimodoMotion
{
namespace
{

using Comp = Components::KimodoMotion;

static_assert(std::is_trivially_copyable_v<KimodoPanelState>,
              "KimodoPanelState must be trivially copyable for snapshot undo/redo.");

void CopyFixed(char* dst, size_t cap, std::string_view src)
{
    std::memset(dst, 0, cap);
    const size_t n = std::min(src.size(), cap - 1u);
    if (n > 0u)
        std::memcpy(dst, src.data(), n);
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

void DestroyEntitySubtree(ECS::World* world, ECS::EntityHandle root)
{
    if (!world || !root.IsValid() || !world->IsValid(root))
        return;
    Components::DestroySubtree(*world, root);
    Editor::EditorSceneCommands::Get().NotifyWorldStructureChanged(world);
}

} // namespace

struct KimodoMotionPanel::StateSnapshotTarget
{
    std::weak_ptr<KimodoPanelState> Target;
    std::weak_ptr<bool> Alive;
    KimodoMotionPanel* Panel = nullptr;

    static bool Capture(const StateSnapshotTarget& st,
                        Editor::UndoRedoService::SnapshotTarget::Snapshot& outBytes)
    {
        const auto ptr = st.Target.lock();
        if (!ptr)
            return false;
        outBytes.resize(sizeof(KimodoPanelState));
        std::memcpy(outBytes.data(), ptr.get(), sizeof(KimodoPanelState));
        return true;
    }

    static bool Apply(const StateSnapshotTarget& st,
                      const Editor::UndoRedoService::SnapshotTarget::Snapshot& bytes)
    {
        const auto ptr = st.Target.lock();
        if (!ptr || bytes.size() != sizeof(KimodoPanelState))
            return false;
        std::memcpy(ptr.get(), bytes.data(), sizeof(KimodoPanelState));
        return true;
    }

    static void Notify(const StateSnapshotTarget& st, Editor::EditChangeKind kind)
    {
        if (kind != Editor::EditChangeKind::UndoRedo || !st.Alive.lock() || !st.Panel)
            return;
        st.Panel->PostSafeAction([alive = st.Alive, panel = st.Panel] {
            if (alive.lock())
            {
                panel->SyncToTargetEntity();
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
                Panel->SyncToTargetEntity();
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
      m_State(std::make_shared<KimodoPanelState>()),
      m_Alive(std::make_shared<bool>(true))
{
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

    if (auto* genBtn = FindById<Button>("KmGenerateButton"_sid).Get())
    {
        genBtn->SetOnClick([this](UIEvent&) {
            RegenerateClip();
            SetStatus("Synthesized two-stage kinematic motion clip.");
        });
    }

    if (auto* playBtn = FindById<Button>("KmPlayButton"_sid).Get())
    {
        playBtn->SetOnClick([this](UIEvent&) {
            KimodoPanelState next = *m_State;
            next.Playing = !next.Playing;
            ApplyStateEdit("Toggle Playback", next, true);
            RebuildControls();
            RefreshDiagnostics();
            SetStatus(next.Playing ? "Preview playback enabled." : "Preview playback paused.");
        });
    }

    if (auto* exportBtn = FindById<Button>("KmExportBvhButton"_sid).Get())
        exportBtn->SetOnClick([this](UIEvent&) { ExportBvh(); });

    if (auto* resetBtn = FindById<Button>("KmResetButton"_sid).Get())
    {
        resetBtn->SetOnClick([this](UIEvent&) {
            ApplyStateEdit("Reset Kimodo Motion Defaults", KimodoPanelState{}, true);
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
            cmd->Prompt = m_State->Prompt;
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

void KimodoMotionPanel::SyncToTargetEntity()
{
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    const ECS::EntityHandle entity = ResolveTargetEntity(world);
    if (!world || !entity.IsValid())
        return;
    const Comp* existing = world->GetComponent<Comp>(entity);
    if (!existing)
        return;

    Comp next = *existing;
    next.Enabled = m_State->Enabled;
    next.SkeletonKind = m_State->SkeletonKind;
    next.Core30Only = m_State->Core30Only;
    next.Playing = m_State->Playing;
    next.Looping = m_State->Looping;
    next.ApplyRootMotion = m_State->ApplyRootMotion;
    next.DriveChildTransforms = m_State->DriveChildTransforms;
    next.FootLockEnabled = m_State->FootLockEnabled;
    next.UseHandConstraint = m_State->UseHandTarget;
    next.DurationSeconds = m_State->DurationSeconds;
    next.TargetSpeedMps = m_State->TargetSpeedMps;
    next.PlaybackSpeed = m_State->PlaybackSpeed;
    next.WaypointEndX = m_State->WaypointEndX;
    next.WaypointEndZ = m_State->WaypointEndZ;
    next.HandTargetX = m_State->HandTargetX;
    next.HandTargetY = m_State->HandTargetY;
    next.HandTargetZ = m_State->HandTargetZ;
    next.SetPrompt(m_State->Prompt);
    next.SetEndpoint(m_State->EndpointUrl);
    ++next.DirtyRevision;
    world->AddComponentImmediate(entity, next);
}

void KimodoMotionPanel::ApplyStateEdit(const char* label, const KimodoPanelState& next, bool commit)
{
    if (!m_ActiveEdit && std::memcmp(m_State.get(), &next, sizeof(KimodoPanelState)) == 0)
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

void KimodoMotionPanel::RebuildControls()
{
    auto* host = FindById<UIElement>("KmControlsHost"_sid).Get();
    if (!host)
        return;
    InspectorDrag::FinalizeAndClearLabelDragState();
    m_IntentReadout = nullptr;
    m_FramesReadout = nullptr;
    m_RootReadout = nullptr;
    m_ContactReadout = nullptr;
    host->RemoveAllChildren();

    auto makeFoldout = [&](const char* title) -> UIElement* {
        auto fold = std::make_unique<Foldout>();
        fold->SetTitle(title);
        fold->AddClass("rp-foldout");
        fold->AddClass("inspector-component-section");
        if (UIElement* titleEl = InspectorDrag::FindChildByClass(fold->GetHeader(), "foldout-title"))
            titleEl->AddClass("inspector-component-section-title");
        fold->SetExpanded(true);
        UIElement* body = fold->GetContentContainer();
        host->AddChild(std::move(fold));
        return body;
    };

    auto addSlider = [&](UIElement* parent, const char* label, float initial, float minV, float maxV, float defV,
                         const char* unit, const char* tip,
                         std::function<void(KimodoPanelState&, float)> setter, bool regenerate) {
        const auto row = InspectorDrag::AddFloatSliderRow(
            parent, label, initial, minV, maxV,
            [this, label, setter, regenerate](float v) {
                KimodoPanelState next = *m_State;
                setter(next, v);
                ApplyStateEdit(label, next, false);
                if (regenerate)
                    RegenerateClip();
                else
                    RefreshDiagnostics();
            },
            [this, label, setter, regenerate](float v) {
                KimodoPanelState next = *m_State;
                setter(next, v);
                ApplyStateEdit(label, next, true);
                if (regenerate)
                    RegenerateClip();
                else
                    RefreshDiagnostics();
            },
            tip, unit);
        InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, defV);
    };

    if (UIElement* body = makeFoldout("Rig & Prompt"))
    {
        InspectorDrag::AddToggleRow(
            body, "Enabled", m_State->Enabled,
            [this](bool v) {
                KimodoPanelState next = *m_State;
                next.Enabled = v;
                ApplyStateEdit("Toggle Kimodo Motion", next, true);
            },
            "Enable or disable two-stage kinematic motion synthesis on the active entity.");

        const std::vector<Dropdown::Option> rigOptions = {
            {"0", "SOMA (77 / 30 joints)"},
            {"1", "G1 (34 joints)"},
        };
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body, "Skeleton", rigOptions, static_cast<int>(m_State->SkeletonKind),
                "Clean-room humanoid or robotic skeleton layout."))
        {
            dd->SetOnValueChanged([this](const std::string& val) {
                KimodoPanelState next = *m_State;
                next.SkeletonKind = (val == "1") ? KimodoSkeletonKind::G1 : KimodoSkeletonKind::Soma;
                ApplyStateEdit("Change Kimodo Skeleton", next, true);
                RegenerateClip();
            });
        }

        InspectorDrag::AddToggleRow(
            body, "SOMA Core 30", m_State->Core30Only,
            [this](bool v) {
                KimodoPanelState next = *m_State;
                next.Core30Only = v;
                ApplyStateEdit("Toggle SOMA Core 30", next, true);
                RegenerateClip();
            },
            "Use the 30-joint core SOMA hierarchy instead of the full 77-joint rig.");

        if (TextField* prompt = InspectorUI::AddTextRow(
                body, "Motion Prompt", m_State->Prompt,
                "Keywords: walk, run, turn, reach, wave, crouch, pick up, balance."))
        {
            prompt->SetPlaceholder("walk, run, turn left, reach, wave, crouch, pick up");
            prompt->SetOnValueChanged([this](const std::string& val) {
                KimodoPanelState next = *m_State;
                CopyFixed(next.Prompt, sizeof(next.Prompt), val);
                ApplyStateEdit("Change Motion Prompt", next, true);
                RegenerateClip();
            });
        }

        if (TextField* endpoint = InspectorUI::AddTextRow(
                body, "External Endpoint", m_State->EndpointUrl,
                "Optional user-run motion inference server URL. Leave empty for local synthesis."))
        {
            endpoint->SetPlaceholder("Optional external server URL (empty = local)");
            endpoint->SetOnValueChanged([this](const std::string& val) {
                KimodoPanelState next = *m_State;
                CopyFixed(next.EndpointUrl, sizeof(next.EndpointUrl), val);
                ApplyStateEdit("Change Kimodo Endpoint", next, true);
            });
        }
    }

    if (UIElement* body = makeFoldout("Trajectory & Playback"))
    {
        InspectorDrag::AddToggleRow(
            body, "Playing", m_State->Playing,
            [this](bool v) {
                KimodoPanelState next = *m_State;
                next.Playing = v;
                ApplyStateEdit("Toggle Playing", next, true);
            });
        InspectorDrag::AddToggleRow(
            body, "Looping", m_State->Looping,
            [this](bool v) {
                KimodoPanelState next = *m_State;
                next.Looping = v;
                ApplyStateEdit("Toggle Looping", next, true);
            });
        InspectorDrag::AddToggleRow(
            body, "Apply Root Motion", m_State->ApplyRootMotion,
            [this](bool v) {
                KimodoPanelState next = *m_State;
                next.ApplyRootMotion = v;
                ApplyStateEdit("Toggle Root Motion", next, true);
            });
        InspectorDrag::AddToggleRow(
            body, "Drive Child Rig", m_State->DriveChildTransforms,
            [this](bool v) {
                KimodoPanelState next = *m_State;
                next.DriveChildTransforms = v;
                ApplyStateEdit("Toggle Child Rig", next, true);
            });
        addSlider(body, "Duration", m_State->DurationSeconds, 0.5f, 12.0f, 4.0f, "s",
                  "Total clip duration in seconds.",
                  [](KimodoPanelState& s, float v) { s.DurationSeconds = v; }, true);
        addSlider(body, "Target Speed", m_State->TargetSpeedMps, 0.0f, 5.0f, 1.35f, "m/s",
                  "Preferred locomotion speed along the Stage 1 trajectory.",
                  [](KimodoPanelState& s, float v) { s.TargetSpeedMps = v; }, true);
        addSlider(body, "Playback Speed", m_State->PlaybackSpeed, 0.0f, 3.0f, 1.0f, "x",
                  "Playback rate multiplier.",
                  [](KimodoPanelState& s, float v) { s.PlaybackSpeed = v; }, false);
        addSlider(body, "Waypoint End X", m_State->WaypointEndX, -8.0f, 8.0f, 0.0f, "m",
                  "Ground-plane X endpoint for Stage 1 trajectory.",
                  [](KimodoPanelState& s, float v) { s.WaypointEndX = v; }, true);
        addSlider(body, "Waypoint End Z", m_State->WaypointEndZ, -8.0f, 8.0f, 2.4f, "m",
                  "Ground-plane Z endpoint for Stage 1 trajectory.",
                  [](KimodoPanelState& s, float v) { s.WaypointEndZ = v; }, true);
        addSlider(body, "Scrub Time", m_State->ScrubTime, 0.0f, std::max(0.5f, m_State->DurationSeconds), 0.0f, "s",
                  "Preview time along the synthesized clip.",
                  [](KimodoPanelState& s, float v) { s.ScrubTime = v; }, false);
    }

    if (UIElement* body = makeFoldout("Constraints & IK"))
    {
        InspectorDrag::AddToggleRow(
            body, "Foot Contact Lock", m_State->FootLockEnabled,
            [this](bool v) {
                KimodoPanelState next = *m_State;
                next.FootLockEnabled = v;
                ApplyStateEdit("Toggle Foot Contact Lock", next, true);
                RegenerateClip();
            },
            "Lock planted feet during stance phases using two-bone leg IK.");
        InspectorDrag::AddToggleRow(
            body, "Hand IK Target", m_State->UseHandTarget,
            [this](bool v) {
                KimodoPanelState next = *m_State;
                next.UseHandTarget = v;
                ApplyStateEdit("Toggle Hand IK Target", next, true);
                RegenerateClip();
            },
            "Apply an analytical two-bone reach target to the right hand.");
        addSlider(body, "Hand Target X", m_State->HandTargetX, -1.5f, 1.5f, 0.35f, "m", nullptr,
                  [](KimodoPanelState& s, float v) { s.HandTargetX = v; }, true);
        addSlider(body, "Hand Target Y", m_State->HandTargetY, 0.2f, 2.2f, 1.28f, "m", nullptr,
                  [](KimodoPanelState& s, float v) { s.HandTargetY = v; }, true);
        addSlider(body, "Hand Target Z", m_State->HandTargetZ, -1.5f, 1.5f, 0.42f, "m", nullptr,
                  [](KimodoPanelState& s, float v) { s.HandTargetZ = v; }, true);
    }

    if (UIElement* body = makeFoldout("Synthesized Diagnostics"))
    {
        m_IntentReadout = InspectorUI::AddReadoutRow(body, "Parsed Intent", nullptr, "Walk", nullptr);
        m_FramesReadout = InspectorUI::AddReadoutRow(body, "Frame Count", nullptr, "0", nullptr);
        m_RootReadout = InspectorUI::AddReadoutRow(body, "Root Position", nullptr, "0.00, 0.00, 0.00", nullptr);
        m_ContactReadout = InspectorUI::AddReadoutRow(body, "Contacts (L / R)", nullptr, "Locked / Locked", nullptr);
    }
}

void KimodoMotionPanel::RegenerateClip()
{
    KimodoMotionRequest req;
    req.SkeletonKind = m_State->SkeletonKind;
    req.Core30Only = m_State->Core30Only;
    req.Prompt = m_State->Prompt;
    req.DurationSeconds = std::max(0.25f, m_State->DurationSeconds);
    req.Fps = 30.0f;
    req.TargetSpeedMps = m_State->TargetSpeedMps;
    req.FootLockEnabled = m_State->FootLockEnabled;

    const KimodoMotionIntent intent = ParseKimodoPromptIntent(req.Prompt);
    if ((intent == KimodoMotionIntent::Walk || intent == KimodoMotionIntent::Run) &&
        (std::fabs(m_State->WaypointEndX) > 1e-3f || std::fabs(m_State->WaypointEndZ) > 1e-3f))
    {
        req.Waypoints = {
            {0.0f, 0.0f, 0.0f, 0.0f, false},
            {req.DurationSeconds, m_State->WaypointEndX, m_State->WaypointEndZ, 0.0f, false},
        };
    }

    if (m_State->UseHandTarget)
    {
        req.EndEffectorConstraints.push_back({
            req.DurationSeconds * 0.5f,
            Animation::HumanBone::RightHand,
            Mathematics::Vector3(m_State->HandTargetX, m_State->HandTargetY, m_State->HandTargetZ),
            1.0f});
    }

    RemoteKimodoMotionProvider provider;
    KimodoRemoteEndpointConfig cfg;
    cfg.EndpointUrl = m_State->EndpointUrl;
    cfg.Enabled = !cfg.EndpointUrl.empty();
    cfg.SkeletonKind = m_State->SkeletonKind;
    cfg.Core30Only = m_State->Core30Only;
    provider.SetConfig(cfg);
    provider.GenerateClip(req, m_CurrentClip, nullptr);

    RefreshDiagnostics();
}

void KimodoMotionPanel::RefreshDiagnostics()
{
    if (m_IntentReadout)
        m_IntentReadout->SetText(KimodoMotionIntentToString(m_CurrentClip.Intent));
    if (m_FramesReadout)
        m_FramesReadout->SetText(std::to_string(m_CurrentClip.Frames.size()));

    Animation::CanonicalHumanoidPose pose;
    KimodoTrajectorySample root;
    if (SampleKimodoClip(m_CurrentClip, m_State->ScrubTime, true, pose, root))
    {
        if (m_RootReadout)
        {
            m_RootReadout->SetText(FormatFixed(root.RootX, 2) + ", " +
                                   FormatFixed(root.RootY, 2) + ", " +
                                   FormatFixed(root.RootZ, 2));
        }
        if (m_ContactReadout)
        {
            m_ContactReadout->SetText(std::string(root.LeftFootContact ? "Locked" : "Swing") + " / " +
                                      std::string(root.RightFootContact ? "Locked" : "Swing"));
        }
    }
}

void KimodoMotionPanel::ExportBvh()
{
    std::string bvh;
    if (!ExportKimodoMotionToBvh(m_CurrentClip, bvh))
    {
        SetStatus("Nothing to export. Generate a clip first.");
        return;
    }
    const std::filesystem::path outPath =
        EngineCore::GetInstance().GetAssetManager().GetAssetRoot() / "Exports" / "KimodoMotion" / "kimodo_panel_export.bvh";
    std::error_code ec;
    std::filesystem::create_directories(outPath.parent_path(), ec);
    std::ofstream out(outPath, std::ios::binary | std::ios::trunc);
    out.write(bvh.data(), static_cast<std::streamsize>(bvh.size()));
    SetStatus(out.good()
        ? ("Exported BVH to " + outPath.generic_string())
        : "Failed to write BVH file.");
}

void KimodoMotionPanel::SetStatus(const std::string& message)
{
    if (auto* l = FindById<Label>("KmStatusLabel"_sid).Get())
        l->SetText(message);
}

} // namespace GameEngine::KimodoMotion
