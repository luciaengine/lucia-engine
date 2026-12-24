#pragma once

#include "Events/Event.h"
#include "UI/UIElement.h"
#include "UI/UIManagerRef.h"

#include <cstdint>

namespace GameEngine
{
class Button;
class Dropdown;
class Label;
class ProgressBar;
class Slider;
class UIManager;
} // namespace GameEngine

namespace GameEngine::Editor
{

/// Scene View toolbar widget presenting target platform selection (Steam Deck /
/// Steam Machine), an FPS budget slider, an estimated frame-rate likelihood bar,
/// and an over-budget yellow warning button that opens the overview panel.
class ScenePerformanceBudgetWidget final : public UIElement
{
public:
    ScenePerformanceBudgetWidget();
    ~ScenePerformanceBudgetWidget() override;

    void OnOwnerManagerChanged(UIManager* owner) override;
    void SyncFromState();

private:
    void LoadLayout();
    void WireControls();
    void OnPeriodicRefresh();

    UIElement::WeakRef<Dropdown> m_PlatformDropdown;
    UIElement::WeakRef<Slider> m_FpsSlider;
    UIElement::WeakRef<Label> m_FpsLabel;
    UIElement::WeakRef<UIElement> m_EstimateGroup;
    UIElement::WeakRef<ProgressBar> m_LikelihoodBar;
    UIElement::WeakRef<Label> m_LikelihoodLabel;
    UIElement::WeakRef<Button> m_PreviewButton;
    UIElement::WeakRef<Label> m_ShaderWarnLabel;
    UIElement::WeakRef<Button> m_WarningButton;
    UIElement::WeakRef<Button> m_OpenPanelButton;

    EventSubscription m_StateSubscription;
    UIManagerRef m_RefreshManager;
    std::uint64_t m_RefreshToken = 0;
};

} // namespace GameEngine::Editor
