#include "SpecialtyShowcasePanel.h"

#include "UI/Controls/Button.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/ScrollView.h"
#include "UndoRedo/History/EditChangeKind.h"

#include <algorithm>
#include <cstring>
#include <memory>
#include <string>
#include <type_traits>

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

SpecialtyShowcasePanel::SpecialtyShowcasePanel()
    : AssetBoundDockPanel("Specialty Showcase", kAssetSourceAlias, kLayoutAssetPath, kStyleAssetPath),
      m_Selection(std::make_shared<ShowcasePanelSelection>()),
      m_Alive(std::make_shared<bool>(true))
{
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

    RefreshSummaryAndFilterButtons();
    RebuildModuleList();
}

void SpecialtyShowcasePanel::OnLayoutReconciled()
{
    OnLayoutBound();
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

        auto selectBtn = std::make_unique<Button>();
        selectBtn->AddClass("small");
        selectBtn->AddClass("secondary");
        selectBtn->AddClass("specialty-row-select-btn");
        selectBtn->SetText(static_cast<int>(i) == m_Selection->SelectedIndex ? "Run" : "Select");
        const int targetIndex = static_cast<int>(i);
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
