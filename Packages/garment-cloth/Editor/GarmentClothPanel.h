#pragma once

#include "GarmentCloth.h"

#include "Editor/Registries/EditorPanelRegistry.h"
#include "UI/AssetBoundDockPanel.h"
#include "UndoRedo/UndoRedoService.h"

#include <memory>
#include <string>

namespace GameEngine
{
class UIElement;
}

namespace GameEngine::GarmentCloth
{

class GarmentClothPanel final : public Editor::AssetBoundDockPanel, public Editor::IPanelUndoRedo
{
public:
    static constexpr const char* kPanelId = "GarmentCloth";
    static constexpr const char* kAssetSourceAlias = "garment-cloth";
    static constexpr const char* kLayoutAssetPath = "UI/GarmentClothPanel.uxml";
    static constexpr const char* kStyleAssetPath = "UI/GarmentClothPanel.css";
    static constexpr const char* kChromeStyleAssetPath = "UI/GarmentClothChrome.css";
    static constexpr const char* kTabIconClass = "garment-cloth-tab-icon";

    GarmentClothPanel();
    ~GarmentClothPanel() override;

    void SetUndoRedoService(Editor::UndoRedoService* undo) override { m_Undo = undo; }

    const GarmentClothSettings& GetSettings() const { return *m_Settings; }
    const GarmentClothTelemetry& GetLastTelemetry() const { return m_Session.GetTelemetry(); }

private:
    struct SettingsSnapshotState;

    void OnLayoutBound() override;
    void OnLayoutReconciled() override;
    void RebuildControls();
    void RebuildSimulationAndMetrics();
    void RefreshTelemetryLabels();
    void BeginEdit(const std::string& label);
    void CommitEdit();
    void ApplyImmediateEdit(const std::string& label, const GarmentClothSettings& nextSettings);
    void BuildGarmentSection(UIElement& fields);
    void BuildPatternSection(UIElement& fields);
    void BuildSolverSection(UIElement& fields);
    void BuildInteractionSection(UIElement& fields);

    std::shared_ptr<GarmentClothSettings> m_Settings;
    std::shared_ptr<bool> m_Alive;
    GarmentClothSession m_Session;
    Editor::UndoRedoService* m_Undo = nullptr;
    Editor::UndoRedoService::InteractiveEdit m_ActiveEdit;
};

} // namespace GameEngine::GarmentCloth
