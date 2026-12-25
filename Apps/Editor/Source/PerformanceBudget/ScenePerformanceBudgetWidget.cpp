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

std::string_view ShortResolutionTag(TargetResolution resolution)
{
    switch (resolution)
    {
    case TargetResolution::P720:
        return "720p";
    case TargetResolution::P800:
        return "800p";
    case TargetResolution::P1080:
        return "1080p";
    case TargetResolution::P1440:
        return "1440p";
    case TargetResolution::P2160:
        return "4K";
    case TargetResolution::Native:
    default:
        return {};
    }
}

int DropdownIndexForPlatform(TargetPlatform platform)
{
    switch (platform)
    {
    case TargetPlatform::SteamDeck:
        return 1;
    case TargetPlatform::SteamMachine:
        return 2;
    case TargetPlatform::IOS_iPhone18Pro:
        return 3;
    case TargetPlatform::IOS_iPhone17Pro:
        return 4;
    case TargetPlatform::IOS_iPhone16Pro:
        return 5;
    case TargetPlatform::IOS:
        return 6;
    case TargetPlatform::IOS_iPhone14:
        return 7;
    case TargetPlatform::IOS_iPhone13:
        return 8;
    case TargetPlatform::IOS_iPhone12:
        return 9;
    case TargetPlatform::Android_AynOdin3:
        return 10;
    case TargetPlatform::Android_GalaxyS25Ultra:
        return 11;
    case TargetPlatform::Android_GalaxyS24Ultra:
        return 12;
    case TargetPlatform::Android_AynOdin2:
        return 13;
    case TargetPlatform::Android_AynThor:
        return 14;
    case TargetPlatform::Android:
        return 15;
    case TargetPlatform::Android_Pixel9Pro:
        return 16;
    case TargetPlatform::Android_Pixel8:
        return 17;
    case TargetPlatform::Android_GalaxyA55:
        return 18;
    case TargetPlatform::Web:
        return 19;
    case TargetPlatform::AppleSilicon_M5:
        return 20;
    case TargetPlatform::AppleSilicon_M4:
        return 21;
    case TargetPlatform::AppleSilicon:
        return 22;
    case TargetPlatform::AppleSilicon_M2:
        return 23;
    case TargetPlatform::AppleSilicon_M1:
        return 24;
    case TargetPlatform::DesktopHigh:
        return 25;
    case TargetPlatform::DesktopMid:
        return 26;
    case TargetPlatform::DesktopLow:
        return 27;
    case TargetPlatform::Desktop_NvidiaRtx5090:
        return 28;
    case TargetPlatform::Desktop_NvidiaRtx5070Ti:
        return 29;
    case TargetPlatform::Desktop_NvidiaRtx4070:
        return 30;
    case TargetPlatform::Desktop_NvidiaRtx3060:
        return 31;
    case TargetPlatform::Desktop_AmdRx7900Xtx:
        return 32;
    case TargetPlatform::Desktop_AmdRx9070Xt:
        return 33;
    case TargetPlatform::Desktop_AmdRx7800Xt:
        return 34;
    case TargetPlatform::Desktop_AmdRx6600:
        return 35;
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
    m_PreviewButton = MakeWeakRef(dynamic_cast<Button*>(FindById("PerfBudgetPreviewBtn"_sid)));
    m_ShaderWarnLabel = MakeWeakRef(dynamic_cast<Label*>(FindById("PerfBudgetShaderWarnLabel"_sid)));
    m_WarningButton = MakeWeakRef(dynamic_cast<Button*>(FindById("PerfBudgetWarningBtn"_sid)));
    m_OpenPanelButton = MakeWeakRef(dynamic_cast<Button*>(FindById("PerfBudgetOpenPanelBtn"_sid)));
}

void ScenePerformanceBudgetWidget::WireControls()
{
    if (Dropdown* dropdown = m_PlatformDropdown.Get())
    {
        std::vector<Dropdown::Option> options;
        options.push_back({"none", "No Target"});
        options.push_back({"steam_deck", "Steam Deck", "", "dropdown-icon--platform-steam-deck"});
        options.push_back({"steam_machine", "Steam Machine", "", "dropdown-icon--platform-steam-machine"});
        options.push_back({"ios_iphone_18_pro", "iPhone 18 Pro (A20 Pro)", "", "dropdown-icon--platform-ios"});
        options.push_back({"ios_iphone_17_pro", "iPhone 17 Pro (A19 Pro)", "", "dropdown-icon--platform-ios"});
        options.push_back({"ios_iphone_16_pro", "iPhone 16 Pro (A18 Pro)", "", "dropdown-icon--platform-ios"});
        options.push_back({"ios", "iPhone 15 Pro (A17 Pro)", "", "dropdown-icon--platform-ios"});
        options.push_back({"ios_iphone_14", "iPhone 14 (A15 5-Core)", "", "dropdown-icon--platform-ios"});
        options.push_back({"ios_iphone_13", "iPhone 13 (A15)", "", "dropdown-icon--platform-ios"});
        options.push_back({"ios_iphone_12", "iPhone 12 (A14)", "", "dropdown-icon--platform-ios"});
        options.push_back({"android_ayn_odin_3", "AYN Odin 3 (SD 8 Elite)", "", "dropdown-icon--platform-android"});
        options.push_back({"android_galaxy_s25_ultra", "Galaxy S25 Ultra", "", "dropdown-icon--platform-android"});
        options.push_back({"android_galaxy_s24_ultra", "Galaxy S24 Ultra", "", "dropdown-icon--platform-android"});
        options.push_back({"android_ayn_odin_2", "AYN Odin 2 (SD 8 Gen 2)", "", "dropdown-icon--platform-android"});
        options.push_back({"android_ayn_thor", "AYN Thor (SD 8 Gen 2)", "", "dropdown-icon--platform-android"});
        options.push_back({"android", "Galaxy S23 (Adreno 740)", "", "dropdown-icon--platform-android"});
        options.push_back({"android_pixel_9_pro", "Pixel 9 Pro (Tensor G4)", "", "dropdown-icon--platform-android"});
        options.push_back({"android_pixel_8", "Pixel 8 (Tensor G3)", "", "dropdown-icon--platform-android"});
        options.push_back({"android_galaxy_a55", "Galaxy A55 (Mid-Range)", "", "dropdown-icon--platform-android"});
        options.push_back({"web", "Web (WebGPU)", "", "dropdown-icon--platform-web"});
        options.push_back({"apple_silicon_m5", "Apple M5 (Mac)", "", "dropdown-icon--platform-mac"});
        options.push_back({"apple_silicon_m4", "Apple M4 (Mac)", "", "dropdown-icon--platform-mac"});
        options.push_back({"apple_silicon", "Apple M3 (Mac)", "", "dropdown-icon--platform-mac"});
        options.push_back({"apple_silicon_m2", "Apple M2 (Mac)", "", "dropdown-icon--platform-mac"});
        options.push_back({"apple_silicon_m1", "Apple M1 (Mac)", "", "dropdown-icon--platform-mac"});
        options.push_back({"desktop_high", "High-End Desktop", "", "dropdown-icon--platform-desktop"});
        options.push_back({"desktop_mid", "Mid-Range Desktop", "", "dropdown-icon--platform-desktop"});
        options.push_back({"desktop_low", "Low-End Desktop", "", "dropdown-icon--platform-desktop"});
        options.push_back({"desktop_nvidia_rtx_5090", "NVIDIA RTX 5090", "", "dropdown-icon--platform-desktop"});
        options.push_back({"desktop_nvidia_rtx_5070_ti", "NVIDIA RTX 5070 Ti", "", "dropdown-icon--platform-desktop"});
        options.push_back({"desktop_nvidia_rtx_4070", "NVIDIA RTX 4070", "", "dropdown-icon--platform-desktop"});
        options.push_back({"desktop_nvidia_rtx_3060", "NVIDIA RTX 3060", "", "dropdown-icon--platform-desktop"});
        options.push_back({"desktop_amd_rx_7900_xtx", "AMD RX 7900 XTX", "", "dropdown-icon--platform-desktop"});
        options.push_back({"desktop_amd_rx_9070_xt", "AMD RX 9070 XT", "", "dropdown-icon--platform-desktop"});
        options.push_back({"desktop_amd_rx_7800_xt", "AMD RX 7800 XT", "", "dropdown-icon--platform-desktop"});
        options.push_back({"desktop_amd_rx_6600", "AMD RX 6600", "", "dropdown-icon--platform-desktop"});
        dropdown->SetOptions(options, DropdownIndexForPlatform(kDefaultTargetPlatform));
        dropdown->SetAutoWidthPopup(true);
        dropdown->SetMode(Dropdown::Mode::Native);
        dropdown->SetNativeMenuInvoker(
            [](Dropdown& dd, const std::vector<std::string>&, int, std::function<void(int)> onSelected) {
                const TargetPlatform current = PerformanceBudgetState::Get().GetPlatform();
                constexpr int kPlatformMenuEstimatedHeightPx = 204;
                constexpr int kPlatformMenuGapPx = 4;
                const int anchorX = static_cast<int>(dd.GetLayoutX());
                const int rawAnchorY = static_cast<int>(dd.GetLayoutY());
                const int aboveY = rawAnchorY - kPlatformMenuEstimatedHeightPx - kPlatformMenuGapPx;
                const int anchorY = aboveY >= 8
                    ? aboveY
                    : static_cast<int>(dd.GetLayoutY() + dd.GetLayoutHeight()) + kPlatformMenuGapPx;
                const bool shown = PerformanceBudgetState::Get().ShowPlatformMenu(
                    anchorX, anchorY, current, [onSelected](TargetPlatform chosen) {
                        if (onSelected)
                            onSelected(DropdownIndexForPlatform(chosen));
                    });
                if (!shown)
                    dd.OpenMenuUi();
            });
        dropdown->SetTooltip("Target platform for frame-rate budget estimation");
        dropdown->SetOnValueChanged([](const std::string& value) {
            PerformanceBudgetState::Get().SetPlatform(ParsePlatformId(value));
        });
    }

    if (Slider* slider = m_FpsSlider.Get())
    {
        slider->SetMin(0.0f);
        slider->SetMax(static_cast<float>(kTargetFpsStops.size() - 1));
        slider->SetStep(1.0f);
        slider->SetTickMarks({0.0f, 1.0f, 2.0f, 3.0f, 4.0f});
        slider->SetTrackPaddingPx(6.0f);
        slider->SetTooltip("Target frame-rate budget (FPS)");
        slider->SetOnValueChanging([](const float& value) {
            PerformanceBudgetState::Get().PreviewTargetFps(
                TargetFpsForStopIndex(static_cast<int>(std::lround(value))));
        });
        slider->SetOnValueChanged([](const float& value) {
            PerformanceBudgetState::Get().CommitTargetFps(
                TargetFpsForStopIndex(static_cast<int>(std::lround(value))));
        });
    }

    if (ProgressBar* bar = m_LikelihoodBar.Get())
        bar->SetMax(100.0f);

    if (Button* previewBtn = m_PreviewButton.Get())
    {
        previewBtn->SetOnClick([](UIEvent&) {
            PerformanceBudgetState& state = PerformanceBudgetState::Get();
            state.SetPreviewDeviceLook(!state.GetPreviewDeviceLook());
        });
    }

    if (Button* warningBtn = m_WarningButton.Get())
    {
        warningBtn->SetOnClick([](UIEvent&) {
            EditorPanelRegistry::Get().OpenPanel(kPerformanceBudgetPanelId);
        });
    }

    if (Button* openPanelBtn = m_OpenPanelButton.Get())
    {
        openPanelBtn->SetTooltip("Open Performance Budget overview panel");
        openPanelBtn->SetOnClick([](UIEvent&) {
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
        slider->SetValueWithoutNotify(static_cast<float>(TargetFpsStopIndex(report.TargetFps)));

    if (Label* fpsLabel = m_FpsLabel.Get())
        fpsLabel->SetText(std::format("{} fps", report.TargetFps));

    PerformanceBudgetPanel::SetElementVisible(m_EstimateGroup.Get(), hasPlatform);
    PerformanceBudgetPanel::SetElementVisible(m_PreviewButton.Get(), hasPlatform);

    if (!hasPlatform)
    {
        if (Button* previewBtn = m_PreviewButton.Get())
            previewBtn->RemoveClass("active");
        PerformanceBudgetPanel::SetElementVisible(m_ShaderWarnLabel.Get(), false);
        PerformanceBudgetPanel::SetElementVisible(m_WarningButton.Get(), false);
        return;
    }

    const ShaderWarmupStatus warmup = state.GetShaderWarmupStatus();
    if (Label* shaderWarn = m_ShaderWarnLabel.Get())
    {
        PerformanceBudgetPanel::SetElementVisible(shaderWarn, warmup.Compiling);
        if (warmup.Compiling)
        {
            shaderWarn->SetText(warmup.Remaining > 0
                ? std::format("Shaders: {} left", warmup.Remaining)
                : std::string("Shaders compiling..."));
            shaderWarn->SetTooltip(std::format(
                "Warning: shaders and materials are still compiling for the selected device profile ({} / {}). Visual artifacts or missing meshes may appear until complete.",
                warmup.Completed,
                warmup.Total));
        }
    }

    if (Button* previewBtn = m_PreviewButton.Get())
    {
        const bool previewActive = state.GetPreviewDeviceLook();
        if (previewActive)
            previewBtn->AddClass("active");
        else
            previewBtn->RemoveClass("active");

        const std::optional<Settings::DeviceTier> tier = DeviceTierForTargetPlatform(report.Platform);
        const char* tierName = tier.has_value() ? Settings::DeviceTierToToken(*tier) : "none";
        previewBtn->SetTooltip(std::format(
            "Preview {} device tier look in the viewport ({}): applies render scale, anti-aliasing, LOD error budget, fog, clouds, rain, ocean, grass, shadows, post-process, ambient occlusion, surface blend, and update budgets.",
            tierName,
            previewActive ? "On" : "Off"));
    }

    const PlatformProfile* profile = FindPlatformProfile(report.Platform);
    const std::string_view platformName = profile ? profile->DisplayName : std::string_view("Target");

    if (ProgressBar* bar = m_LikelihoodBar.Get())
    {
        bar->SetValueWithoutNotify(report.LikelihoodPercent);
        PerformanceBudgetPanel::ApplySeverityBarClass(*bar, report.OverallSeverity);
        bar->SetTooltip(std::format(
            "Estimated {:.0f}% likelihood to hit {} FPS ({:.2f} ms budget) on {} at {}x{} (est. {:.2f} ms)",
            report.LikelihoodPercent,
            report.TargetFps,
            report.BudgetMs,
            platformName,
            report.ResolutionWidth,
            report.ResolutionHeight,
            report.EstimatedFrameMs));
    }

    if (Label* label = m_LikelihoodLabel.Get())
    {
        const std::string_view resTag =
            report.RequestedResolution != TargetResolution::Native
                ? ShortResolutionTag(report.RequestedResolution)
                : std::string_view{};
        if (!resTag.empty())
            label->SetText(std::format("{:.0f}% · {}", report.LikelihoodPercent, resTag));
        else
            label->SetText(std::format("{:.0f}%", report.LikelihoodPercent));
        label->SetTooltip(std::format("Estimated {:.2f} ms / {:.2f} ms budget ({}x{})",
                                      report.EstimatedFrameMs,
                                      report.BudgetMs,
                                      report.ResolutionWidth,
                                      report.ResolutionHeight));
    }

    PerformanceBudgetPanel::SetElementVisible(m_WarningButton.Get(), report.HasWarnings());
    if (Button* previewBtn = m_PreviewButton.Get())
    {
        previewBtn->SetOnClick([](UIEvent&) {
            PerformanceBudgetState& state = PerformanceBudgetState::Get();
            state.SetPreviewDeviceLook(!state.GetPreviewDeviceLook());
        });
    }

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
