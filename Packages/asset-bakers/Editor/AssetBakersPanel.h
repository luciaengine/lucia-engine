#pragma once

#include "AssetBakers.h"
#include "AssetBakersExport.h"

#include "ECS/ECS.h"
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

namespace GameEngine::AssetBakers
{

class AssetBakersPanel final : public Editor::AssetBoundDockPanel, public Editor::IPanelUndoRedo
{
public:
    static constexpr const char* kPanelId = "AssetBakers";
    static constexpr const char* kAssetSourceAlias = "asset-bakers";
    static constexpr const char* kLayoutAssetPath = "UI/AssetBakersPanel.uxml";
    static constexpr const char* kStyleAssetPath = "UI/AssetBakersPanel.css";
    static constexpr const char* kChromeStyleAssetPath = "UI/AssetBakersChrome.css";
    static constexpr const char* kTabIconClass = "asset-bakers-tab-icon";

    AssetBakersPanel();
    ~AssetBakersPanel() override;

    void SetUndoRedoService(Editor::UndoRedoService* undo) override { m_Undo = undo; }

    const AssetBakersSettings& GetSettings() const { return *m_Settings; }
    const AssetBakerIoSettings& GetIoSettings() const { return m_Io; }
    const BakerDiagnostics& GetLastDiagnostics() const { return m_LastDiagnostics; }

private:
    struct SettingsSnapshotState;
    struct BakeSpawnCommand;
    struct ClearBakeCommand;

    void OnLayoutBound() override;
    void OnLayoutReconciled() override;
    void RebuildControls();
    void RefreshMetrics();
    void SetStatus(const std::string& message);
    void ExecuteBake(bool spawnInScene);
    void ExportBakedPngsToAssets();
    void ClearGenerated();
    void BeginEdit(const std::string& label);
    void CommitEdit();
    void ApplyImmediateEdit(const std::string& label, const AssetBakersSettings& nextSettings);
    void BuildModeSection(UIElement& fields);
    void BuildIoSection(UIElement& fields);
    void BuildMeshBakeSection(UIElement& fields);
    void BuildMultiviewSection(UIElement& fields);
    void BuildAutoRigSection(UIElement& fields);
    void BuildCadFitSection(UIElement& fields);

    std::shared_ptr<AssetBakersSettings> m_Settings;
    AssetBakerIoSettings m_Io;
    std::shared_ptr<bool> m_Alive;
    BakerDiagnostics m_LastDiagnostics;
    ECS::EntityHandle m_LastGeneratedRoot{};
    AssetBakersSettings m_LastGeneratedSettings{};
    AssetBakerIoSettings m_LastGeneratedIo{};
    bool m_HasLastGeneratedSnapshot = false;
    Editor::UndoRedoService* m_Undo = nullptr;
    Editor::UndoRedoService::InteractiveEdit m_ActiveEdit;
};

} // namespace GameEngine::AssetBakers
