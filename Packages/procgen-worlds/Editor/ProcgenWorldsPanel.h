#pragma once

#include "ECS/ECS.h"
#include "ProcgenWorlds.h"
#include "ProcgenWorldsSceneBuilder.h"

#include "Editor/Registries/EditorPanelRegistry.h"
#include "UI/AssetBoundDockPanel.h"
#include "UndoRedo/History/EditChangeKind.h"
#include "UndoRedo/UndoRedoService.h"

#include <memory>
#include <string>

namespace GameEngine
{
class UIElement;
}

namespace GameEngine::ProcgenWorlds
{

class ProcgenWorldsPanel final : public Editor::AssetBoundDockPanel, public Editor::IPanelUndoRedo
{
public:
    static constexpr const char* kPanelId = "ProcgenWorlds";
    static constexpr const char* kAssetSourceAlias = "procgen-worlds";
    static constexpr const char* kLayoutAssetPath = "UI/ProcgenWorldsPanel.uxml";
    static constexpr const char* kStyleAssetPath = "UI/ProcgenWorldsPanel.css";
    static constexpr const char* kChromeStyleAssetPath = "UI/ProcgenWorldsChrome.css";
    static constexpr const char* kTabIconClass = "procgen-worlds-tab-icon";

    ProcgenWorldsPanel();
    ~ProcgenWorldsPanel() override;

    void SetUndoRedoService(Editor::UndoRedoService* undo) override { m_Undo = undo; }

    const ProcgenWorldsSettings& GetSettings() const { return *m_Settings; }
    const WorldSceneOverrides& GetOverrides() const { return m_Overrides; }
    const ProcgenSummaryMetrics& GetLastMetrics() const { return m_LastMetrics; }

    void GenerateInScene(WorldSpawnKind kind);
    void SpawnComponentInScene(WorldSpawnKind kind);
    void ClearGenerated();

private:
    struct SettingsSnapshotState;
    struct GenerateWorldCommand;
    struct ClearWorldCommand;

    void OnLayoutBound() override;
    void OnLayoutReconciled() override;
    void RebuildControls();
    void RefreshMetrics();
    void SetStatus(const std::string& message);
    void BeginEdit(const std::string& label);
    void CommitEdit();
    void ApplyImmediateEdit(const std::string& label, const ProcgenWorldsSettings& nextSettings);
    ECS::EntityHandle FindLiveEntity(ECS::World* world);
    void PushSettingsToLiveEntity(bool bumpRevision);
    void AutoRegenerateInPlace();
    void AddFloatSlider(UIElement& body,
                        const std::string& label,
                        float current,
                        float low,
                        float high,
                        float* memberPtr,
                        const char* tooltip);
    void AddIntSlider(UIElement& body,
                      const std::string& label,
                      int current,
                      int low,
                      int high,
                      int* memberPtr,
                      const char* tooltip);
    void AddUIntSlider(UIElement& body,
                       const std::string& label,
                       std::uint32_t current,
                       std::uint32_t low,
                       std::uint32_t high,
                       std::uint32_t* memberPtr,
                       const char* tooltip);
    void BuildSceneOutputSection(UIElement& fields);
    void BuildWorldMapSection(UIElement& fields);
    void BuildPlanetSection(UIElement& fields);
    void BuildBorderSection(UIElement& fields);
    void BuildLabelSection(UIElement& fields);

    std::shared_ptr<ProcgenWorldsSettings> m_Settings;
    WorldSceneOverrides m_Overrides;
    std::shared_ptr<bool> m_Alive;
    ProcgenSummaryMetrics m_LastMetrics;
    ECS::EntityHandle m_LastLiveEntity{};
    ECS::EntityHandle m_LastGeneratedRoot{};
    WorldSpawnKind m_LastGeneratedKind = WorldSpawnKind::WorldMapTerrain;
    ProcgenWorldsSettings m_LastGeneratedSettings{};
    WorldSceneOverrides m_LastGeneratedOverrides{};
    bool m_HasLastGeneratedSnapshot = false;
    bool m_IsAutoRegenerating = false;
    Editor::UndoRedoService* m_Undo = nullptr;
    Editor::UndoRedoService::InteractiveEdit m_ActiveEdit;
};

} // namespace GameEngine::ProcgenWorlds
