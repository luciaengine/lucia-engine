#pragma once

#include "ProcgenCitiesPipeline.h"

#include "Editor/Registries/EditorPanelRegistry.h"
#include "UI/AssetBoundDockPanel.h"
#include "UndoRedo/UndoRedoService.h"

#include <memory>
#include <string>

namespace GameEngine
{
class UIElement;
}

namespace GameEngine::ProcgenCities
{

class ProcgenCitiesPanel final : public Editor::AssetBoundDockPanel, public Editor::IPanelUndoRedo
{
public:
    static constexpr const char* kPanelId = "ProcgenCities";
    static constexpr const char* kAssetSourceAlias = "procgen-cities";
    static constexpr const char* kLayoutAssetPath = "UI/ProcgenCitiesPanel.uxml";
    static constexpr const char* kStyleAssetPath = "UI/ProcgenCitiesPanel.css";
    static constexpr const char* kChromeStyleAssetPath = "UI/ProcgenCitiesChrome.css";
    static constexpr const char* kTabIconClass = "procgen-cities-tab-icon";

    ProcgenCitiesPanel();
    ~ProcgenCitiesPanel() override;

    void SetUndoRedoService(Editor::UndoRedoService* undo) override { m_Undo = undo; }

    const CitySettings& GetSettings() const { return *m_Settings; }
    const CityMetrics& GetLastMetrics() const { return m_LastMetrics; }

private:
    struct SettingsSnapshotState;

    void OnLayoutBound() override;
    void OnLayoutReconciled() override;
    void RebuildControls();
    void RefreshMetrics();
    void BeginEdit(const std::string& label);
    void CommitEdit();
    void ApplyImmediateEdit(const std::string& label, const CitySettings& nextSettings);
    void AddFloatSlider(
        UIElement& body,
        const std::string& label,
        float current,
        float low,
        float high,
        float* memberPtr,
        const char* tooltip);
    void AddIntSlider(
        UIElement& body,
        const std::string& label,
        int current,
        int low,
        int high,
        int* memberPtr,
        const char* tooltip);
    void BuildRoadSection(UIElement& fields);
    void BuildBlockLotSection(UIElement& fields);
    void BuildLaneSection(UIElement& fields);
    void BuildBuildingSection(UIElement& fields);
    void BuildQuadGridSection(UIElement& fields);
    void BuildModularSection(UIElement& fields);

    std::shared_ptr<CitySettings> m_Settings;
    std::shared_ptr<bool> m_Alive;
    CityMetrics m_LastMetrics;
    Editor::UndoRedoService* m_Undo = nullptr;
    Editor::UndoRedoService::InteractiveEdit m_ActiveEdit;
};

} // namespace GameEngine::ProcgenCities
