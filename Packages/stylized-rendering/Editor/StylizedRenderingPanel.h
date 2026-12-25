#pragma once

#include "StylizedRendering.h"

#include "Editor/Registries/EditorPanelRegistry.h"
#include "UI/AssetBoundDockPanel.h"
#include "UndoRedo/UndoRedoService.h"

#include <memory>
#include <string>

namespace GameEngine
{
class UIElement;
}

namespace GameEngine::StylizedRendering
{

class StylizedRenderingPanel final : public Editor::AssetBoundDockPanel, public Editor::IPanelUndoRedo
{
public:
    static constexpr const char* kPanelId = "StylizedRendering";
    static constexpr const char* kAssetSourceAlias = "stylized-rendering";
    static constexpr const char* kLayoutAssetPath = "UI/StylizedRenderingPanel.uxml";
    static constexpr const char* kStyleAssetPath = "UI/StylizedRenderingPanel.css";
    static constexpr const char* kChromeStyleAssetPath = "UI/StylizedRenderingChrome.css";
    static constexpr const char* kTabIconClass = "stylized-rendering-tab-icon";

    StylizedRenderingPanel();
    ~StylizedRenderingPanel() override;

    void SetUndoRedoService(Editor::UndoRedoService* undo) override { m_Undo = undo; }

    const StylizedSettings& GetSettings() const { return *m_Settings; }
    const ProcessingMetrics& GetLastMetrics() const { return m_LastMetrics; }

private:
    struct SettingsSnapshotState;

    void OnLayoutBound() override;
    void OnLayoutReconciled() override;
    void RebuildControls();
    void RefreshMetrics();
    void BeginEdit(const std::string& label);
    void CommitEdit();
    void ApplyImmediateEdit(const std::string& label, const StylizedSettings& nextSettings);
    void BuildModeSection(UIElement& fields);
    void BuildContourSection(UIElement& fields);
    void BuildDownsampleSection(UIElement& fields);
    void BuildUpscaleSection(UIElement& fields);
    void BuildToonSection(UIElement& fields);
    void BuildPaletteSection(UIElement& fields);

    std::shared_ptr<StylizedSettings> m_Settings;
    std::shared_ptr<bool> m_Alive;
    ImageBuffer m_PreviewSwatch;
    ProcessingMetrics m_LastMetrics;
    Editor::UndoRedoService* m_Undo = nullptr;
    Editor::UndoRedoService::InteractiveEdit m_ActiveEdit;
};

} // namespace GameEngine::StylizedRendering
