#pragma once

#include "BalanceRecovery.h"
#include "FallBracing.h"
#include "ProceduralGait.h"

#include "Editor/Registries/EditorPanelRegistry.h"
#include "UI/AssetBoundDockPanel.h"

#include <chrono>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace GameEngine
{
class Button;
class FloatField;
class Label;
class Slider;
class UIElement;
}

namespace GameEngine::ActiveRagdoll
{

enum class ImpulsePreset
{
    LightPush,
    MediumShove,
    HardImpact,
    WallStumble
};

class ActiveRagdollPanel final : public Editor::AssetBoundDockPanel, public Editor::IPanelUndoRedo
{
  public:
    static constexpr const char* kPanelId = "ActiveRagdoll";
    static constexpr const char* kAssetSourceAlias = "active-ragdoll";
    static constexpr const char* kLayoutAssetPath = "UI/ActiveRagdollPanel.uxml";
    static constexpr const char* kStyleAssetPath = "UI/ActiveRagdollPanel.css";
    static constexpr const char* kChromeStyleAssetPath = "UI/ActiveRagdollChrome.css";
    static constexpr const char* kTabIconClass = "active-ragdoll-tab-icon";

    ActiveRagdollPanel();
    ~ActiveRagdollPanel() override;

    void SetUndoRedoService(Editor::UndoRedoService* undo) override { m_Undo = undo; }

    void ResetSimulation();
    void SimulateStep(float deltaSeconds);
    void ApplyImpulsePreset(ImpulsePreset preset);

    const ProceduralGaitPlanner& GetGaitPlanner() const { return m_GaitPlanner; }
    const BalanceRecoveryController& GetBalanceController() const { return m_BalanceController; }
    const FallBracingSolver& GetBracingSolver() const { return m_BracingSolver; }

  private:
    struct FloatBinding
    {
        Slider* SliderControl = nullptr;
        FloatField* FieldControl = nullptr;
        std::function<float()> ReadValue;
    };

    void OnLayoutBound() override;
    void OnPostLayout() override;

    void BuildGaitSection(UIElement* host);
    void BuildBalanceSection(UIElement* host);
    void BuildBracingSection(UIElement* host);

    void AddEditableFloatRow(UIElement* parent,
                             const std::string& label,
                             float minValue,
                             float maxValue,
                             float defaultValue,
                             const char* tooltip,
                             const char* unit,
                             std::function<float()> getter,
                             std::function<void(float)> setter,
                             std::function<void()> onApplied);

    void SyncAllParameterControls();
    void RefreshTelemetry();
    void SetStatus(const std::string& message);

    ProceduralGaitPlanner m_GaitPlanner;
    BalanceRecoveryController m_BalanceController;
    FallBracingSolver m_BracingSolver;

    GaitConfig m_GaitConfig;
    BalanceConfig m_BalanceConfig;
    FallBracingConfig m_BracingConfig;

    Mathematics::Vector3 m_RootPosition{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 m_PreviewVelocity{0.0f, 0.0f, 1.15f};
    SurfacePlane m_PreviewWall;
    bool m_Paused = false;
    bool m_WallActive = false;
    float m_PreviewTime = 0.0f;
    std::chrono::steady_clock::time_point m_LastTick;
    bool m_HasLastTick = false;

    Editor::UndoRedoService* m_Undo = nullptr;
    std::shared_ptr<bool> m_Alive;
    std::vector<FloatBinding> m_FloatBindings;

    Button* m_PlayPauseButton = nullptr;
    Label* m_BalanceBadge = nullptr;
    Label* m_BracingBadge = nullptr;
    Label* m_MetricGaitPhase = nullptr;
    Label* m_MetricSteppingLimbs = nullptr;
    Label* m_MetricCaptureOffset = nullptr;
    Label* m_MetricBodyVelocity = nullptr;
    Label* m_MetricBrakingForce = nullptr;
    Label* m_MetricHandBlend = nullptr;
    Label* m_StatusLabel = nullptr;
};

} // namespace GameEngine::ActiveRagdoll
