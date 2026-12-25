#pragma once

#include "Editor/Registries/EditorPanelRegistry.h"
#include "FlipGridSolver.h"
#include "GranularSoilDeposition.h"
#include "SphFluidSolver.h"
#include "StiffRodSolver.h"
#include "UI/AssetBoundDockPanel.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace GameEngine
{
class Button;
class Label;
class UIElement;
}

namespace GameEngine::FluidPhysics
{

enum class SimulationMode : std::uint8_t
{
    Sph = 0,
    Flip = 1,
    Soil = 2,
    Rod = 3,
};

// Dockable Editor panel for interactive inspection, stepping, and parameter tuning of the
// four clean-room fluid, granular, and stiff-rod solvers.
class FluidPhysicsPanel final : public Editor::AssetBoundDockPanel, public Editor::IPanelUndoRedo
{
public:
    static constexpr const char* kPanelId = "FluidPhysics";
    static constexpr const char* kAssetSourceAlias = "fluid-physics";
    static constexpr const char* kLayoutAssetPath = "UI/FluidPhysicsPanel.uxml";
    static constexpr const char* kStyleAssetPath = "UI/FluidPhysicsPanel.css";
    static constexpr const char* kChromeStyleAssetPath = "UI/FluidPhysicsPanelChrome.css";
    static constexpr const char* kTabIconClass = "fluid-physics-tab-icon";

    FluidPhysicsPanel();
    ~FluidPhysicsPanel() override = default;

    void SetUndoRedoService(Editor::UndoRedoService* undo) override { m_Undo = undo; }

    void SetActiveMode(SimulationMode mode);
    SimulationMode GetActiveMode() const { return m_Mode; }

    void StepActiveSolver(float dt = 1.0f / 60.0f);
    void ResetActiveSolver();
    std::string GetTelemetrySummary() const;

protected:
    void OnLayoutBound() override;
    void OnLayoutReconciled() override;

private:
    void BindStaticControls();
    void UpdateModeButtons();
    void RebuildDynamicControls();
    void BuildSphControls(UIElement& host);
    void BuildFlipControls(UIElement& host);
    void BuildSoilControls(UIElement& host);
    void BuildRodControls(UIElement& host);

    void AddUndoableFloatSlider(UIElement* parent,
                                const std::string& label,
                                float currentValue,
                                float minValue,
                                float maxValue,
                                float defaultValue,
                                std::function<float()> getter,
                                std::function<void(float)> setter,
                                const char* tooltip = nullptr,
                                const char* unit = nullptr);

    void ResetSph();
    void ResetFlip();
    void ResetSoil();
    void ResetRod();
    void RefreshTelemetry();
    void SetStatus(const std::string& message);

    SimulationMode m_Mode = SimulationMode::Sph;
    bool m_Playing = false;
    int m_StepCount = 0;

    SphFluidSolver m_Sph;
    FlipGridSolver m_Flip;
    GranularSoilDeposition m_Soil;
    StiffRodSolver m_Rod;
    int m_SoilSourceX = 10;
    int m_SoilSourceZ = 10;

    Editor::UndoRedoService* m_Undo = nullptr;
    std::shared_ptr<bool> m_AliveToken;

    Button* m_PlayButton = nullptr;
    Button* m_StepButton = nullptr;
    Button* m_ResetButton = nullptr;
    Button* m_ModeSphButton = nullptr;
    Button* m_ModeFlipButton = nullptr;
    Button* m_ModeSoilButton = nullptr;
    Button* m_ModeRodButton = nullptr;
    Label* m_TelemetryTitle = nullptr;
    Label* m_TelemetryLine1 = nullptr;
    Label* m_TelemetryLine2 = nullptr;
    Label* m_TelemetryLine3 = nullptr;
    Label* m_StatusLabel = nullptr;
    UIElement* m_DynamicHost = nullptr;
};

} // namespace GameEngine::FluidPhysics
