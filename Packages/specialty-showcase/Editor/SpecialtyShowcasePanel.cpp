#include "SpecialtyShowcasePanel.h"
#include "ShowcaseSceneSpawner.h"

#include "AssetCore/AssetTypes.h"
#include "Assets/AssetManager.h"
#include "Components/HierarchyQueries.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "Editor/Registries/EditorSceneCommands.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/ScrollView.h"
#include "UI/Controls/Toggle.h"
#include "UI/InspectorSection.h"
#include "UndoRedo/History/EditChangeKind.h"
#include "UndoRedo/IEditorCommand.h"

#include <algorithm>
#include <cstring>
#include <memory>
#include <string>
#include <type_traits>
#include <vector>

namespace GameEngine::SpecialtyShowcase
{
namespace
{

static_assert(std::is_trivially_copyable_v<ShowcasePanelSelection>,
              "ShowcasePanelSelection snapshots rely on trivial byte-copying for undo/redo.");

void MountScrollContent(ScrollView* scroll, UIElement* content)
{
    if (!scroll)
        return;
    scroll->AddClass("inspector-scrollview");
    if (auto* hbar = scroll->GetHorizontalScrollbar())
        hbar->AddClass("inspector-scroll-horizontal-bar");
    if (content && content->GetParent() == scroll)
    {
        if (auto owned = scroll->TakeChild(content))
            scroll->AddContent(std::move(owned));
    }
}

void SetFilterButtonActive(Button* button, bool active)
{
    if (!button)
        return;
    if (active)
        button->AddClass("specialty-filter-btn-active");
    else
        button->RemoveClass("specialty-filter-btn-active");
}

ShowcaseSceneSpawnReport ExecuteShowcaseSpawn(int catalogIndex,
                                              const ShowcaseSceneOverrides& overrides,
                                              const Components::Transform& rootTransform)
{
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    if (!world)
        return {};
    auto& am = EngineCore::GetInstance().GetAssetManager();
    const std::filesystem::path outDir = am.GetAssetRoot() / "Generated" / "SpecialtyShowcase";
    const auto registerAssets = [](const std::vector<std::filesystem::path>& files) {
        Editor::EditorSceneCommands::Get().RegisterImportedAssets(files);
    };
    const ShowcaseSceneSpawnReport report = SpawnShowcaseDemoInWorld(
        *world, catalogIndex, overrides, outDir, registerAssets, &am.GetRegistry(), rootTransform);
    Editor::EditorSceneCommands::Get().NotifyWorldStructureChanged(world);
    if (report.RootEntity.IsValid())
        Editor::EditorSceneCommands::Get().SelectEntity(report.RootEntity);
    return report;
}

void DestroyShowcaseRoot(ECS::World* world, ECS::EntityHandle root)
{
    if (!world || !root.IsValid() || !world->IsValid(root))
        return;
    Components::DestroySubtree(*world, root);
    Editor::EditorSceneCommands::Get().NotifyWorldStructureChanged(world);
}

} // namespace

struct SpecialtyShowcasePanel::SelectionSnapshotState
{
    std::weak_ptr<ShowcasePanelSelection> Target;
    std::weak_ptr<bool> Alive;
    SpecialtyShowcasePanel* Panel = nullptr;

    static bool Capture(const SelectionSnapshotState& state,
                        Editor::UndoRedoService::SnapshotTarget::Snapshot& outBytes)
    {
        const auto selection = state.Target.lock();
        if (!selection)
            return false;
        outBytes.resize(sizeof(ShowcasePanelSelection));
        std::memcpy(outBytes.data(), selection.get(), sizeof(ShowcasePanelSelection));
        return true;
    }

    static bool Apply(const SelectionSnapshotState& state,
                      const Editor::UndoRedoService::SnapshotTarget::Snapshot& bytes)
    {
        const auto selection = state.Target.lock();
        if (!selection || bytes.size() != sizeof(ShowcasePanelSelection))
            return false;
        std::memcpy(selection.get(), bytes.data(), sizeof(ShowcasePanelSelection));
        const int maxIdx = std::max(0, static_cast<int>(GetShowcaseCatalog().size()) - 1);
        selection->SelectedIndex = std::clamp(selection->SelectedIndex, 0, maxIdx);
        return true;
    }

    static void Notify(const SelectionSnapshotState& state, Editor::EditChangeKind kind)
    {
        if (!state.Alive.lock() || !state.Panel)
            return;
        if (kind == Editor::EditChangeKind::UndoRedo)
        {
            state.Panel->PostSafeAction([alive = state.Alive, panel = state.Panel] {
                if (alive.lock())
                {
                    panel->RefreshSummaryAndFilterButtons();
                    panel->RebuildModuleList();
                }
            });
        }
    }
};

struct SpecialtyShowcasePanel::SpawnShowcaseCommand final : public Editor::IEditorCommand
{
    std::weak_ptr<bool> Alive;
    SpecialtyShowcasePanel* Panel = nullptr;
    ECS::EntityHandle OldRoot{};
    Components::Transform RootTransform{};
    int OldIndex = 0;
    ShowcaseSceneOverrides OldOverrides{};
    bool HadOld = false;
    int NewIndex = 0;
    ShowcaseSceneOverrides NewOverrides{};
    ECS::EntityHandle SpawnedRoot{};

    const char* GetName() const override { return "Spawn Showcase Demo"; }
    std::string GetDescription() const override { return "Spawn Showcase Demo"; }

    void Do() override
    {
        ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
        if (OldRoot.IsValid() && world && world->IsValid(OldRoot))
            DestroyShowcaseRoot(world, OldRoot);
        const ShowcaseSceneSpawnReport report = ExecuteShowcaseSpawn(NewIndex, NewOverrides, RootTransform);
        SpawnedRoot = report.RootEntity;
        if (Alive.lock() && Panel)
        {
            Panel->m_LastSpawnedRoot = SpawnedRoot;
            Panel->m_LastSpawnedIndex = NewIndex;
            Panel->m_LastSpawnedOverrides = NewOverrides;
            Panel->m_HasSpawnedSnapshot = SpawnedRoot.IsValid();
            Panel->SetSceneStatus(report.Summary);
        }
    }

    void Undo() override
    {
        ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
        DestroyShowcaseRoot(world, SpawnedRoot);
        SpawnedRoot = {};
        if (HadOld)
        {
            const ShowcaseSceneSpawnReport report = ExecuteShowcaseSpawn(OldIndex, OldOverrides, RootTransform);
            OldRoot = report.RootEntity;
            if (Alive.lock() && Panel)
            {
                Panel->m_LastSpawnedRoot = OldRoot;
                Panel->m_LastSpawnedIndex = OldIndex;
                Panel->m_LastSpawnedOverrides = OldOverrides;
                Panel->m_HasSpawnedSnapshot = OldRoot.IsValid();
                Panel->SetSceneStatus("Restored previous showcase demo.");
            }
        }
        else if (Alive.lock() && Panel)
        {
            Panel->m_LastSpawnedRoot = {};
            Panel->m_HasSpawnedSnapshot = false;
            Panel->SetSceneStatus("Removed showcase demo from scene.");
        }
    }
};

struct SpecialtyShowcasePanel::ClearShowcaseCommand final : public Editor::IEditorCommand
{
    std::weak_ptr<bool> Alive;
    SpecialtyShowcasePanel* Panel = nullptr;
    ECS::EntityHandle TargetRoot{};
    Components::Transform RootTransform{};
    int SavedIndex = 0;
    ShowcaseSceneOverrides SavedOverrides{};
    bool CanRegenerate = false;

    const char* GetName() const override { return "Clear Showcase Demo"; }
    std::string GetDescription() const override { return "Clear Showcase Demo"; }

    void Do() override
    {
        ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
        DestroyShowcaseRoot(world, TargetRoot);
        TargetRoot = {};
        if (Alive.lock() && Panel)
        {
            Panel->m_LastSpawnedRoot = {};
            Panel->m_HasSpawnedSnapshot = false;
            Panel->SetSceneStatus("Cleared showcase demo from scene.");
        }
    }

    void Undo() override
    {
        if (!CanRegenerate)
            return;
        const ShowcaseSceneSpawnReport report = ExecuteShowcaseSpawn(SavedIndex, SavedOverrides, RootTransform);
        TargetRoot = report.RootEntity;
        if (Alive.lock() && Panel)
        {
            Panel->m_LastSpawnedRoot = TargetRoot;
            Panel->m_LastSpawnedIndex = SavedIndex;
            Panel->m_LastSpawnedOverrides = SavedOverrides;
            Panel->m_HasSpawnedSnapshot = TargetRoot.IsValid();
            Panel->SetSceneStatus("Restored cleared showcase demo.");
        }
    }
};

SpecialtyShowcasePanel::SpecialtyShowcasePanel()
    : AssetBoundDockPanel("Specialty Showcase", kAssetSourceAlias, kLayoutAssetPath, kStyleAssetPath),
      m_Selection(std::make_shared<ShowcasePanelSelection>()),
      m_Alive(std::make_shared<bool>(true))
{
    m_Overrides.Sanitize();
    const std::size_t count = GetShowcaseCatalog().size();
    m_Results.resize(count);
    m_HasExecuted.assign(count, false);
}

SpecialtyShowcasePanel::~SpecialtyShowcasePanel()
{
    if (m_Alive)
        *m_Alive = false;
}

int SpecialtyShowcasePanel::GetPassedCheckCount() const
{
    int passed = 0;
    for (std::size_t i = 0; i < m_Results.size(); ++i)
    {
        if (m_HasExecuted[i] && m_Results[i].Passed)
            ++passed;
    }
    return passed;
}

void SpecialtyShowcasePanel::OnLayoutBound()
{
    MountScrollContent(FindById<ScrollView>("SpecialtyScroll"_sid).Get(),
                       FindById<UIElement>("SpecialtyModuleList"_sid).Get());

    auto bindFilter = [this](StringId id, ShowcaseCategory cat, const char* label) {
        if (auto* btn = FindById<Button>(id).Get())
        {
            btn->SetOnClick([this, cat, label](UIEvent&) {
                ShowcasePanelSelection next = *m_Selection;
                next.ActiveCategory = cat;
                ApplySelectionEdit(label, next);
                PostSafeAction([alive = m_Alive, this] {
                    if (alive && *alive)
                    {
                        RefreshSummaryAndFilterButtons();
                        RebuildModuleList();
                    }
                });
            });
        }
    };

    bindFilter("FilterAllButton"_sid, ShowcaseCategory::All, "Filter Specialty: All");
    bindFilter("FilterOpticalButton"_sid, ShowcaseCategory::OpticalAndSpectral, "Filter Specialty: Optical & Spectral");
    bindFilter("FilterMediaButton"_sid, ShowcaseCategory::MediaAndSprites, "Filter Specialty: Media & Sprites");
    bindFilter("FilterPhysicsButton"_sid, ShowcaseCategory::PhysicsCameraAndGeometry, "Filter Specialty: Physics & Geometry");
    bindFilter("FilterGameplayButton"_sid, ShowcaseCategory::GameplaySystemsAndTools, "Filter Specialty: Gameplay & Tools");

    if (auto* spawnBtn = FindById<Button>("SpecialtySpawnSelectedButton"_sid).Get())
        spawnBtn->SetOnClick([this](UIEvent&) { SpawnDemoInScene(m_Selection->SelectedIndex); });

    if (auto* spawnRingBtn = FindById<Button>("SpecialtySpawnLiveRingButton"_sid).Get())
        spawnRingBtn->SetOnClick([this](UIEvent&) { SpawnLiveRingInScene(); });

    if (auto* clearBtn = FindById<Button>("SpecialtyClearSceneButton"_sid).Get())
        clearBtn->SetOnClick([this](UIEvent&) { ClearSpawnedDemo(); });

    if (auto* runSelected = FindById<Button>("SpecialtyRunSelectedButton"_sid).Get())
    {
        runSelected->SetOnClick([this](UIEvent&) {
            RunSelectedDemo();
            PostSafeAction([alive = m_Alive, this] {
                if (alive && *alive)
                {
                    RefreshSummaryAndFilterButtons();
                    RebuildModuleList();
                }
            });
        });
    }

    if (auto* runAll = FindById<Button>("SpecialtyRunAllButton"_sid).Get())
    {
        runAll->SetOnClick([this](UIEvent&) {
            RunAllChecks();
            PostSafeAction([alive = m_Alive, this] {
                if (alive && *alive)
                {
                    RefreshSummaryAndFilterButtons();
                    RebuildModuleList();
                }
            });
        });
    }

    BuildOverrideControls();
    RefreshSummaryAndFilterButtons();
    RebuildModuleList();
}

void SpecialtyShowcasePanel::OnLayoutReconciled()
{
    OnLayoutBound();
}

void SpecialtyShowcasePanel::SetSceneStatus(const std::string& message)
{
    if (auto* label = FindById<Label>("SpecialtySceneStatus"_sid).Get())
        label->SetText(message);
}

void SpecialtyShowcasePanel::BuildOverrideControls()
{
    auto* host = FindById<UIElement>("SpecialtyOverridesHost"_sid).Get();
    if (!host)
        return;

    InspectorDrag::FinalizeAndClearLabelDragState();
    host->RemoveAllChildren();

    auto section = std::make_unique<InspectorSection>("Scene Overrides");
    section->SetShowEnabledToggle(false);
    section->HideOptions();
    UIElement* body = section->GetContentRoot();

    if (UIElement* row = InspectorUI::AddRow(body))
    {
        InspectorUI::AddLabel(row, "Replace Previous", "Replace the last spawned showcase diorama in place.");
        if (Toggle* toggle = InspectorUI::AddToggle(InspectorUI::AddFieldContainer(row), m_Overrides.ReplacePrevious))
            toggle->SetOnValueChanged([this](bool enabled) { m_Overrides.ReplacePrevious = enabled; });
    }

    auto scaleRow = InspectorDrag::AddFloatSliderRow(
        body, "Demo Scale", m_Overrides.DemoScale, 0.25f, 4.0f,
        [this](float v) { m_Overrides.DemoScale = v; },
        [this](float v) { m_Overrides.DemoScale = v; m_Overrides.Sanitize(); },
        "Uniform scale factor for spawned showcase geometry.");
    InspectorDrag::SetupLabelDragSlider(scaleRow.Label, scaleRow.Slider, nullptr, nullptr, m_Overrides.DemoScale);

    AssetRegistry* registry = &EngineCore::GetInstance().GetAssetManager().GetRegistry();
    InspectorUI::AddAssetFieldRow(body, "Subject Asset", m_Overrides.SubjectAsset,
                                  {AssetType::Model, AssetType::Prefab}, registry,
                                  [this](const GUID& g) { m_Overrides.SubjectAsset = g; },
                                  nullptr, "Optional Model or Prefab replacing the showcase hero subject.");
    InspectorUI::AddAssetFieldRow(body, "Material Override", m_Overrides.SurfaceMaterialAsset,
                                  {AssetType::Material}, registry,
                                  [this](const GUID& g) { m_Overrides.SurfaceMaterialAsset = g; },
                                  nullptr, "Optional Material override for the showcase hero surface.");

    host->AddChild(std::move(section));
}

void SpecialtyShowcasePanel::SpawnDemoInScene(int catalogIndex)
{
    m_Overrides.Sanitize();
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    if (!world)
    {
        SetSceneStatus("No active scene world available.");
        return;
    }

    Components::Transform rootTransform{};
    ECS::EntityHandle oldRoot{};
    bool hadOld = false;
    if (m_Overrides.ReplacePrevious && m_LastSpawnedRoot.IsValid() && world->IsValid(m_LastSpawnedRoot))
    {
        if (const auto* existingXf = world->GetComponent<Components::Transform>(m_LastSpawnedRoot))
            rootTransform = *existingXf;
        oldRoot = m_LastSpawnedRoot;
        hadOld = m_HasSpawnedSnapshot;
    }

    auto cmd = std::make_unique<SpawnShowcaseCommand>();
    cmd->Alive = m_Alive;
    cmd->Panel = this;
    cmd->OldRoot = oldRoot;
    cmd->RootTransform = rootTransform;
    cmd->OldIndex = m_LastSpawnedIndex;
    cmd->OldOverrides = m_LastSpawnedOverrides;
    cmd->HadOld = hadOld;
    cmd->NewIndex = catalogIndex;
    cmd->NewOverrides = m_Overrides;

    if (m_Undo)
        m_Undo->Execute(std::move(cmd));
    else
        cmd->Do();
}

void SpecialtyShowcasePanel::SpawnLiveRingInScene()
{
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    if (!world)
    {
        SetSceneStatus("No active scene world available.");
        return;
    }

    const std::size_t spawned = SpawnLiveShowcaseRing(*world);
    if (spawned == 0u)
    {
        SetSceneStatus("No registered BlueprintBin showcase components found.");
        return;
    }

    Editor::EditorSceneCommands::Get().NotifyWorldStructureChanged(world);
    SetSceneStatus("Spawned " + std::to_string(spawned) +
                   " live showcase entities in a ring around the origin.");
}

void SpecialtyShowcasePanel::ClearSpawnedDemo()
{
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    if (!world || !m_LastSpawnedRoot.IsValid() || !world->IsValid(m_LastSpawnedRoot))
    {
        SetSceneStatus("No spawned showcase diorama to clear.");
        return;
    }

    auto cmd = std::make_unique<ClearShowcaseCommand>();
    cmd->Alive = m_Alive;
    cmd->Panel = this;
    cmd->TargetRoot = m_LastSpawnedRoot;
    if (const auto* existingXf = world->GetComponent<Components::Transform>(m_LastSpawnedRoot))
        cmd->RootTransform = *existingXf;
    cmd->SavedIndex = m_LastSpawnedIndex;
    cmd->SavedOverrides = m_LastSpawnedOverrides;
    cmd->CanRegenerate = m_HasSpawnedSnapshot;

    if (m_Undo)
        m_Undo->Execute(std::move(cmd));
    else
        cmd->Do();
}

void SpecialtyShowcasePanel::ApplySelectionEdit(const char* label, const ShowcasePanelSelection& next)
{
    if (*m_Selection == next)
        return;

    if (m_Undo)
    {
        SelectionSnapshotState state{m_Selection, m_Alive, this};
        Editor::UndoRedoService::SnapshotTarget target(
            state,
            &SelectionSnapshotState::Capture,
            &SelectionSnapshotState::Apply,
            &SelectionSnapshotState::Notify);
        auto edit = m_Undo->BeginInteractiveEdit(label, std::move(target));
        edit.Preview([this, &next] {
            *m_Selection = next;
        });
        edit.Commit();
    }
    else
    {
        *m_Selection = next;
    }
}

void SpecialtyShowcasePanel::RunSelectedDemo()
{
    const auto& catalog = GetShowcaseCatalog();
    if (catalog.empty())
        return;
    const std::size_t idx = static_cast<std::size_t>(
        std::clamp(m_Selection->SelectedIndex, 0, static_cast<int>(catalog.size()) - 1));
    m_Results[idx] = catalog[idx].RunDemo ? catalog[idx].RunDemo() : ShowcaseCheckResult{false, "Missing demo runner"};
    m_HasExecuted[idx] = true;
}

void SpecialtyShowcasePanel::RunAllChecks()
{
    const auto results = RunAllShowcaseChecks();
    m_Results = results;
    m_HasExecuted.assign(results.size(), true);
}

void SpecialtyShowcasePanel::RefreshSummaryAndFilterButtons()
{
    const auto& catalog = GetShowcaseCatalog();
    SetFilterButtonActive(FindById<Button>("FilterAllButton"_sid).Get(), m_Selection->ActiveCategory == ShowcaseCategory::All);
    SetFilterButtonActive(FindById<Button>("FilterOpticalButton"_sid).Get(), m_Selection->ActiveCategory == ShowcaseCategory::OpticalAndSpectral);
    SetFilterButtonActive(FindById<Button>("FilterMediaButton"_sid).Get(), m_Selection->ActiveCategory == ShowcaseCategory::MediaAndSprites);
    SetFilterButtonActive(FindById<Button>("FilterPhysicsButton"_sid).Get(), m_Selection->ActiveCategory == ShowcaseCategory::PhysicsCameraAndGeometry);
    SetFilterButtonActive(FindById<Button>("FilterGameplayButton"_sid).Get(), m_Selection->ActiveCategory == ShowcaseCategory::GameplaySystemsAndTools);

    if (auto* statusLabel = FindById<Label>("SpecialtySummaryStatus"_sid).Get())
    {
        const std::string status = "Checks: " + std::to_string(GetPassedCheckCount()) +
            " / " + std::to_string(catalog.size()) + " passed";
        statusLabel->SetText(status);
    }

    if (catalog.empty())
        return;

    const std::size_t idx = static_cast<std::size_t>(
        std::clamp(m_Selection->SelectedIndex, 0, static_cast<int>(catalog.size()) - 1));
    const ShowcaseModuleDescriptor& mod = catalog[idx];

    if (auto* selectedTitle = FindById<Label>("SpecialtySelectedTitle"_sid).Get())
    {
        selectedTitle->SetText(std::string("Selected: ") + mod.DisplayName + " (" + mod.Slug + ")");
    }

    if (auto* selectedOutput = FindById<Label>("SpecialtySelectedOutput"_sid).Get())
    {
        if (m_HasExecuted[idx])
        {
            const std::string prefix = m_Results[idx].Passed ? "Output [PASS]: " : "Output [FAIL]: ";
            selectedOutput->SetText(prefix + m_Results[idx].Summary);
        }
        else
        {
            selectedOutput->SetText(std::string("Description: ") + mod.Description);
        }
    }
}

void SpecialtyShowcasePanel::RebuildModuleList()
{
    auto* list = FindById<UIElement>("SpecialtyModuleList"_sid).Get();
    if (!list)
        return;

    list->RemoveAllChildren();
    const auto& catalog = GetShowcaseCatalog();
    const ShowcaseCategory filter = m_Selection->ActiveCategory;

    for (std::size_t i = 0; i < catalog.size(); ++i)
    {
        const ShowcaseModuleDescriptor& entry = catalog[i];
        if (filter != ShowcaseCategory::All && entry.Category != filter)
            continue;

        auto row = std::make_unique<UIElement>();
        row->AddClass("specialty-module-row");
        if (static_cast<int>(i) == m_Selection->SelectedIndex)
            row->AddClass("specialty-module-row-selected");

        auto textCol = std::make_unique<UIElement>();
        textCol->AddClass("specialty-module-text-col");

        auto nameLabel = std::make_unique<Label>();
        nameLabel->AddClass("specialty-module-name");
        nameLabel->SetText(std::to_string(entry.Index) + ". " + entry.DisplayName);
        textCol->AddChild(std::move(nameLabel));

        auto slugLabel = std::make_unique<Label>();
        slugLabel->AddClass("specialty-module-slug");
        slugLabel->SetText(std::string(entry.Slug) + "  [" + ShowcaseCategoryLabel(entry.Category) + "]");
        textCol->AddChild(std::move(slugLabel));

        if (m_HasExecuted[i])
        {
            auto outLabel = std::make_unique<Label>();
            outLabel->AddClass("specialty-module-output");
            outLabel->SetText(m_Results[i].Summary);
            textCol->AddChild(std::move(outLabel));
        }
        row->AddChild(std::move(textCol));

        auto badge = std::make_unique<Label>();
        if (!m_HasExecuted[i])
        {
            badge->AddClass("specialty-badge-idle");
            badge->SetText("IDLE");
        }
        else if (m_Results[i].Passed)
        {
            badge->AddClass("specialty-badge-pass");
            badge->SetText("PASS");
        }
        else
        {
            badge->AddClass("specialty-badge-fail");
            badge->SetText("FAIL");
        }
        row->AddChild(std::move(badge));

        const int targetIndex = static_cast<int>(i);

        auto spawnBtn = std::make_unique<Button>();
        spawnBtn->AddClass("small");
        spawnBtn->AddClass("primary");
        spawnBtn->AddClass("specialty-row-select-btn");
        spawnBtn->SetText("Spawn");
        spawnBtn->SetOnClick([this, targetIndex](UIEvent&) {
            ShowcasePanelSelection next = *m_Selection;
            if (next.SelectedIndex != targetIndex)
            {
                next.SelectedIndex = targetIndex;
                ApplySelectionEdit("Select Specialty Evaluator", next);
            }
            SpawnDemoInScene(targetIndex);
            PostSafeAction([alive = m_Alive, this] {
                if (alive && *alive)
                {
                    RefreshSummaryAndFilterButtons();
                    RebuildModuleList();
                }
            });
        });
        row->AddChild(std::move(spawnBtn));

        auto selectBtn = std::make_unique<Button>();
        selectBtn->AddClass("small");
        selectBtn->AddClass("secondary");
        selectBtn->AddClass("specialty-row-select-btn");
        selectBtn->SetText(static_cast<int>(i) == m_Selection->SelectedIndex ? "Run" : "Select");
        selectBtn->SetOnClick([this, targetIndex](UIEvent&) {
            ShowcasePanelSelection next = *m_Selection;
            const bool alreadySelected = (next.SelectedIndex == targetIndex);
            next.SelectedIndex = targetIndex;
            if (!alreadySelected)
                ApplySelectionEdit("Select Specialty Evaluator", next);
            RunSelectedDemo();
            PostSafeAction([alive = m_Alive, this] {
                if (alive && *alive)
                {
                    RefreshSummaryAndFilterButtons();
                    RebuildModuleList();
                }
            });
        });
        row->AddChild(std::move(selectBtn));

        list->AddChild(std::move(row));
    }
}

} // namespace GameEngine::SpecialtyShowcase
