#include "AjianMotionPanel.h"

#include "AjianExport.h"
#include "AjianGaitController.h"
#include "AjianMotionDemoRig.h"

#include "Assets/AssetManager.h"
#include "Components/HierarchyQueries.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "Editor/Registries/EditorSceneCommands.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Foldout.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/ScrollView.h"
#include "UndoRedo/IEditorCommand.h"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

namespace GameEngine::AjianMotion
{
namespace
{

using Comp = Components::AjianMotion;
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

    static void Notify(const PanelEditTarget&, Editor::EditChangeKind) {}
};

} // namespace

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

    if (auto* btn = FindById<Button>("AjianSpawnButton"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { SpawnDemoRig(); });
    if (auto* btn = FindById<Button>("AjianClearButton"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { ClearDemoRig(); });
    if (auto* btn = FindById<Button>("AjianPlayPauseButton"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { TogglePlayPause(); });
    if (auto* btn = FindById<Button>("AjianExportBvhButton"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { ExportClip(false); });
    if (auto* btn = FindById<Button>("AjianExportJsonButton"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { ExportClip(true); });

    RebuildControls();
}

void AjianMotionPanel::OnLayoutReconciled()
{
    OnLayoutBound();
}

void AjianMotionPanel::SetStatus(const std::string& message)
{
    if (auto* label = FindById<Label>("AjianStatusLabel"_sid).Get())
        label->SetText(message);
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

void AjianMotionPanel::TogglePlayPause()
{
    const bool nextPlaying = !m_Draft.Playing;
    ApplyParamEdit("Toggle Ajian Playback", [nextPlaying](Comp& c) { c.Playing = nextPlaying; }, true);
    if (auto* btn = FindById<Button>("AjianPlayPauseButton"_sid).Get())
        btn->SetText(nextPlaying ? "Pause" : "Play");
    SetStatus(nextPlaying ? "Playback resumed." : "Playback paused.");
}

void AjianMotionPanel::ExportClip(bool asJson)
{
    AjianGaitParams p;
    p.StrideLength = m_Draft.StrideLength;
    p.CadenceHz = m_Draft.CadenceHz;
    p.StepHeight = m_Draft.StepHeight;
    p.ArmSwing = m_Draft.ArmSwing;
    p.HipBounce = m_Draft.HipBounce;
    p.HipSway = m_Draft.HipSway;
    p.TorsoLeanDegrees = m_Draft.TorsoLeanDegrees;
    p.GestureWeight = m_Draft.GestureWeight;
    p.GestureSpeed = m_Draft.GestureSpeed;
    p.TurnRateDegreesPerSec = m_Draft.TurnRateDegreesPerSec;

    const auto mode = static_cast<AjianGaitMode>(static_cast<int>(m_Draft.Mode));
    const AjianMotionClip clip = BuildClipFromGait(mode, p, 2.0f, m_Draft.ExportFps,
                                                   std::string("Ajian_") + AjianGaitModeToString(mode));
    const std::string text = asJson ? ExportClipToJson51(clip, m_Draft.ExportFps)
                                    : ExportClipToBvh(clip, m_Draft.ExportFps);

    const std::filesystem::path dir =
        EngineCore::GetInstance().GetAssetManager().GetAssetRoot() / "Exports" / "AjianMotion";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    const std::string name = std::string("ajian_") + AjianGaitModeToString(mode) + (asJson ? ".json" : ".bvh");
    const std::filesystem::path outPath = dir / name;
    std::ofstream out(outPath, std::ios::binary | std::ios::trunc);
    if (!out.is_open())
    {
        SetStatus("Export failed: could not write " + outPath.filename().string());
        return;
    }
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    SetStatus("Exported " + outPath.string() + " (" + std::to_string(text.size()) + " bytes).");
}

void AjianMotionPanel::RebuildControls()
{
    auto* host = FindById<UIElement>("AjianControlsHost"_sid).Get();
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

    if (UIElement* body = makeFoldout("Locomotion & Mode"))
    {
        const std::vector<Dropdown::Option> modes = {
            {"0", "Idle"}, {"1", "Walk"}, {"2", "Run"}, {"3", "Sprint"},
            {"4", "Wave"}, {"5", "Reach"}, {"6", "Turn"},
        };
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body, "Mode", modes, static_cast<int>(m_Draft.Mode),
                "Active procedural locomotion or gesture mode."))
        {
            dd->SetOnValueChanged([this](const std::string& val) {
                int idx = 1;
                try { idx = std::stoi(val); } catch (...) { idx = 1; }
                const auto mode = static_cast<Components::AjianGaitModeId>(std::clamp(idx, 0, 6));
                ApplyParamEdit("Change Gait Mode", [mode](Comp& c) { c.Mode = mode; }, true);
                SetStatus(std::string("Gait mode: ") + AjianGaitModeToString(static_cast<AjianGaitMode>(idx)));
            });
        }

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

        addSlider("Stride Length", m_Draft.StrideLength, 0.0f, 1.8f, 0.72f, "m",
                  "Forward stride scaling.", [](Comp& c, float v) { c.StrideLength = v; });
        addSlider("Cadence", m_Draft.CadenceHz, 0.1f, 4.5f, 1.65f, "Hz",
                  "Gait cycle frequency.", [](Comp& c, float v) { c.CadenceHz = v; });
        addSlider("Step Height", m_Draft.StepHeight, 0.0f, 0.45f, 0.14f, "m",
                  "Swing-phase knee lift.", [](Comp& c, float v) { c.StepHeight = v; });
        addSlider("Arm Swing", m_Draft.ArmSwing, 0.0f, 1.8f, 0.65f, "",
                  "Opposite-phase arm swing.", [](Comp& c, float v) { c.ArmSwing = v; });
        addSlider("Hip Bounce", m_Draft.HipBounce, 0.0f, 0.15f, 0.04f, "m",
                  "Vertical pelvis oscillation.", [](Comp& c, float v) { c.HipBounce = v; });
        addSlider("Hip Sway", m_Draft.HipSway, 0.0f, 0.15f, 0.03f, "m",
                  "Lateral pelvis weight shift.", [](Comp& c, float v) { c.HipSway = v; });
        addSlider("Torso Lean", m_Draft.TorsoLeanDegrees, -20.0f, 35.0f, 6.0f, "deg",
                  "Forward spine lean.", [](Comp& c, float v) { c.TorsoLeanDegrees = v; });
        addSlider("Gesture Weight", m_Draft.GestureWeight, 0.0f, 1.0f, 0.0f, "",
                  "Additive wave gesture blend.", [](Comp& c, float v) { c.GestureWeight = v; });
        addSlider("Gesture Speed", m_Draft.GestureSpeed, 0.2f, 4.0f, 1.25f, "Hz",
                  "Gesture oscillation frequency.", [](Comp& c, float v) { c.GestureSpeed = v; });
        addSlider("Export FPS", m_Draft.ExportFps, 12.0f, 120.0f, 30.0f, "fps",
                  "Frame rate for BVH / 51-joint JSON export.", [](Comp& c, float v) { c.ExportFps = v; });
    }
}

} // namespace GameEngine::AjianMotion
