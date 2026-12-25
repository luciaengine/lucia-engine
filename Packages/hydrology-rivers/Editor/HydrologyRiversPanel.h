#pragma once

#include "HydrologySolver.h"
#include "VectorRiverNetwork.h"

#include "Editor/Registries/EditorPanelRegistry.h"
#include "UI/AssetBoundDockPanel.h"
#include "UndoRedo/History/EditChangeKind.h"
#include "UndoRedo/UndoRedoService.h"

#include <cstdint>
#include <memory>
#include <string>

namespace GameEngine
{
class UIElement;
}

namespace GameEngine::HydrologyRivers
{

struct HydrologyPanelSettings
{
    BasinPreset Preset = BasinPreset::MountainValley;
    ValleyProfile Profile = ValleyProfile::VShaped;
    float AnnualRunoff = 0.85f;
    float AnnualEvaporation = 1.10f;
    float StreamThresholdArea = 1800.0f;
    std::uint32_t MeanderIterations = 8u;
    float CarveDepth = 6.0f;

    bool operator==(const HydrologyPanelSettings&) const = default;
    void Sanitize();
};

class HydrologyRiversPanel final : public Editor::AssetBoundDockPanel, public Editor::IPanelUndoRedo
{
public:
    static constexpr const char* kPanelId = "HydrologyRivers";
    static constexpr const char* kAssetSourceAlias = "hydrology-rivers";
    static constexpr const char* kLayoutAssetPath = "UI/HydrologyRiversPanel.uxml";
    static constexpr const char* kStyleAssetPath = "UI/HydrologyRiversPanel.css";
    static constexpr const char* kChromeStyleAssetPath = "UI/HydrologyRiversChrome.css";
    static constexpr const char* kTabIconClass = "hydrology-rivers-tab-icon";

    HydrologyRiversPanel();
    ~HydrologyRiversPanel() override;

    void SetUndoRedoService(Editor::UndoRedoService* undo) override { m_Undo = undo; }

    const HydrologyPanelSettings& GetSettings() const { return *m_Settings; }
    const HydrologyResult& GetLastHydrology() const { return m_LastHydrology; }
    const RiverNetworkResult& GetLastNetwork() const { return m_LastNetwork; }

private:
    struct SettingsSnapshotState;

    void OnLayoutBound() override;
    void OnLayoutReconciled() override;
    void RebuildControls();
    void RunFullPipeline();
    void RunMeanderStep();
    void RefreshTelemetry();
    void BeginEdit(const std::string& label);
    void CommitEdit();
    void ApplyImmediateEdit(const std::string& label, const HydrologyPanelSettings& nextSettings);
    void BuildPresetSection(UIElement& fields);
    void BuildHydrologySection(UIElement& fields);
    void BuildRiverSection(UIElement& fields);

    HydrologyParams BuildHydrologyParams() const;
    RiverParams BuildRiverParams() const;

    std::shared_ptr<HydrologyPanelSettings> m_Settings;
    std::shared_ptr<bool> m_Alive;
    Heightfield m_SourceTerrain;
    Heightfield m_CarvedTerrain;
    HydrologyResult m_LastHydrology;
    RiverNetworkResult m_LastNetwork;
    Editor::UndoRedoService* m_Undo = nullptr;
    Editor::UndoRedoService::InteractiveEdit m_ActiveEdit;
};

} // namespace GameEngine::HydrologyRivers
