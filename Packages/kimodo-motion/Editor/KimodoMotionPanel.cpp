#include "KimodoMotionPanel.h"

#include "KimodoBridge.h"
#include "KimodoDemoSpawner.h"

#include "Assets/AssetManager.h"
#include "Components/HierarchyQueries.h"
#include "Core/Engine.h"
#include "Editor/Registries/EditorSceneCommands.h"
#include "Types/FormatNumber.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/Slider.h"
#include "UI/Controls/TextField.h"
#include "UI/Controls/Toggle.h"
#include "UndoRedo/History/EditChangeKind.h"
#include "UndoRedo/IEditorCommand.h"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <type_traits>

namespace GameEngine::KimodoMotion
{
namespace
{

static_assert(std::is_trivially_copyable_v<KimodoPanelState>,
              "KimodoPanelState must be trivially copyable for snapshot undo/redo.");

void CopyFixed(char* dst, size_t cap, std::string_view src)
{
    std::memset(dst, 0, cap);
    const size_t n = std::min(src.size(), cap - 1u);
    if (n > 0u)
        std::memcpy(dst, src.data(), n);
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
        if (!ptr) return false;
        outBytes.resize(sizeof(KimodoPanelState));
        std::memcpy(outBytes.data(), ptr.get(), sizeof(KimodoPanelState));
        return true;
    }

    static bool Apply(const StateSnapshotTarget& st,
                      const Editor::UndoRedoService::SnapshotTarget::Snapshot& bytes)
    {
        const auto ptr = st.Target.lock();
        if (!ptr || bytes.size() != sizeof(KimodoPanelState)) return false;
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
                panel->RefreshControlsFromState();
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
            Panel->SetStatus(report.Summary);
    }

    void Undo() override
    {
        ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
        DestroyEntitySubtree(world, SpawnedRoot);
        SpawnedRoot = {};
        if (Alive.lock() && Panel)
            Panel->SetStatus(SpawnAllFive ? "Removed 5-demo showcase stage." : "Removed Kimodo demo humanoid.");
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
    if (auto* dd = FindById<Dropdown>("KmSkeletonDropdown"_sid).Get())
    {
        dd->SetOptions({
            {"0", "SOMA (77 / 30 joints)"},
            {"1", "G1 (34 joints)"},
        }, static_cast<int>(m_State->SkeletonKind));
        dd->SetOnValueChanged([this](const std::string& val) {
            KimodoPanelState next = *m_State;
            next.SkeletonKind = (val == "1") ? KimodoSkeletonKind::G1 : KimodoSkeletonKind::Soma;
            ApplyStateEdit("Change Kimodo Skeleton", next);
            RegenerateClip();
        });
    }

    if (auto* toggle = FindById<Toggle>("KmCore30Toggle"_sid).Get())
    {
        toggle->SetOnValueChanged([this](bool v) {
            KimodoPanelState next = *m_State;
            next.Core30Only = v;
            ApplyStateEdit("Toggle SOMA Core 30", next);
            RegenerateClip();
        });
    }

    if (auto* prompt = FindById<TextField>("KmPromptField"_sid).Get())
    {
        prompt->SetPlaceholder("walk, run, turn left, reach, wave, crouch, pick up, balance");
        prompt->SetOnValueChanged([this](const std::string& val) {
            KimodoPanelState next = *m_State;
            CopyFixed(next.Prompt, sizeof(next.Prompt), val);
            ApplyStateEdit("Change Motion Prompt", next);
            RegenerateClip();
        });
    }

    if (auto* endpoint = FindById<TextField>("KmEndpointField"_sid).Get())
    {
        endpoint->SetPlaceholder("Optional external server URL (empty = local clean-room synthesis)");
        endpoint->SetOnValueChanged([this](const std::string& val) {
            KimodoPanelState next = *m_State;
            CopyFixed(next.EndpointUrl, sizeof(next.EndpointUrl), val);
            ApplyStateEdit("Change Kimodo Endpoint", next);
        });
    }

    auto bindSlider = [this](StringId id, float minV, float maxV, const char* label,
                             auto applyFn, bool regenerate) {
        if (auto* slider = FindById<Slider>(id).Get())
        {
            slider->SetMin(minV);
            slider->SetMax(maxV);
            slider->SetOnValueChanged([this, label, applyFn, regenerate](const float& v) {
                KimodoPanelState next = *m_State;
                applyFn(next, v);
                ApplyStateEdit(label, next);
                if (regenerate)
                    RegenerateClip();
                else
                    RefreshDiagnostics();
            });
        }
    };

    bindSlider("KmDurationSlider"_sid, 0.5f, 10.0f, "Change Motion Duration",
               [](KimodoPanelState& s, float v) { s.DurationSeconds = v; }, true);
    bindSlider("KmSpeedSlider"_sid, 0.0f, 5.0f, "Change Motion Speed",
               [](KimodoPanelState& s, float v) { s.TargetSpeedMps = v; }, true);
    bindSlider("KmWaypointXSlider"_sid, -8.0f, 8.0f, "Change Waypoint End X",
               [](KimodoPanelState& s, float v) { s.WaypointEndX = v; }, true);
    bindSlider("KmWaypointZSlider"_sid, -8.0f, 8.0f, "Change Waypoint End Z",
               [](KimodoPanelState& s, float v) { s.WaypointEndZ = v; }, true);
    bindSlider("KmHandXSlider"_sid, -1.2f, 1.2f, "Change Hand Target X",
               [](KimodoPanelState& s, float v) { s.HandTargetX = v; }, true);
    bindSlider("KmHandYSlider"_sid, 0.3f, 2.1f, "Change Hand Target Y",
               [](KimodoPanelState& s, float v) { s.HandTargetY = v; }, true);
    bindSlider("KmHandZSlider"_sid, -1.2f, 1.2f, "Change Hand Target Z",
               [](KimodoPanelState& s, float v) { s.HandTargetZ = v; }, true);
    bindSlider("KmTimelineSlider"_sid, 0.0f, 1.0f, "Scrub Motion Timeline",
               [](KimodoPanelState& s, float v) { s.ScrubTime = v * s.DurationSeconds; }, false);

    if (auto* fl = FindById<Toggle>("KmFootLockToggle"_sid).Get())
    {
        fl->SetOnValueChanged([this](bool v) {
            KimodoPanelState next = *m_State;
            next.FootLockEnabled = v;
            ApplyStateEdit("Toggle Foot Contact Lock", next);
            RegenerateClip();
        });
    }
    if (auto* ht = FindById<Toggle>("KmHandTargetToggle"_sid).Get())
    {
        ht->SetOnValueChanged([this](bool v) {
            KimodoPanelState next = *m_State;
            next.UseHandTarget = v;
            ApplyStateEdit("Toggle Hand IK Target", next);
            RegenerateClip();
        });
    }

    if (auto* genBtn = FindById<Button>("KmGenerateButton"_sid).Get())
        genBtn->SetOnClick([this](UIEvent&) { RegenerateClip(); SetStatus("Synthesized two-stage kinematic motion clip."); });

    if (auto* playBtn = FindById<Button>("KmPlayButton"_sid).Get())
    {
        playBtn->SetOnClick([this](UIEvent&) {
            KimodoPanelState next = *m_State;
            next.Playing = !next.Playing;
            ApplyStateEdit("Toggle Playback", next);
            SetStatus(next.Playing ? "Preview playback enabled." : "Preview playback paused.");
        });
    }

    if (auto* exportBtn = FindById<Button>("KmExportBvhButton"_sid).Get())
        exportBtn->SetOnClick([this](UIEvent&) { ExportBvh(); });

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
            if (m_Undo) m_Undo->Execute(std::move(cmd));
            else cmd->Do();
        });
    }

    if (auto* spawnFive = FindById<Button>("KmSpawnAllFiveButton"_sid).Get())
    {
        spawnFive->SetOnClick([this](UIEvent&) {
            auto cmd = std::make_unique<SpawnDemoCommand>();
            cmd->Alive = m_Alive;
            cmd->Panel = this;
            cmd->SpawnAllFive = true;
            if (m_Undo) m_Undo->Execute(std::move(cmd));
            else cmd->Do();
        });
    }

    RefreshControlsFromState();
    RegenerateClip();
}

void KimodoMotionPanel::OnLayoutReconciled()
{
    OnLayoutBound();
}

void KimodoMotionPanel::ApplyStateEdit(const char* label, const KimodoPanelState& next)
{
    if (std::memcmp(m_State.get(), &next, sizeof(KimodoPanelState)) == 0)
        return;

    if (m_Undo)
    {
        StateSnapshotTarget target{m_State, m_Alive, this};
        auto edit = m_Undo->BeginInteractiveEdit(
            label,
            Editor::UndoRedoService::SnapshotTarget(
                target, &StateSnapshotTarget::Capture,
                &StateSnapshotTarget::Apply, &StateSnapshotTarget::Notify));
        edit.Preview([this, &next] { *m_State = next; });
        edit.Commit();
    }
    else
    {
        *m_State = next;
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

    RefreshControlsFromState();
    RefreshDiagnostics();
}

void KimodoMotionPanel::RefreshControlsFromState()
{
    if (auto* dd = FindById<Dropdown>("KmSkeletonDropdown"_sid).Get())
        dd->SetSelectedIndexWithoutNotify(static_cast<int>(m_State->SkeletonKind));
    if (auto* t = FindById<Toggle>("KmCore30Toggle"_sid).Get())
        t->SetValueWithoutNotify(m_State->Core30Only);
    if (auto* t = FindById<Toggle>("KmFootLockToggle"_sid).Get())
        t->SetValueWithoutNotify(m_State->FootLockEnabled);
    if (auto* t = FindById<Toggle>("KmHandTargetToggle"_sid).Get())
        t->SetValueWithoutNotify(m_State->UseHandTarget);
    if (auto* f = FindById<TextField>("KmPromptField"_sid).Get())
        f->SetValueWithoutNotify(m_State->Prompt);
    if (auto* f = FindById<TextField>("KmEndpointField"_sid).Get())
        f->SetValueWithoutNotify(m_State->EndpointUrl);

    if (auto* s = FindById<Slider>("KmDurationSlider"_sid).Get())
        s->SetValueWithoutNotify(m_State->DurationSeconds);
    if (auto* l = FindById<Label>("KmDurationValue"_sid).Get())
        l->SetText(FormatFixed(m_State->DurationSeconds, 1) + " s");
    if (auto* s = FindById<Slider>("KmSpeedSlider"_sid).Get())
        s->SetValueWithoutNotify(m_State->TargetSpeedMps);
    if (auto* l = FindById<Label>("KmSpeedValue"_sid).Get())
        l->SetText(FormatFixed(m_State->TargetSpeedMps, 2));
    if (auto* s = FindById<Slider>("KmWaypointXSlider"_sid).Get())
        s->SetValueWithoutNotify(m_State->WaypointEndX);
    if (auto* l = FindById<Label>("KmWaypointXValue"_sid).Get())
        l->SetText(FormatFixed(m_State->WaypointEndX, 2));
    if (auto* s = FindById<Slider>("KmWaypointZSlider"_sid).Get())
        s->SetValueWithoutNotify(m_State->WaypointEndZ);
    if (auto* l = FindById<Label>("KmWaypointZValue"_sid).Get())
        l->SetText(FormatFixed(m_State->WaypointEndZ, 2));
    if (auto* s = FindById<Slider>("KmHandXSlider"_sid).Get())
        s->SetValueWithoutNotify(m_State->HandTargetX);
    if (auto* s = FindById<Slider>("KmHandYSlider"_sid).Get())
        s->SetValueWithoutNotify(m_State->HandTargetY);
    if (auto* s = FindById<Slider>("KmHandZSlider"_sid).Get())
        s->SetValueWithoutNotify(m_State->HandTargetZ);

    const float u = (m_State->DurationSeconds > 1e-4f)
        ? std::clamp(m_State->ScrubTime / m_State->DurationSeconds, 0.0f, 1.0f)
        : 0.0f;
    if (auto* s = FindById<Slider>("KmTimelineSlider"_sid).Get())
        s->SetValueWithoutNotify(u);
    if (auto* l = FindById<Label>("KmTimelineValue"_sid).Get())
        l->SetText(FormatFixed(m_State->ScrubTime, 2) + " s");
}

void KimodoMotionPanel::RefreshDiagnostics()
{
    if (auto* l = FindById<Label>("KmIntentReadout"_sid).Get())
        l->SetText(KimodoMotionIntentToString(m_CurrentClip.Intent));
    if (auto* l = FindById<Label>("KmFramesReadout"_sid).Get())
        l->SetText(std::to_string(m_CurrentClip.Frames.size()));

    Animation::CanonicalHumanoidPose pose;
    KimodoTrajectorySample root;
    if (SampleKimodoClip(m_CurrentClip, m_State->ScrubTime, true, pose, root))
    {
        if (auto* l = FindById<Label>("KmRootReadout"_sid).Get())
        {
            l->SetText(FormatFixed(root.RootX, 2) + ", " +
                       FormatFixed(root.RootY, 2) + ", " +
                       FormatFixed(root.RootZ, 2));
        }
        if (auto* l = FindById<Label>("KmContactReadout"_sid).Get())
        {
            l->SetText(std::string(root.LeftFootContact ? "Locked" : "Swing") + " / " +
                       std::string(root.RightFootContact ? "Locked" : "Swing"));
        }
    }
    if (auto* l = FindById<Label>("KmTimelineValue"_sid).Get())
        l->SetText(FormatFixed(m_State->ScrubTime, 2) + " s");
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
        EngineCore::GetInstance().GetAssetManager().GetAssetRoot() / "Generated" / "KimodoMotion" / "kimodo_panel_export.bvh";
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
