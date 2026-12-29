#pragma once

#include "ECS/ECS.h"
#include "ProcgenCitiesPipeline.h"
#include "ProcgenCitiesSceneBuilder.h"

#include "Editor/Registries/EditorPanelRegistry.h"
#include "UI/AssetBoundDockPanel.h"
#include "UndoRedo/UndoRedoService.h"

#include <memory>
#include <optional>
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
    const CitySceneOverrides& GetOverrides() const { return m_Overrides; }
    const CityMetrics& GetLastMetrics() const { return m_LastMetrics; }

    static void OpenPreset(CityPlan plan);
    void GenerateInScene();
    void SpawnComponentInScene();
    void ClearGenerated();
    void EnsureProceduralDefaults();

private:
    struct SettingsSnapshotState;
    struct GenerateCityCommand;
    struct ClearCityCommand;

    void OnLayoutBound() override;
    void OnLayoutReconciled() override;
    void ApplyPreset(CityPlan plan);
    void RebuildControls();
    void BuildTerrainSection(UIElement& fields);
    void BuildSurfaceSection(UIElement& fields);
    void BuildVergeSection(UIElement& fields);
    void RefreshMetrics();
    void RefreshBrush();
    void RefreshTrackTools();
    void SetStatus(const std::string& message);
    void BeginEdit(const std::string& label);
    void CommitEdit();
    void ApplyImmediateEdit(const std::string& label, const CitySettings& nextSettings);
    ECS::EntityHandle FindLiveEntity(ECS::World* world);
    void PushSettingsToLiveEntity(bool bumpRevision);
    void AutoRegenerateInPlace();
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
    void BuildSceneOutputSection(UIElement& fields);
    void BuildRoadSection(UIElement& fields);
    void BuildBlockLotSection(UIElement& fields);
    void BuildLaneSection(UIElement& fields);
    void BuildBuildingSection(UIElement& fields);
    void BuildQuadGridSection(UIElement& fields);
    void BuildModularSection(UIElement& fields);

    std::shared_ptr<CitySettings> m_Settings;
    CitySceneOverrides m_Overrides;
    std::shared_ptr<bool> m_Alive;
    CityMetrics m_LastMetrics;
    std::optional<ZoneType> m_Brush = ZoneType::Residential;
    ECS::EntityHandle m_LastLiveEntity{};
    ECS::EntityHandle m_LastGeneratedRoot{};
    CitySettings m_LastGeneratedSettings{};
    CitySceneOverrides m_LastGeneratedOverrides{};
    bool m_HasLastGeneratedSnapshot = false;
    bool m_IsAutoRegenerating = false;
    Editor::UndoRedoService* m_Undo = nullptr;
    Editor::UndoRedoService::InteractiveEdit m_ActiveEdit;
};

} // namespace GameEngine::ProcgenCities
