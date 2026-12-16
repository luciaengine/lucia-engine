#include "PerformanceBudget/ScenePerformanceBudgetWidget.h"

#include "Editor/Registries/EditorPanelRegistry.h"
#include "PerformanceBudget/PerformanceBudgetModel.h"
#include "PerformanceBudget/PerformanceBudgetPanel.h"
#include "PerformanceBudget/PerformanceBudgetState.h"
#include "Types/StringId.h"
#include "Types/StringUtils.h"
#include "UI/ControlLayoutLoader.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/ProgressBar.h"
#include "UI/Controls/Slider.h"
#include "UI/Registration/ElementRegistration.h"
#include "UI/UIEvents.h"
#include "UI/UIManager.h"

#include <cmath>
#include <format>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace GameEngine::Editor
{
namespace
{

constexpr const char* kLayoutAssetPath =
    "UI/controls/PerformanceBudget/ScenePerformanceBudgetWidget.uxml";
constexpr const char* kStyleAssetPath =
    "UI/controls/PerformanceBudget/ScenePerformanceBudgetWidget.css";

int DropdownIndexForPlatform(TargetPlatform platform)
{
    switch (platform)
    {
    case TargetPlatform::SteamDeck:
        return 1;
    case TargetPlatform::SteamMachine:
        return 2;
    case TargetPlatform::None:
    default:
        return 0;
    }
}

} // namespace

ScenePerformanceBudgetWidget::ScenePerformanceBudgetWidget()
{
    AddClass("perf-budget-toolbar-host");
    RequestSubtreeStyleAssetPath(kStyleAssetPath, "editor");
    LoadLayout();
    WireControls();
    m_StateSubscription =
        PerformanceBudgetState::Get().Changed().Subscribe([this]() { SyncFromState(); });
    SyncFromState();
}

ScenePerformanceBudgetWidget::~ScenePerformanceBudgetWidget()
{
    if (UIManager* manager = m_RefreshManager.Get(); manager && m_RefreshToken != 0)
        manager->UnregisterPeriodicRefresh(m_RefreshToken);
}

void ScenePerformanceBudgetWidget::OnOwnerManagerChanged(UIManager* owner)
{
    UIElement::OnOwnerManagerChanged(owner);
    if (UIManager* previous = m_RefreshManager.Get(); previous && m_RefreshToken != 0)
        previous->UnregisterPeriodicRefresh(m_RefreshToken);
    m_RefreshToken = 0;
    m_RefreshManager = UIManagerRef(owner);
    if (!owner)
        return;
    m_RefreshToken = owner->RegisterPeriodicRefresh([this]() { OnPeriodicRefresh(); });
}

void ScenePerformanceBudgetWidget::LoadLayout()
{
    std::unique_ptr<UIElement> content = ControlLayoutLoader::Load(kLayoutAssetPath, {});
    if (!content)
        return;
    AddChild(std::move(content));

    m_PlatformDropdown = MakeWeakRef(dynamic_cast<Dropdown*>(FindById("PerfBudgetPlatformDropdown"_sid)));
    m_FpsSlider = MakeWeakRef(dynamic_cast<Slider*>(FindById("PerfBudgetFpsSlider"_sid)));
    m_FpsLabel = MakeWeakRef(dynamic_cast<Label*>(FindById("PerfBudgetFpsLabel"_sid)));
    m_EstimateGroup = MakeWeakRef(FindById("PerfBudgetEstimateGroup"_sid));
    m_LikelihoodBar = MakeWeakRef(dynamic_cast<ProgressBar*>(FindById("PerfBudgetLikelihoodBar"_sid)));
    m_LikelihoodLabel = MakeWeakRef(dynamic_cast<Label*>(FindById("PerfBudgetLikelihoodLabel"_sid)));
    m_WarningButton = MakeWeakRef(dynamic_cast<Button*>(FindById("PerfBudgetWarningBtn"_sid)));
}

void ScenePerformanceBudgetWidget::WireControls()
{
    if (Dropdown* dropdown = m_PlatformDropdown.Get())
    {
        std::vector<Dropdown::Option> options;
        options.push_back({"none", "No Target"});
        options.push_back({"steam_deck", "Steam Deck", "", "dropdown-icon--platform-steam-deck"});
        options.push_back({"steam_machine", "Steam Machine", "", "dropdown-icon--platform-steam-machine"});
        dropdown->SetOptions(options, 0);
        dropdown->SetAutoWidthPopup(true);
        dropdown->SetTooltip("Target platform for frame-rate budget estimation");
        dropdown->SetOnValueChanged([](const std::string& value) {
            PerformanceBudgetState::Get().SetPlatform(ParsePlatformId(value));
        });
    }

    if (Slider* slider = m_FpsSlider.Get())
    {
        slider->SetMin(static_cast<float>(kMinTargetFps));
        slider->SetMax(static_cast<float>(kMaxTargetFps));
        slider->SetStep(static_cast<float>(kTargetFpsStep));
        slider->SetTickMarks({30.0f, 60.0f, 90.0f, 120.0f});
        slider->SetTrackPaddingPx(6.0f);
        slider->SetTooltip("Target frame-rate budget (FPS)");
        slider->SetOnValueChanging([](const float& value) {
            PerformanceBudgetState::Get().PreviewTargetFps(static_cast<int>(std::lround(value)));
        });
        slider->SetOnValueChanged([](const float& value) {
            PerformanceBudgetState::Get().CommitTargetFps(static_cast<int>(std::lround(value)));
        });
    }

    if (ProgressBar* bar = m_LikelihoodBar.Get())
        bar->SetMax(100.0f);

    if (Button* warningBtn = m_WarningButton.Get())
    {
        warningBtn->SetOnClick([](UIEvent&) {
            EditorPanelRegistry::Get().OpenPanel(kPerformanceBudgetPanelId);
        });
    }
}

void ScenePerformanceBudgetWidget::OnPeriodicRefresh()
{
    if (GetLayoutWidth() <= 0.0f || GetLayoutHeight() <= 0.0f)
        return;
    PerformanceBudgetState::Get().RefreshFromEngine();
}

void ScenePerformanceBudgetWidget::SyncFromState()
{
    PerformanceBudgetState& state = PerformanceBudgetState::Get();
    const PerformanceBudgetReport& report = state.GetReport();
    const bool hasPlatform = (report.Platform != TargetPlatform::None);

    if (Dropdown* dropdown = m_PlatformDropdown.Get())
    {
        if (!dropdown->IsMenuOpen())
        {
            dropdown->SetSelectedIndexWithoutNotify(DropdownIndexForPlatform(report.Platform));
            dropdown->SetHeaderText(hasPlatform ? std::string{} : "Target Platform");
        }
    }

    if (Slider* slider = m_FpsSlider.Get())
        slider->SetValueWithoutNotify(static_cast<float>(report.TargetFps));

    if (Label* fpsLabel = m_FpsLabel.Get())
        fpsLabel->SetText(std::format("{} fps", report.TargetFps));

    PerformanceBudgetPanel::SetElementVisible(m_EstimateGroup.Get(), hasPlatform);

    if (!hasPlatform)
    {
        PerformanceBudgetPanel::SetElementVisible(m_WarningButton.Get(), false);
        return;
    }

    const PlatformProfile* profile = FindPlatformProfile(report.Platform);
    const std::string_view platformName = profile ? profile->DisplayName : std::string_view("Target");

    if (ProgressBar* bar = m_LikelihoodBar.Get())
    {
        bar->SetValueWithoutNotify(report.LikelihoodPercent);
        PerformanceBudgetPanel::ApplySeverityBarClass(*bar, report.OverallSeverity);
        bar->SetTooltip(std::format(
            "Estimated {:.0f}% likelihood to hit {} FPS ({:.2f} ms budget) on {} (est. {:.2f} ms)",
            report.LikelihoodPercent,
            report.TargetFps,
            report.BudgetMs,
            platformName,
            report.EstimatedFrameMs));
    }

    if (Label* label = m_LikelihoodLabel.Get())
    {
        label->SetText(std::format("{:.0f}%", report.LikelihoodPercent));
        label->SetTooltip(std::format("Estimated {:.2f} ms / {:.2f} ms budget",
                                      report.EstimatedFrameMs, report.BudgetMs));
    }

    PerformanceBudgetPanel::SetElementVisible(m_WarningButton.Get(), report.HasWarnings());
    if (Button* warningBtn = m_WarningButton.Get())
    {
        if (report.HasWarnings())
        {
            std::vector<std::string> tooltipParts;
            if (report.IsOverBudget)
            {
                tooltipParts.push_back(std::format("Over budget on {} (+{:.2f} ms over {:.2f} ms for {} FPS)",
                                                   platformName,
                                                   report.OverBudgetMs,
                                                   report.BudgetMs,
                                                   report.TargetFps));
            }
            if (!report.UnsupportedFeatures.empty())
            {
                std::vector<std::string_view> previewNames;
                const std::size_t previewCount = std::min<std::size_t>(report.UnsupportedFeatures.size(), 2);
                previewNames.reserve(previewCount);
                for (std::size_t i = 0; i < previewCount; ++i)
                    previewNames.push_back(report.UnsupportedFeatures[i].FeatureName);
                std::string names = GameEngine::Join(previewNames, ", ");
                if (report.UnsupportedFeatures.size() > previewCount)
                    names += std::format(" +{} more", report.UnsupportedFeatures.size() - previewCount);

                tooltipParts.push_back(std::format(
                    "{} feature(s) unavailable on {} ({})",
                    report.UnsupportedFeatures.size(),
                    platformName,
                    names));
            }
            std::string tooltip = GameEngine::Join(tooltipParts, "; ");
            tooltip += ". Click for overview and reduction tips.";
            warningBtn->SetTooltip(tooltip);
        }
    }
}

} // namespace GameEngine::Editor

namespace RegisterWidgets
{
static auto s_reg_scenePerformanceBudgetWidget =
    GameEngine::UIRegistration::RegisterWithFactory<GameEngine::Editor::ScenePerformanceBudgetWidget>(
        "ScenePerformanceBudgetWidget",
        []() { return std::make_unique<GameEngine::Editor::ScenePerformanceBudgetWidget>(); });
}
