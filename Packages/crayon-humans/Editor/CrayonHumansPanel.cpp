#include "CrayonHumansPanel.h"

#include "Assets/AssetManager.h"
#include "Components/HierarchyQueries.h"
#include "Core/Engine.h"
#include "CrayonCharacterPreset.h"
#include "CrayonHumansDemoRig.h"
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

namespace GameEngine::CrayonHumans
{
namespace
{

using Comp = Components::CrayonCharacter;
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

void ApplyArchetype(Comp& c, int index)
{
    const auto presets = GetBuiltInCrayonPresets();
    const std::size_t safe = std::min<std::size_t>(std::max(0, index), presets.size() - 1u);
    const CrayonBodySculptParams sculpt = presets[safe].ToSculptParams();
    c.ArchetypeIndex = static_cast<std::uint8_t>(safe);
    c.TargetRestPose = static_cast<std::uint8_t>(presets[safe].RestPose);
    c.HeightMeters = sculpt.HeightMeters;
    c.HeadScale = sculpt.HeadScale;
    c.ShoulderWidth = sculpt.ShoulderWidth;
    c.ArmLength = sculpt.ArmLength;
    c.LegLength = sculpt.LegLength;
}

} // namespace

struct CrayonHumansPanel::SpawnCommand final : public Editor::IEditorCommand
{
    std::weak_ptr<bool> Alive;
    CrayonHumansPanel* Panel = nullptr;
    Comp InitialState{};
    ECS::EntityHandle Spawned{};

    const char* GetName() const override { return "Spawn Crayon Character"; }
    std::string GetDescription() const override { return "Spawn Crayon Character"; }

    void Do() override
    {
        ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
        if (!world)
            return;
        const CrayonDemoSpawnReport report = SpawnCrayonDemoEntity(*world, {}, InitialState);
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
            Panel->SetStatus("Removed stylized character.");
        }
    }
};

struct CrayonHumansPanel::ClearCommand final : public Editor::IEditorCommand
{
    std::weak_ptr<bool> Alive;
    CrayonHumansPanel* Panel = nullptr;
    ECS::EntityHandle Target{};
    Comp SavedState{};

    const char* GetName() const override { return "Clear Crayon Character"; }
    std::string GetDescription() const override { return "Clear Crayon Character"; }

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
            Panel->SetStatus("Cleared stylized character.");
        }
    }

    void Undo() override
    {
        ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
        if (!world)
            return;
        const CrayonDemoSpawnReport report = SpawnCrayonDemoEntity(*world, {}, SavedState);
        Target = report.RootEntity;
        if (Alive.lock() && Panel)
        {
            Panel->m_SpawnedRoot = Target;
            Panel->SetStatus("Restored stylized character.");
        }
    }
};

CrayonHumansPanel::CrayonHumansPanel()
    : AssetBoundDockPanel("Crayon Humans", kAssetSourceAlias, kLayoutAssetPath, kStyleAssetPath),
      m_Alive(std::make_shared<bool>(true))
{
}

CrayonHumansPanel::~CrayonHumansPanel()
{
    if (m_Alive)
        *m_Alive = false;
}

void CrayonHumansPanel::OnLayoutBound()
{
    MountScrollContent(FindById<ScrollView>("CrayonScroll"_sid).Get(),
                       FindById<UIElement>("CrayonControlsHost"_sid).Get());

    if (auto* btn = FindById<Button>("CrayonSpawnButton"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { SpawnCharacter(); });
    if (auto* btn = FindById<Button>("CrayonClearButton"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { ClearCharacter(); });
    if (auto* btn = FindById<Button>("CrayonToggleRestPoseButton"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { ToggleRestPose(); });
    if (auto* btn = FindById<Button>("CrayonExportAttributionButton"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { ExportAttribution(); });

    RefreshAttributionPreview();
    RebuildControls();
}

void CrayonHumansPanel::OnLayoutReconciled()
{
    OnLayoutBound();
}

void CrayonHumansPanel::SetStatus(const std::string& message)
{
    if (auto* label = FindById<Label>("CrayonStatusLabel"_sid).Get())
        label->SetText(message);
}

void CrayonHumansPanel::RefreshAttributionPreview()
{
    const auto presets = GetBuiltInCrayonPresets();
    const auto& preset = presets[std::min<std::size_t>(m_Draft.ArchetypeIndex, presets.size() - 1u)];
    CrayonAttributionInfo info;
    info.Title = preset.DisplayName;
    info.License = preset.AttributionLicense;
    info.Modified = true;
    if (auto* label = FindById<Label>("CrayonAttributionPreview"_sid).Get())
        label->SetText("Attribution: " + FormatAttributionNotice(info));
}

ECS::EntityHandle CrayonHumansPanel::ResolveTargetEntity(ECS::World* world)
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

void CrayonHumansPanel::ApplyParamEdit(const std::string& label,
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

void CrayonHumansPanel::SpawnCharacter()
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

void CrayonHumansPanel::ClearCharacter()
{
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    const ECS::EntityHandle target = ResolveTargetEntity(world);
    if (!world || !target.IsValid())
    {
        SetStatus("No stylized character found to clear.");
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

void CrayonHumansPanel::ToggleRestPose()
{
    const std::uint8_t next = (m_Draft.TargetRestPose == 0u) ? 1u : 0u;
    ApplyParamEdit("Toggle A/T Rest Pose", [next](Comp& c) { c.TargetRestPose = next; }, true);
    SetStatus(next == 0u ? "Target rest pose set to A-Pose." : "Target rest pose set to T-Pose.");
}

void CrayonHumansPanel::ExportAttribution()
{
    const auto presets = GetBuiltInCrayonPresets();
    const auto& preset = presets[std::min<std::size_t>(m_Draft.ArchetypeIndex, presets.size() - 1u)];
    CrayonAttributionInfo info;
    info.Title = preset.DisplayName;
    info.License = preset.AttributionLicense;
    info.Modified = true;
    const std::string json = WriteAttributionSidecar(info);

    const std::filesystem::path dir =
        EngineCore::GetInstance().GetAssetManager().GetAssetRoot() / "Exports" / "CrayonHumans";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    const std::filesystem::path outPath = dir / (preset.Id + ".attribution.json");
    std::ofstream out(outPath, std::ios::binary | std::ios::trunc);
    if (!out.is_open())
    {
        SetStatus("Export failed: could not write attribution sidecar.");
        return;
    }
    out.write(json.data(), static_cast<std::streamsize>(json.size()));
    SetStatus("Exported " + outPath.string());
}

void CrayonHumansPanel::RebuildControls()
{
    auto* host = FindById<UIElement>("CrayonControlsHost"_sid).Get();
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

    if (UIElement* body = makeFoldout("Archetype & Preview Pose"))
    {
        const auto presets = GetBuiltInCrayonPresets();
        std::vector<Dropdown::Option> archetypeOpts;
        for (std::size_t i = 0; i < presets.size(); ++i)
            archetypeOpts.push_back({std::to_string(i), presets[i].DisplayName});
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body, "Archetype", archetypeOpts, static_cast<int>(m_Draft.ArchetypeIndex),
                "Select one of 5 stylized proportion archetypes."))
        {
            dd->SetOnValueChanged([this](const std::string& val) {
                int idx = 0;
                try { idx = std::stoi(val); } catch (...) { idx = 0; }
                ApplyParamEdit("Change Archetype", [idx](Comp& c) { ApplyArchetype(c, idx); }, true);
                RefreshAttributionPreview();
                PostSafeAction([alive = m_Alive, this] {
                    if (alive && *alive)
                        RebuildControls();
                });
            });
        }

        const std::vector<Dropdown::Option> styleOpts = {
            {"0", "Matte Clay"}, {"1", "Toon Rim"}, {"2", "Crayon Hatch"},
        };
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body, "Style Preset", styleOpts, static_cast<int>(m_Draft.ShadingStyle),
                "Select stylized shading and cloth preset."))
        {
            dd->SetOnValueChanged([this](const std::string& val) {
                int idx = 0;
                try { idx = std::stoi(val); } catch (...) { idx = 0; }
                const auto styles = GetBuiltInCrayonStylePresets();
                const auto& sp = styles[std::min<std::size_t>(std::max(0, idx), styles.size() - 1u)];
                ApplyParamEdit("Change Style Preset", [sp, idx](Comp& c) {
                    c.ShadingStyle = static_cast<std::uint8_t>(std::clamp(idx, 0, 2));
                    c.RimIntensity = sp.RimIntensity;
                    c.HatchDensity = sp.HatchDensity;
                    c.ClothStiffness = sp.ClothStiffness;
                    c.ClothDrape = sp.ClothDrape;
                    c.ClothDamping = sp.ClothDamping;
                }, true);
            });
        }

        const std::vector<Dropdown::Option> poseOpts = {
            {"0", "Idle"}, {"1", "HeroStand"}, {"2", "CasualWave"}, {"3", "WalkPreview"}, {"4", "Victory"},
        };
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body, "Preview Pose", poseOpts, static_cast<int>(m_Draft.PreviewPose),
                "Choose a preview pose animation."))
        {
            dd->SetOnValueChanged([this](const std::string& val) {
                int idx = 0;
                try { idx = std::stoi(val); } catch (...) { idx = 0; }
                const auto pose = static_cast<std::uint8_t>(std::clamp(idx, 0, 4));
                ApplyParamEdit("Change Preview Pose", [pose](Comp& c) { c.PreviewPose = pose; }, true);
            });
        }
    }

    if (UIElement* body = makeFoldout("Body Sculpting"))
    {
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

        addSlider("Height", m_Draft.HeightMeters, 0.70f, 2.50f, 1.68f, "m", "Overall character height.", [](Comp& c, float v) { c.HeightMeters = v; });
        addSlider("Head Scale", m_Draft.HeadScale, 0.65f, 2.10f, 1.15f, "x", "Head proportion scale.", [](Comp& c, float v) { c.HeadScale = v; });
        addSlider("Neck Length", m_Draft.NeckLength, 0.65f, 1.50f, 1.0f, "x", "Neck height scale.", [](Comp& c, float v) { c.NeckLength = v; });
        addSlider("Shoulder Width", m_Draft.ShoulderWidth, 0.70f, 1.45f, 0.98f, "x", "Shoulder width.", [](Comp& c, float v) { c.ShoulderWidth = v; });
        addSlider("Chest Depth", m_Draft.ChestDepth, 0.70f, 1.45f, 1.0f, "x", "Chest depth.", [](Comp& c, float v) { c.ChestDepth = v; });
        addSlider("Waist Width", m_Draft.WaistWidth, 0.70f, 1.45f, 1.0f, "x", "Waist width.", [](Comp& c, float v) { c.WaistWidth = v; });
        addSlider("Hip Width", m_Draft.HipWidth, 0.70f, 1.45f, 1.0f, "x", "Hip width.", [](Comp& c, float v) { c.HipWidth = v; });
        addSlider("Arm Length", m_Draft.ArmLength, 0.65f, 1.40f, 1.0f, "x", "Arm length scale.", [](Comp& c, float v) { c.ArmLength = v; });
        addSlider("Leg Length", m_Draft.LegLength, 0.65f, 1.40f, 1.0f, "x", "Leg length scale.", [](Comp& c, float v) { c.LegLength = v; });
        addSlider("Limb Bulk", m_Draft.LimbBulk, 0.65f, 1.55f, 1.0f, "x", "Limb bulkiness.", [](Comp& c, float v) { c.LimbBulk = v; });
        addSlider("Hand / Foot", m_Draft.HandFootScale, 0.70f, 1.65f, 1.0f, "x", "Hand and foot scale.", [](Comp& c, float v) { c.HandFootScale = v; });
        addSlider("Cloth Stiffness", m_Draft.ClothStiffness, 0.0f, 1.0f, 0.48f, "", "Garment stiffness.", [](Comp& c, float v) { c.ClothStiffness = v; });
        addSlider("Cloth Drape", m_Draft.ClothDrape, 0.0f, 1.0f, 0.62f, "", "Garment drape.", [](Comp& c, float v) { c.ClothDrape = v; });
    }
}

} // namespace GameEngine::CrayonHumans
