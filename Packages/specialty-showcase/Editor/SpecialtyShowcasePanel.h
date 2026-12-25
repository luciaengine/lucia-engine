#pragma once

#include "SpecialtyShowcaseCatalog.h"

#include "Editor/Registries/EditorPanelRegistry.h"
#include "UI/AssetBoundDockPanel.h"
#include "UndoRedo/UndoRedoService.h"

#include <memory>
#include <vector>

namespace GameEngine
{
class UIElement;
}

namespace GameEngine::SpecialtyShowcase
{

struct ShowcasePanelSelection
{
    ShowcaseCategory ActiveCategory = ShowcaseCategory::All;
    int SelectedIndex = 0;

    bool operator==(const ShowcasePanelSelection&) const = default;
};

class SpecialtyShowcasePanel final : public Editor::AssetBoundDockPanel, public Editor::IPanelUndoRedo
{
public:
    static constexpr const char* kPanelId = "SpecialtyShowcase";
    static constexpr const char* kAssetSourceAlias = "specialty-showcase";
    static constexpr const char* kLayoutAssetPath = "UI/SpecialtyShowcasePanel.uxml";
    static constexpr const char* kStyleAssetPath = "UI/SpecialtyShowcasePanel.css";
    static constexpr const char* kChromeStyleAssetPath = "UI/SpecialtyShowcaseChrome.css";
    static constexpr const char* kTabIconClass = "specialty-showcase-tab-icon";

    SpecialtyShowcasePanel();
    ~SpecialtyShowcasePanel() override;

    void SetUndoRedoService(Editor::UndoRedoService* undo) override { m_Undo = undo; }

    ShowcaseCategory GetActiveCategory() const { return m_Selection->ActiveCategory; }
    int GetSelectedIndex() const { return m_Selection->SelectedIndex; }
    int GetPassedCheckCount() const;

private:
    struct SelectionSnapshotState;

    void OnLayoutBound() override;
    void OnLayoutReconciled() override;
    void ApplySelectionEdit(const char* label, const ShowcasePanelSelection& next);
    void RunSelectedDemo();
    void RunAllChecks();
    void RefreshSummaryAndFilterButtons();
    void RebuildModuleList();

    std::shared_ptr<ShowcasePanelSelection> m_Selection;
    std::shared_ptr<bool> m_Alive;
    std::vector<ShowcaseCheckResult> m_Results;
    std::vector<bool> m_HasExecuted;
    Editor::UndoRedoService* m_Undo = nullptr;
};

} // namespace GameEngine::SpecialtyShowcase
