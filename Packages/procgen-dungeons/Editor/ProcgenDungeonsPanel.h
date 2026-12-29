#pragma once

#include "ECS/ECS.h"
#include "ProcgenDungeons.h"
#include "ProcgenDungeonsSceneBuilder.h"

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

namespace GameEngine::ProcgenDungeons
{

class ProcgenDungeonsPanel final : public Editor::AssetBoundDockPanel, public Editor::IPanelUndoRedo
{
public:
    static constexpr const char* kPanelId = "ProcgenDungeons";
    static constexpr const char* kAssetSourceAlias = "procgen-dungeons";
    static constexpr const char* kLayoutAssetPath = "UI/ProcgenDungeonsPanel.uxml";
    static constexpr const char* kStyleAssetPath = "UI/ProcgenDungeonsPanel.css";
    static constexpr const char* kChromeStyleAssetPath = "UI/ProcgenDungeonsChrome.css";
    static constexpr const char* kTabIconClass = "procgen-dungeons-tab-icon";

    ProcgenDungeonsPanel();
    ~ProcgenDungeonsPanel() override;

    void SetUndoRedoService(Editor::UndoRedoService* undo) override { m_Undo = undo; }

    const ProcgenDungeonsSettings& GetSettings() const { return *m_Settings; }
    const DungeonSceneOverrides& GetOverrides() const { return m_Overrides; }
    const ProcgenDungeonsTelemetry& GetLastTelemetry() const { return m_LastTelemetry; }

    void GenerateInScene();
    void SpawnComponentInScene();
    void ClearGenerated();

private:
    struct SettingsSnapshotState;
    struct GenerateDungeonCommand;
    struct ClearDungeonCommand;

    void OnLayoutBound() override;
    void OnLayoutReconciled() override;
    void RebuildControls();
    void RefreshMetrics();
    void SetStatus(const std::string& message);
    void BeginEdit(const std::string& label);
    void CommitEdit();
    void ApplyImmediateEdit(const std::string& label, const ProcgenDungeonsSettings& nextSettings);
    ECS::EntityHandle FindLiveEntity(ECS::World* world);
    void PushSettingsToLiveEntity(bool bumpRevision);
    void AutoRegenerateInPlace();
    void BuildSceneOutputSection(UIElement& fields);
    void BuildDungeonSection(UIElement& fields);
    void BuildSolverSection(UIElement& fields);
    void BuildPreviewSection(UIElement& fields);

    std::shared_ptr<ProcgenDungeonsSettings> m_Settings;
    DungeonSceneOverrides m_Overrides;
    std::shared_ptr<bool> m_Alive;
    ProcgenDungeonsTelemetry m_LastTelemetry;
    ECS::EntityHandle m_LastLiveEntity{};
    ECS::EntityHandle m_LastGeneratedRoot{};
    ProcgenDungeonsSettings m_LastGeneratedSettings{};
    DungeonSceneOverrides m_LastGeneratedOverrides{};
    bool m_HasLastGeneratedSnapshot = false;
    bool m_IsAutoRegenerating = false;
    Editor::UndoRedoService* m_Undo = nullptr;
    Editor::UndoRedoService::InteractiveEdit m_ActiveEdit;
};

} // namespace GameEngine::ProcgenDungeons
