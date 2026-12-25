#pragma once

#include "BranchingSdf.h"
#include "OrganismGrowth.h"
#include "RoadJunction.h"
#include "RockFormation.h"
#include "SdfScene.h"

#include "Editor/Registries/EditorPanelRegistry.h"
#include "UI/AssetBoundDockPanel.h"
#include "UndoRedo/UndoRedoService.h"

#include <cstdint>
#include <memory>
#include <string>

namespace GameEngine
{
class UIElement;
}

namespace GameEngine::SdfAndProcgeo
{

enum class SdfAndProcgeoMode : std::uint8_t
{
    SdfScene = 0,
    RockFormation = 1,
    RoadJunction = 2,
    BranchingSdf = 3,
    OrganismGrowth = 4
};

const char* SdfAndProcgeoModeLabel(SdfAndProcgeoMode mode);

struct SdfAndProcgeoSettings
{
    SdfAndProcgeoMode Mode = SdfAndProcgeoMode::SdfScene;
    SdfTraceSettings Sdf;
    RockFormationSettings Rock;
    RoadJunctionSettings Road;
    BranchingSdfSettings Branch;
    OrganismGrowthSettings Organism;

    void Sanitize();
    bool operator==(const SdfAndProcgeoSettings& other) const = default;
};

struct SdfAndProcgeoDiagnostics
{
    std::string PrimaryLine;
    std::string SecondaryLine;
    std::string SummaryLine;
};

class SdfAndProcgeoPanel final : public Editor::AssetBoundDockPanel, public Editor::IPanelUndoRedo
{
public:
    static constexpr const char* kPanelId = "SdfAndProcgeo";
    static constexpr const char* kAssetSourceAlias = "sdf-and-procgeo";
    static constexpr const char* kLayoutAssetPath = "UI/SdfAndProcgeoPanel.uxml";
    static constexpr const char* kStyleAssetPath = "UI/SdfAndProcgeoPanel.css";
    static constexpr const char* kChromeStyleAssetPath = "UI/SdfAndProcgeoChrome.css";
    static constexpr const char* kTabIconClass = "sdf-and-procgeo-tab-icon";

    SdfAndProcgeoPanel();
    ~SdfAndProcgeoPanel() override;

    void SetUndoRedoService(Editor::UndoRedoService* undo) override { m_Undo = undo; }

    const SdfAndProcgeoSettings& GetSettings() const { return *m_Settings; }
    const SdfAndProcgeoDiagnostics& GetLastDiagnostics() const { return m_LastDiagnostics; }

private:
    struct SettingsSnapshotState;

    void OnLayoutBound() override;
    void OnLayoutReconciled() override;
    void RebuildControls();
    void RefreshMetrics();
    void BeginEdit(const std::string& label);
    void CommitEdit();
    void ApplyImmediateEdit(const std::string& label, const SdfAndProcgeoSettings& nextSettings);
    void AddFloatSlider(UIElement& body,
                        const std::string& label,
                        float current,
                        float low,
                        float high,
                        float* memberPtr,
                        const char* tooltip);
    void BuildModeSection(UIElement& fields);
    void BuildSdfSection(UIElement& fields);
    void BuildRockSection(UIElement& fields);
    void BuildRoadSection(UIElement& fields);
    void BuildBranchSection(UIElement& fields);
    void BuildOrganismSection(UIElement& fields);

    std::shared_ptr<SdfAndProcgeoSettings> m_Settings;
    std::shared_ptr<bool> m_Alive;
    SdfAndProcgeoDiagnostics m_LastDiagnostics;
    Editor::UndoRedoService* m_Undo = nullptr;
    Editor::UndoRedoService::InteractiveEdit m_ActiveEdit;
};

} // namespace GameEngine::SdfAndProcgeo
