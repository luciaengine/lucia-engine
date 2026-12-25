#pragma once

#include "GameFeel.h"

#include "Editor/Registries/EditorPanelRegistry.h"
#include "UI/AssetBoundDockPanel.h"
#include "UndoRedo/UndoRedoService.h"

#include <memory>
#include <string>

namespace GameEngine
{
class UIElement;
}

namespace GameEngine::GameFeel
{

class GameFeelPanel final : public Editor::AssetBoundDockPanel, public Editor::IPanelUndoRedo
{
public:
    static constexpr const char* kPanelId = "GameFeel";
    static constexpr const char* kAssetSourceAlias = "game-feel";
    static constexpr const char* kLayoutAssetPath = "UI/GameFeelPanel.uxml";
    static constexpr const char* kStyleAssetPath = "UI/GameFeelPanel.css";
    static constexpr const char* kChromeStyleAssetPath = "UI/GameFeelChrome.css";
    static constexpr const char* kTabIconClass = "game-feel-tab-icon";

    GameFeelPanel();
    ~GameFeelPanel() override;

    void SetUndoRedoService(Editor::UndoRedoService* undo) override { m_Undo = undo; }

    const GameFeelSettings& GetSettings() const { return *m_Settings; }
    const GameFeelOutput& GetLastOutput() const { return m_LastOutput; }

private:
    struct SettingsSnapshotState;

    void OnLayoutBound() override;
    void OnLayoutReconciled() override;
    void BindTriggerButtons();
    void RebuildControls();
    void RefreshMetrics();
    void ApplySettingsToController();
    void BeginEdit(const std::string& label);
    void CommitEdit();
    void ApplyImmediateEdit(const std::string& label, const GameFeelSettings& nextSettings);
    void BuildPresetSection(UIElement& fields);
    void BuildTimingSection(UIElement& fields);
    void BuildSpringSection(UIElement& fields);
    void BuildFeedbackSection(UIElement& fields);

    std::shared_ptr<GameFeelSettings> m_Settings;
    std::shared_ptr<bool> m_Alive;
    ImpactJuiceController m_Controller;
    GameFeelOutput m_LastOutput;
    Editor::UndoRedoService* m_Undo = nullptr;
    Editor::UndoRedoService::InteractiveEdit m_ActiveEdit;
};

} // namespace GameEngine::GameFeel
