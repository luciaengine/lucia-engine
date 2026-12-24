#pragma once

#include "ECS/ECS.h"
#include "Events/Event.h"
#include "PerformanceBudget/PerformanceBudgetModel.h"
#include "UI/AssetBoundDockPanel.h"
#include "UI/UIManagerRef.h"

#include <cstdint>
#include <functional>
#include <string>

namespace GameEngine
{
class Button;
class Dropdown;
class Foldout;
class Label;
class ProgressBar;
class ScrollView;
class TextArea;
class Toggle;
class UIElement;
class UIManager;
} // namespace GameEngine

namespace GameEngine::Editor
{

/// Dockable overview window showing why a scene is over or near its target
/// platform's frame-rate budget, sorted by cost with actionable reduction tips,
/// plus "Ask AI to fix" and "Cancel" actions.
class PerformanceBudgetPanel final : public AssetBoundDockPanel
{
public:
    PerformanceBudgetPanel();
    ~PerformanceBudgetPanel() override;

    static void Register();
    static void SetElementVisible(UIElement* element, bool visible);
    static void ApplySeverityBarClass(ProgressBar& bar, BudgetSeverity severity);

    std::string_view DeclaredTabIconClass() const override
    {
        return "dock-performance-budget-icon";
    }

    void OnOwnerManagerChanged(UIManager* owner) override;
    void Refresh();
    void SetClipboardWriterForTesting(std::function<void(const std::string&)> writer);

protected:
    void OnLayoutBound() override;
    void OnLayoutReconciled() override;

private:
    void BindElements();
    void RebuildCostDrivers(const PerformanceBudgetReport& report,
                            const PerformanceBudgetSample& sample);
    std::string CurrentPromptText() const;
    void WriteClipboard(const std::string& text) const;
    void OnCopyPromptClicked();
    void OnAskAiClicked();
    void OnCancelClicked();
    void ShowFeedback(const std::string& message);
    void SetHoveredEntity(ECS::EntityHandle entity);
    void ClearHoveredEntity();

    UIElement::WeakRef<UIElement> m_StatusBanner;
    UIElement::WeakRef<UIElement> m_StatusIcon;
    UIElement::WeakRef<Label> m_StatusHeadline;
    UIElement::WeakRef<UIElement> m_SummaryCard;
    UIElement::WeakRef<Label> m_PlatformSummary;
    UIElement::WeakRef<Dropdown> m_ScopeDropdown;
    UIElement::WeakRef<Dropdown> m_ResolutionDropdown;
    UIElement::WeakRef<Dropdown> m_UpscalingDropdown;
    UIElement::WeakRef<Label> m_TimingSummary;
    UIElement::WeakRef<ProgressBar> m_LikelihoodBar;
    UIElement::WeakRef<Label> m_LikelihoodValue;
    UIElement::WeakRef<Label> m_Disclaimer;
    UIElement::WeakRef<UIElement> m_DeviceProfileCard;
    UIElement::WeakRef<Toggle> m_PreviewToggle;
    UIElement::WeakRef<Label> m_DeviceTierSummary;
    UIElement::WeakRef<Label> m_DeviceRtSummary;
    UIElement::WeakRef<Label> m_DeviceFogOceanSummary;
    UIElement::WeakRef<Label> m_DeviceGrassAssetSummary;
    UIElement::WeakRef<Label> m_DevicePostRainSummary;
    UIElement::WeakRef<Label> m_DeviceShaderWarning;
    UIElement::WeakRef<ScrollView> m_Scroll;
    UIElement::WeakRef<UIElement> m_ScrollContent;
    UIElement::WeakRef<Foldout> m_PromptFoldout;
    UIElement::WeakRef<ScrollView> m_PromptScroll;
    UIElement::WeakRef<TextArea> m_PromptText;
    UIElement::WeakRef<Label> m_ActionFeedback;
    UIElement::WeakRef<Button> m_CancelButton;
    UIElement::WeakRef<Button> m_CopyPromptButton;
    UIElement::WeakRef<Button> m_AskAiButton;

    std::uint64_t m_WiredCancelId = 0;
    std::uint64_t m_WiredCopyPromptId = 0;
    std::uint64_t m_WiredAskAiId = 0;
    std::uint64_t m_WiredPromptFoldoutId = 0;
    std::uint64_t m_WiredPromptTextId = 0;
    std::uint64_t m_WiredScopeDropdownId = 0;
    std::uint64_t m_WiredResolutionDropdownId = 0;
    std::uint64_t m_WiredUpscalingDropdownId = 0;
    std::uint64_t m_WiredPreviewToggleId = 0;
    TargetPlatform m_LastPromptPlatform = TargetPlatform::None;
    std::string m_LastGeneratedPrompt;
    bool m_UserEditedPrompt = false;
    std::function<void(const std::string&)> m_ClipboardWriter;
    std::string m_LastContentSignature;
    ECS::EntityHandle m_HoveredEntity{};

    EventSubscription m_StateSubscription;
    UIManagerRef m_RefreshManager;
    std::uint64_t m_RefreshToken = 0;
};

} // namespace GameEngine::Editor
