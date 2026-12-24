#include "PerformanceBudget/PerformanceBudgetPanel.h"

#include "Assets/AssetRegistry.h"
#include "Editor/Registries/EditorAssistantBridge.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "EditorPanelIds.h"
#include "Mathematics/Interpolation.h"
#include "PerformanceBudget/PerformanceBudgetState.h"
#include "Platform/Clipboard.h"
#include "Types/StringId.h"
#include "UI/ControlLayoutLoader.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Foldout.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/ProgressBar.h"
#include "UI/Controls/ScrollView.h"
#include "UI/Controls/TextArea.h"
#include "UI/Controls/Toggle.h"
#include "UI/ElementBuilder.h"
#include "UI/UIEvents.h"
#include "UI/UIManager.h"

#include <algorithm>
#include <format>
#include <memory>
#include <string>
#include <utility>

namespace GameEngine::Editor
{
namespace
{

constexpr const char* kLayoutAssetPath =
    "UI/panels/PerformanceBudget/PerformanceBudgetPanel.uxml";
constexpr const char* kStyleAssetPath =
    "UI/panels/PerformanceBudget/PerformanceBudgetPanel.css";
constexpr const char* kHiddenClass = "hidden";

constexpr const char* kBannerOverClass = "perf-budget-banner-over";
constexpr const char* kBannerTightClass = "perf-budget-banner-tight";
constexpr const char* kBannerGoodClass = "perf-budget-banner-good";
constexpr const char* kBannerIdleClass = "perf-budget-banner-idle";

constexpr const char* kIconOkClass = "perf-budget-status-icon-ok";
constexpr const char* kIconIdleClass = "perf-budget-status-icon-idle";

constexpr const char* kBarGoodClass = "perf-budget-bar-good";
constexpr const char* kBarTightClass = "perf-budget-bar-tight";
constexpr const char* kBarOverClass = "perf-budget-bar-over";

int DropdownIndexForResolution(TargetResolution resolution)
{
    switch (resolution)
    {
    case TargetResolution::P720:
        return 1;
    case TargetResolution::P800:
        return 2;
    case TargetResolution::P1080:
        return 3;
    case TargetResolution::P1440:
        return 4;
    case TargetResolution::P2160:
        return 5;
    case TargetResolution::Native:
    default:
        return 0;
    }
}

int DropdownIndexForUpscaling(TargetUpscaling upscaling)
{
    switch (upscaling)
    {
    case TargetUpscaling::UltraQuality:
        return 1;
    case TargetUpscaling::Quality:
        return 2;
    case TargetUpscaling::Balanced:
        return 3;
    case TargetUpscaling::Performance:
        return 4;
    case TargetUpscaling::Native:
    default:
        return 0;
    }
}

int DropdownIndexForScope(BudgetScope scope)
{
    return scope == BudgetScope::GameView ? 1 : 0;
}

const char* DeviceTierDisplayName(Settings::DeviceTier tier)
{
    switch (tier)
    {
    case Settings::DeviceTier::Mobile:
        return "Mobile";
    case Settings::DeviceTier::HandheldLow:
        return "Handheld Low";
    case Settings::DeviceTier::Handheld:
        return "Handheld";
    case Settings::DeviceTier::CompactDesktop:
        return "Compact Desktop";
    case Settings::DeviceTier::Desktop:
        return "Desktop";
    }
    return "Unknown";
}

const char* ReflectionModeLabel(std::uint8_t mode)
{
    switch (mode)
    {
    case 1u:
        return "RayTraced";
    case 2u:
        return "Hybrid";
    default:
        return "ScreenSpace";
    }
}

const char* OceanQualityLabel(Ocean::OceanQuality quality)
{
    switch (quality)
    {
    case Ocean::OceanQuality::Low:
        return "Low";
    case Ocean::OceanQuality::Medium:
        return "Medium";
    case Ocean::OceanQuality::High:
        return "High";
    }
    return "Unknown";
}

const char* FroxelLightingLabel(Rendering::Passes::VolumetricFroxelLightingMode mode)
{
    return mode == Rendering::Passes::VolumetricFroxelLightingMode::Unified ? "Unified" : "Off";
}

void ApplyBannerState(UIElement* banner, UIElement* icon, const PerformanceBudgetReport& report)
{
    if (banner)
    {
        banner->RemoveClass(kBannerOverClass);
        banner->RemoveClass(kBannerTightClass);
        banner->RemoveClass(kBannerGoodClass);
        banner->RemoveClass(kBannerIdleClass);
    }
    if (icon)
    {
        icon->RemoveClass(kIconOkClass);
        icon->RemoveClass(kIconIdleClass);
    }

    if (report.Platform == TargetPlatform::None)
    {
        if (banner)
            banner->AddClass(kBannerIdleClass);
        if (icon)
            icon->AddClass(kIconIdleClass);
        return;
    }

    switch (report.OverallSeverity)
    {
    case BudgetSeverity::OverBudget:
        if (banner)
            banner->AddClass(kBannerOverClass);
        break;
    case BudgetSeverity::Tight:
        if (banner)
            banner->AddClass(kBannerTightClass);
        break;
    case BudgetSeverity::Good:
        if (banner)
            banner->AddClass(kBannerGoodClass);
        if (icon && report.UnsupportedFeatures.empty())
            icon->AddClass(kIconOkClass);
        break;
    }
}

std::string ComputeContentSignature(const PerformanceBudgetReport& report,
                                    const PerformanceBudgetSample& sample)
{
    std::string sig = std::format("{}:{}:{}:{}:{}:{}x{}:{}:{}:{:.2f}:",
                                  static_cast<int>(report.Platform),
                                  static_cast<int>(report.Scope),
                                  report.UsedGameCamera ? 1 : 0,
                                  report.UsedGameViewGpuTimings ? 1 : 0,
                                  report.TargetFps,
                                  report.ResolutionWidth,
                                  report.ResolutionHeight,
                                  static_cast<int>(report.Upscaling),
                                  report.UsedLiveGpuTimings ? 1 : 0,
                                  report.EstimatedFrameMs);
    sig += report.GameCameraName + ';';
    for (const UnsupportedFeatureWarning& warning : report.UnsupportedFeatures)
    {
        sig += std::format("U:{}|{}|{}|{}|{};",
                           warning.FeatureName,
                           warning.Reason,
                           warning.FixHint,
                           warning.Entity.Bits(),
                           static_cast<int>(warning.FixKind));
    }
    for (const CostCategoryBreakdown& cat : report.Categories)
    {
        sig += std::format("{}={:.2f}|{}|{};",
                           cat.Name,
                           cat.EstimatedMs,
                           cat.MetricsSummary,
                           cat.ReductionTip);
    }
    for (const HeavyMeshEntry& mesh : sample.TopHeavyMeshes)
    {
        sig += std::format("{}#{}:{}:{};",
                           mesh.Name,
                           mesh.Triangles,
                           mesh.HasLod ? 1 : 0,
                           mesh.Entity.Bits());
    }
    return sig;
}

} // namespace

PerformanceBudgetPanel::PerformanceBudgetPanel()
    : AssetBoundDockPanel("Performance Budget",
                          std::string(kAssetSourceAliasEditor),
                          kLayoutAssetPath,
                          {})
{
    AddClass("perf-budget-panel");
    RequestSubtreeStyleAssetPath(kStyleAssetPath, "editor");
    m_StateSubscription = PerformanceBudgetState::Get().Changed().Subscribe([this]() { Refresh(); });
}

PerformanceBudgetPanel::~PerformanceBudgetPanel()
{
    ClearHoveredEntity();
    if (UIManager* manager = m_RefreshManager.Get(); manager && m_RefreshToken != 0)
        manager->UnregisterPeriodicRefresh(m_RefreshToken);
}

void PerformanceBudgetPanel::OnOwnerManagerChanged(UIManager* owner)
{
    AssetBoundDockPanel::OnOwnerManagerChanged(owner);
    if (UIManager* previous = m_RefreshManager.Get(); previous && m_RefreshToken != 0)
        previous->UnregisterPeriodicRefresh(m_RefreshToken);
    m_RefreshToken = 0;
    m_RefreshManager = UIManagerRef(owner);
    if (!owner)
    {
        ClearHoveredEntity();
        return;
    }
    m_RefreshToken = owner->RegisterPeriodicRefresh([this]() {
        if (GetLayoutWidth() <= 0.0f || GetLayoutHeight() <= 0.0f)
            return;
        PerformanceBudgetState::Get().RefreshFromEngine();
    });
}

void PerformanceBudgetPanel::OnLayoutBound()
{
    BindElements();
}

void PerformanceBudgetPanel::OnLayoutReconciled()
{
    BindElements();
}

void PerformanceBudgetPanel::SetClipboardWriterForTesting(std::function<void(const std::string&)> writer)
{
    m_ClipboardWriter = std::move(writer);
}

void PerformanceBudgetPanel::BindElements()
{
    m_StatusBanner = MakeWeakRef(FindById("PerfBudgetStatusBanner"_sid));
    m_StatusIcon = MakeWeakRef(FindById("PerfBudgetStatusIcon"_sid));
    m_StatusHeadline = MakeWeakRef(dynamic_cast<Label*>(FindById("PerfBudgetStatusHeadline"_sid)));
    m_SummaryCard = MakeWeakRef(FindById("PerfBudgetSummaryCard"_sid));
    m_PlatformSummary = MakeWeakRef(dynamic_cast<Label*>(FindById("PerfBudgetPlatformSummary"_sid)));
    m_ScopeDropdown = MakeWeakRef(dynamic_cast<Dropdown*>(FindById("PerfBudgetScopeDropdown"_sid)));
    m_ResolutionDropdown = MakeWeakRef(dynamic_cast<Dropdown*>(FindById("PerfBudgetResolutionDropdown"_sid)));
    m_UpscalingDropdown = MakeWeakRef(dynamic_cast<Dropdown*>(FindById("PerfBudgetUpscalingDropdown"_sid)));
    m_TimingSummary = MakeWeakRef(dynamic_cast<Label*>(FindById("PerfBudgetTimingSummary"_sid)));
    m_LikelihoodBar = MakeWeakRef(dynamic_cast<ProgressBar*>(FindById("PerfBudgetPanelLikelihoodBar"_sid)));
    m_LikelihoodValue = MakeWeakRef(dynamic_cast<Label*>(FindById("PerfBudgetPanelLikelihoodValue"_sid)));
    m_Disclaimer = MakeWeakRef(dynamic_cast<Label*>(FindById("PerfBudgetDisclaimer"_sid)));
    m_DeviceProfileCard = MakeWeakRef(FindById("PerfBudgetDeviceProfileCard"_sid));
    m_PreviewToggle = MakeWeakRef(dynamic_cast<Toggle*>(FindById("PerfBudgetPreviewToggle"_sid)));
    m_DeviceTierSummary = MakeWeakRef(dynamic_cast<Label*>(FindById("PerfBudgetDeviceTierSummary"_sid)));
    m_DeviceRtSummary = MakeWeakRef(dynamic_cast<Label*>(FindById("PerfBudgetDeviceRtSummary"_sid)));
    m_DeviceFogOceanSummary = MakeWeakRef(dynamic_cast<Label*>(FindById("PerfBudgetDeviceFogOceanSummary"_sid)));
    m_DeviceGrassAssetSummary = MakeWeakRef(dynamic_cast<Label*>(FindById("PerfBudgetDeviceGrassAssetSummary"_sid)));
    m_DevicePostRainSummary = MakeWeakRef(dynamic_cast<Label*>(FindById("PerfBudgetDevicePostRainSummary"_sid)));
    m_DeviceShaderWarning = MakeWeakRef(dynamic_cast<Label*>(FindById("PerfBudgetDeviceShaderWarning"_sid)));
    m_Scroll = MakeWeakRef(dynamic_cast<ScrollView*>(FindById("PerfBudgetScroll"_sid)));
    m_PromptFoldout = MakeWeakRef(dynamic_cast<Foldout*>(FindById("PerfBudgetPromptFoldout"_sid)));
    m_PromptScroll = MakeWeakRef(dynamic_cast<ScrollView*>(FindById("PerfBudgetPromptScroll"_sid)));
    m_PromptText = MakeWeakRef(dynamic_cast<TextArea*>(FindById("PerfBudgetPromptText"_sid)));
    if (ScrollView* promptScroll = m_PromptScroll.Get(); promptScroll && !m_PromptText.Get())
    {
        auto builtPrompt = UI::Element<TextArea>()
            .Id("PerfBudgetPromptText")
            .Class("perf-budget-prompt-text")
            .Build();
        if (builtPrompt)
        {
            m_PromptText = MakeWeakRef(builtPrompt.get());
            promptScroll->AddContent(std::move(builtPrompt));
        }
    }
    m_ActionFeedback = MakeWeakRef(dynamic_cast<Label*>(FindById("PerfBudgetActionFeedback"_sid)));
    m_CancelButton = MakeWeakRef(dynamic_cast<Button*>(FindById("PerfBudgetCancelBtn"_sid)));
    m_CopyPromptButton = MakeWeakRef(dynamic_cast<Button*>(FindById("PerfBudgetCopyPromptBtn"_sid)));
    m_AskAiButton = MakeWeakRef(dynamic_cast<Button*>(FindById("PerfBudgetAskAiBtn"_sid)));
    m_ScrollContent = {};
    m_LastContentSignature.clear();

    if (ProgressBar* bar = m_LikelihoodBar.Get())
        bar->SetMax(100.0f);

    if (Dropdown* scopeDropdown = m_ScopeDropdown.Get())
    {
        if (scopeDropdown->GetInstanceId() != m_WiredScopeDropdownId)
        {
            m_WiredScopeDropdownId = scopeDropdown->GetInstanceId();
            std::vector<Dropdown::Option> options;
            options.push_back({"whole_scene", "Whole Scene"});
            options.push_back({"game_view", "Game View"});
            scopeDropdown->SetOptions(options, 0);
            scopeDropdown->SetTooltip("Estimate across the entire scene or scoped to the active Game View camera and passes");
            scopeDropdown->SetOnValueChanged([](const std::string& value) {
                PerformanceBudgetState::Get().SetScope(ParseBudgetScopeId(value));
            });
        }
    }

    if (Dropdown* resolutionDropdown = m_ResolutionDropdown.Get())
    {
        if (resolutionDropdown->GetInstanceId() != m_WiredResolutionDropdownId)
        {
            m_WiredResolutionDropdownId = resolutionDropdown->GetInstanceId();
            std::vector<Dropdown::Option> options;
            options.push_back({"native", "Platform Default"});
            options.push_back({"720p", "720p (1280x720)"});
            options.push_back({"800p", "800p (1280x800)"});
            options.push_back({"1080p", "1080p (1920x1080)"});
            options.push_back({"1440p", "1440p (2560x1440)"});
            options.push_back({"2160p", "4K (3840x2160)"});
            resolutionDropdown->SetOptions(options, 0);
            resolutionDropdown->SetTooltip("Target render resolution for frame-budget estimation");
            resolutionDropdown->SetOnValueChanged([](const std::string& value) {
                PerformanceBudgetState::Get().SetResolution(ParseResolutionId(value));
            });
        }
    }

    if (Dropdown* upscalingDropdown = m_UpscalingDropdown.Get())
    {
        if (upscalingDropdown->GetInstanceId() != m_WiredUpscalingDropdownId)
        {
            m_WiredUpscalingDropdownId = upscalingDropdown->GetInstanceId();
            std::vector<Dropdown::Option> options;
            options.push_back({"native", "Native (100%)"});
            options.push_back({"ultra_quality", "Ultra Quality (77%)"});
            options.push_back({"quality", "Quality (67%)"});
            options.push_back({"balanced", "Balanced (59%)"});
            options.push_back({"performance", "Performance (50%)"});
            upscalingDropdown->SetOptions(options, 0);
            upscalingDropdown->SetTooltip("Render scale / temporal upscaling factor");
            upscalingDropdown->SetOnValueChanged([](const std::string& value) {
                PerformanceBudgetState::Get().SetUpscaling(ParseUpscalingId(value));
            });
        }
    }

    if (Toggle* previewToggle = m_PreviewToggle.Get())
    {
        if (previewToggle->GetInstanceId() != m_WiredPreviewToggleId)
        {
            m_WiredPreviewToggleId = previewToggle->GetInstanceId();
            previewToggle->SetTooltip(
                "Apply the resolved Device Tier Profile live in the Scene View viewport");
            previewToggle->SetOnValueChanged([](const bool& enabled) {
                PerformanceBudgetState::Get().SetPreviewDeviceLook(enabled);
            });
        }
    }

    if (Foldout* foldout = m_PromptFoldout.Get())
    {
        if (foldout->GetInstanceId() != m_WiredPromptFoldoutId)
        {
            m_WiredPromptFoldoutId = foldout->GetInstanceId();
            foldout->SetTitle("AI Fix Prompt");
            foldout->SetExpanded(false);
        }
    }

    if (TextArea* promptText = m_PromptText.Get())
    {
        if (promptText->GetInstanceId() != m_WiredPromptTextId)
        {
            m_WiredPromptTextId = promptText->GetInstanceId();
            auto trackEdit = [this](const std::string& text) {
                m_UserEditedPrompt = !text.empty() && (text != m_LastGeneratedPrompt);
            };
            promptText->SetOnValueChanging(trackEdit);
            promptText->SetOnValueChanged(trackEdit);
        }
    }

    if (Button* cancelBtn = m_CancelButton.Get())
    {
        if (cancelBtn->GetInstanceId() != m_WiredCancelId)
        {
            m_WiredCancelId = cancelBtn->GetInstanceId();
            cancelBtn->SetOnClick([this](UIEvent&) { OnCancelClicked(); });
        }
    }

    if (Button* copyBtn = m_CopyPromptButton.Get())
    {
        if (copyBtn->GetInstanceId() != m_WiredCopyPromptId)
        {
            m_WiredCopyPromptId = copyBtn->GetInstanceId();
            copyBtn->SetTooltip("Copy the AI optimization prompt to your clipboard");
            copyBtn->SetOnClick([this](UIEvent&) { OnCopyPromptClicked(); });
        }
    }

    if (Button* askBtn = m_AskAiButton.Get())
    {
        if (askBtn->GetInstanceId() != m_WiredAskAiId)
        {
            m_WiredAskAiId = askBtn->GetInstanceId();
            askBtn->SetTooltip("Send the AI optimization prompt to the built-in AI Assistant");
            askBtn->SetOnClick([this](UIEvent&) { OnAskAiClicked(); });
        }
    }

    Refresh();
}

void PerformanceBudgetPanel::Refresh()
{
    if (!IsLayoutBound())
        return;

    PerformanceBudgetState& state = PerformanceBudgetState::Get();
    const PerformanceBudgetReport& report = state.GetReport();
    const PerformanceBudgetSample& sample = state.GetSample();
    const bool hasPlatform = (report.Platform != TargetPlatform::None);

    ApplyBannerState(m_StatusBanner.Get(), m_StatusIcon.Get(), report);
    SetElementVisible(m_SummaryCard.Get(), hasPlatform);
    SetElementVisible(m_DeviceProfileCard.Get(), hasPlatform);
    SetElementVisible(m_Scroll.Get(), hasPlatform);
    SetElementVisible(m_PromptFoldout.Get(), hasPlatform);

    if (Button* copyBtn = m_CopyPromptButton.Get())
        copyBtn->SetEnabled(hasPlatform);
    if (Button* askBtn = m_AskAiButton.Get())
        askBtn->SetEnabled(hasPlatform);

    if (!hasPlatform)
    {
        m_LastPromptPlatform = TargetPlatform::None;
        m_UserEditedPrompt = false;
        m_LastGeneratedPrompt.clear();
        if (TextArea* promptText = m_PromptText.Get())
            promptText->SetValueWithoutNotify({});
        if (Label* headline = m_StatusHeadline.Get())
            headline->SetText("Toggle Performance Budget in the Scene View toolbar and select a target platform.");
        return;
    }

    const PlatformProfile* profile = FindPlatformProfile(report.Platform);
    const std::string_view platformName = profile ? profile->DisplayName : std::string_view("Target");
    const std::string_view specs = profile ? profile->SpecsSummary : std::string_view("");

    if (Dropdown* scopeDropdown = m_ScopeDropdown.Get())
    {
        if (!scopeDropdown->IsMenuOpen())
        {
            scopeDropdown->SetSelectedIndexWithoutNotify(
                DropdownIndexForScope(report.Scope));
        }
    }

    if (Dropdown* resolutionDropdown = m_ResolutionDropdown.Get())
    {
        if (!resolutionDropdown->IsMenuOpen())
        {
            resolutionDropdown->SetSelectedIndexWithoutNotify(
                DropdownIndexForResolution(report.RequestedResolution));
        }
    }

    if (Dropdown* upscalingDropdown = m_UpscalingDropdown.Get())
    {
        if (!upscalingDropdown->IsMenuOpen())
        {
            upscalingDropdown->SetSelectedIndexWithoutNotify(
                DropdownIndexForUpscaling(report.Upscaling));
        }
    }

    if (Label* headline = m_StatusHeadline.Get())
    {
        if (report.IsOverBudget && !report.UnsupportedFeatures.empty())
        {
            headline->SetText(std::format(
                "Over budget on {} (+{:.2f} ms) · {} feature(s) unavailable",
                platformName, report.OverBudgetMs, report.UnsupportedFeatures.size()));
        }
        else if (report.IsOverBudget)
        {
            headline->SetText(std::format(
                "Over budget on {} by +{:.2f} ms ({} FPS target)",
                platformName, report.OverBudgetMs, report.TargetFps));
        }
        else if (!report.UnsupportedFeatures.empty())
        {
            headline->SetText(std::format(
                "{} feature(s) unavailable on {} ({} FPS target)",
                report.UnsupportedFeatures.size(), platformName, report.TargetFps));
        }
        else if (report.OverallSeverity == BudgetSeverity::Tight)
        {
            headline->SetText(std::format(
                "Tight budget on {} ({:.0f}% likelihood for {} FPS)",
                platformName, report.LikelihoodPercent, report.TargetFps));
        }
        else
        {
            headline->SetText(std::format(
                "Within budget on {} ({:.0f}% likelihood for {} FPS)",
                platformName, report.LikelihoodPercent, report.TargetFps));
        }
    }

    if (Label* platformLabel = m_PlatformSummary.Get())
        platformLabel->SetText(std::format("{} — {}", platformName, specs));

    if (Label* timingLabel = m_TimingSummary.Get())
    {
        if (report.RenderScale < 0.999f)
        {
            timingLabel->SetText(std::format(
                "Estimated: {:.2f} ms   |   Budget: {:.2f} ms ({} FPS @ {}x{} -> {}x{})",
                report.EstimatedFrameMs,
                report.BudgetMs,
                report.TargetFps,
                report.ResolutionWidth,
                report.ResolutionHeight,
                report.InternalWidth,
                report.InternalHeight));
        }
        else
        {
            timingLabel->SetText(std::format(
                "Estimated: {:.2f} ms   |   Budget: {:.2f} ms ({} FPS @ {}x{})",
                report.EstimatedFrameMs,
                report.BudgetMs,
                report.TargetFps,
                report.ResolutionWidth,
                report.ResolutionHeight));
        }
    }

    if (Label* disclaimer = m_Disclaimer.Get())
    {
        const float blendWeight = report.LiveGpuBlendWeight > 0.0f
            ? Math::Clamp01(report.LiveGpuBlendWeight)
            : 0.50f;
        const int livePct = static_cast<int>(std::lround(blendWeight * 100.0f));
        const int staticPct = 100 - livePct;

        if (report.Scope == BudgetScope::GameView)
        {
            if (report.UsedGameViewGpuTimings)
            {
                const std::string camLabel =
                    report.GameCameraName.empty() ? std::string("Active Camera") : report.GameCameraName;
                disclaimer->SetText(std::format(
                    "Blended {}/{} (live/static) from Game View camera '{}' ({:.2f} ms live Game View GPU).",
                    livePct,
                    staticPct,
                    camLabel,
                    report.HostLiveGpuMs));
            }
            else if (report.UsedGameCamera)
            {
                disclaimer->SetText(std::format(
                    "Game View estimate filtered to camera '{}' (open Game View tab for live GPU pass timings).",
                    report.GameCameraName));
            }
            else
            {
                disclaimer->SetText("Game View scope: no active ECS Camera; using whole-scene estimate.");
            }
        }
        else if (report.UsedLiveGpuTimings)
        {
            disclaimer->SetText(std::format(
                "Blended {}/{} (live/static) from whole-scene complexity estimates and scaled live GPU pass timings ({:.2f} ms host).",
                livePct,
                staticPct,
                report.HostLiveGpuMs));
        }
        else
        {
            disclaimer->SetText("Estimate based on whole-scene complexity and live engine metrics.");
        }
    }

    if (ProgressBar* bar = m_LikelihoodBar.Get())
    {
        bar->SetValueWithoutNotify(report.LikelihoodPercent);
        ApplySeverityBarClass(*bar, report.OverallSeverity);
    }

    if (Label* likelihoodLabel = m_LikelihoodValue.Get())
    {
        likelihoodLabel->SetText(std::format("{:.0f}% likely", report.LikelihoodPercent));
    }

    if (Toggle* previewToggle = m_PreviewToggle.Get())
        previewToggle->SetValueWithoutNotify(state.GetPreviewDeviceLook());

    const std::optional<Settings::DeviceTier> tier = DeviceTierForTargetPlatform(report.Platform);
    const std::optional<Settings::DeviceTierProfile> tierProfile = state.GetActiveDeviceTierProfile();
    if (tier.has_value() && tierProfile.has_value())
    {
        const Settings::DeviceTierProfile& p = *tierProfile;
        if (Label* tierSummary = m_DeviceTierSummary.Get())
        {
            tierSummary->SetText(std::format("Tier: {}  ·  Target: {:.0f} FPS",
                                             DeviceTierDisplayName(*tier),
                                             p.TargetFps));
        }
        if (Label* rtSummary = m_DeviceRtSummary.Get())
        {
            const char* reflText = p.RayTracing.ReflectionsAllowed
                ? ReflectionModeLabel(p.RayTracing.ReflectionMode)
                : "Off";
            rtSummary->SetText(std::format(
                "RT: {} (Shadows: {}, AO: {}, Refl: {}, PT: {})",
                p.RayTracing.Enabled ? "On" : "Off",
                p.RayTracing.ShadowsAllowed ? "On" : "Off",
                p.RayTracing.AmbientOcclusionAllowed ? "On" : "Off",
                reflText,
                p.RayTracing.PathTracingAllowed ? "On" : "Off"));
        }
        if (Label* fogOceanSummary = m_DeviceFogOceanSummary.Get())
        {
            if (p.VolumetricFog.Enabled)
            {
                fogOceanSummary->SetText(std::format(
                    "Fog: {}px / {}z ({})  ·  Ocean: {}",
                    p.VolumetricFog.XyCellSizePixels,
                    p.VolumetricFog.ZSliceCount,
                    FroxelLightingLabel(p.VolumetricFog.FroxelLighting),
                    OceanQualityLabel(p.Ocean.Quality)));
            }
            else
            {
                fogOceanSummary->SetText(std::format(
                    "Fog: Off  ·  Ocean: {}",
                    OceanQualityLabel(p.Ocean.Quality)));
            }
        }
        if (Label* grassAssetSummary = m_DeviceGrassAssetSummary.Get())
        {
            grassAssetSummary->SetText(std::format(
                "Grass: {:.0f}% density / {:.0f}% dist  ·  Textures: {}px ({})",
                p.Grass.DensityScale * 100.0f,
                p.Grass.DistanceScale * 100.0f,
                p.AssetQuality.MaxTextureSize,
                Settings::TextureCompressionFamilyToToken(p.AssetQuality.CompressionFamily)));
        }
        if (Label* postRainSummary = m_DevicePostRainSummary.Get())
        {
            postRainSummary->SetText(std::format(
                "Rain: {} ({:.0f}%)  ·  Clouds: {}  ·  SSR: {}  ·  DoF: {}  ·  MB: {}  ·  SSS: {}",
                p.Rain.Enabled ? "On" : "Off",
                p.Rain.IntensityScale * 100.0f,
                p.PostProcess.VolumetricCloudsAllowed ? "On" : "Off",
                p.PostProcess.SsrAllowed ? "On" : "Off",
                p.PostProcess.DofAllowed ? "On" : "Off",
                p.PostProcess.MotionBlurAllowed ? "On" : "Off",
                p.PostProcess.SubsurfaceAllowed ? "On" : "Off"));
        }
        const ShaderWarmupStatus warmup = state.GetShaderWarmupStatus();
        if (Label* shaderWarning = m_DeviceShaderWarning.Get())
        {
            SetElementVisible(shaderWarning, warmup.Compiling);
            if (warmup.Compiling)
            {
                shaderWarning->SetText(std::format(
                    "Warning: shaders/materials still compiling for {} ({}/{} done, {} remaining). Visual artifacts may appear until complete.",
                    DeviceTierDisplayName(*tier),
                    warmup.Completed,
                    warmup.Total,
                    warmup.Remaining));
            }
        }
    }

    RebuildCostDrivers(report, sample);

    if (m_LastPromptPlatform != report.Platform)
    {
        m_LastPromptPlatform = report.Platform;
        m_UserEditedPrompt = false;
    }
    m_LastGeneratedPrompt = BuildPerformanceFixPrompt(report, sample);
    if (!m_UserEditedPrompt)
    {
        if (TextArea* promptText = m_PromptText.Get())
            promptText->SetValueWithoutNotify(m_LastGeneratedPrompt);
    }
}

void PerformanceBudgetPanel::RebuildCostDrivers(const PerformanceBudgetReport& report,
                                                const PerformanceBudgetSample& sample)
{
    ScrollView* scroll = m_Scroll.Get();
    if (!scroll)
        return;

    const std::string signature = ComputeContentSignature(report, sample);
    if (signature == m_LastContentSignature && m_ScrollContent.Get())
        return;
    m_LastContentSignature = signature;

    if (!m_ScrollContent.Get())
    {
        auto content = std::make_unique<UIElement>();
        content->AddClass("perf-budget-scroll-content");
        content->RegisterEventHandler(kEventMouseLeave, [this](UIEvent&) {
            ClearHoveredEntity();
        });
        m_ScrollContent = MakeWeakRef(content.get());
        scroll->AddContent(std::move(content));
    }

    UIElement& content = *m_ScrollContent.Get();
    content.RemoveAllChildren();

    if (!report.UnsupportedFeatures.empty())
    {
        const PlatformProfile* profile = FindPlatformProfile(report.Platform);
        const std::string_view platformName = profile ? profile->DisplayName : std::string_view("Target");
        content.AddChild(
            UI::Element<Label>()
                .Class("perf-budget-section-title")
                .Set(&Label::SetText, std::format("Unavailable on {}", platformName))
                .Build());

        for (const UnsupportedFeatureWarning& warning : report.UnsupportedFeatures)
        {
            auto card = ControlLayoutLoader::Load(
                "UI/controls/PerformanceBudget/PerformanceBudgetWarningCard.uxml", {});
            if (!card)
                continue;

            if (auto* nameLabel = dynamic_cast<Label*>(card->FindById("PerfBudgetWarningName"_sid)))
                nameLabel->SetText(warning.FeatureName);
            if (auto* reasonLabel = dynamic_cast<Label*>(card->FindById("PerfBudgetWarningReason"_sid)))
                reasonLabel->SetText(warning.Reason);
            if (auto* hintLabel = dynamic_cast<Label*>(card->FindById("PerfBudgetWarningHint"_sid)))
                hintLabel->SetText(std::format("How to fix: {}", warning.FixHint));

            const bool canFix = warning.FixKind != UnsupportedFeatureFixKind::None &&
                (warning.FixKind == UnsupportedFeatureFixKind::ClampProjectMsaa || warning.Entity.IsValid());
            if (auto* fixBtn = dynamic_cast<Button*>(card->FindById("PerfBudgetWarningFixBtn"_sid)))
            {
                SetElementVisible(fixBtn, canFix);
                if (canFix)
                {
                    fixBtn->SetTooltip("Apply supported fallback on the active scene or project settings");
                    fixBtn->RegisterEventHandler(kEventMouseDown, [](UIEvent& e) { e.Stop(); });
                    fixBtn->SetOnClick([this, warning](UIEvent& e) {
                        e.Stop();
                        std::string feedback;
                        PerformanceBudgetState::Get().ApplyUnsupportedFeatureFix(warning, feedback);
                        if (!feedback.empty())
                            ShowFeedback(feedback);
                    });
                }
            }

            if (warning.Entity.IsValid())
            {
                card->AddClass("perf-budget-clickable-row");
                card->SetTooltip("Click to select offending entity in Hierarchy (hover previews in Scene View)");
                const ECS::EntityHandle entity = warning.Entity;
                card->RegisterEventHandler(kEventMouseDown, [entity](UIEvent&) {
                    PerformanceBudgetState::Get().SelectEntity(entity);
                });
                card->RegisterEventHandler(kEventMouseEnter, [this, entity](UIEvent&) {
                    SetHoveredEntity(entity);
                });
                card->RegisterEventHandler(kEventMouseLeave, [this, entity](UIEvent&) {
                    if (m_HoveredEntity == entity)
                        ClearHoveredEntity();
                });
            }

            content.AddChild(std::move(card));
        }
    }

    content.AddChild(
        UI::Element<Label>()
            .Class("perf-budget-section-title")
            .Set(&Label::SetText, std::string("Biggest Cost Drivers"))
            .Build());

    for (const CostCategoryBreakdown& category : report.Categories)
    {
        auto bar = UI::Element<ProgressBar>()
            .Class("perf-budget-driver-bar")
            .Set(&ProgressBar::SetMax, 100.0f)
            .Set(&ProgressBar::SetValueWithoutNotify, std::clamp(category.ShareOfBudgetPercent, 0.0f, 100.0f))
            .Build();
        if (bar)
            ApplySeverityBarClass(*bar, category.Severity);

        auto card = UI::Element<UIElement>()
            .Class("perf-budget-driver-card")
            .Children(
                UI::Element<UIElement>()
                    .Class("perf-budget-driver-header")
                    .Children(
                        UI::Element<Label>()
                            .Class("perf-budget-driver-name")
                            .Set(&Label::SetText, category.Name),
                        UI::Element<Label>()
                            .Class("perf-budget-driver-cost")
                            .Set(&Label::SetText, std::format("{:.2f} ms ({:.0f}%)",
                                                              category.EstimatedMs,
                                                              category.ShareOfBudgetPercent))),
                std::move(bar),
                UI::Element<Label>()
                    .Class("perf-budget-driver-metrics")
                    .Set(&Label::SetText, category.MetricsSummary),
                UI::Element<Label>()
                    .Class("perf-budget-driver-tip")
                    .Set(&Label::SetText, std::format("How to reduce: {}", category.ReductionTip)))
            .Build();
        if (card)
            content.AddChild(std::move(card));
    }

    if (!sample.TopHeavyMeshes.empty())
    {
        content.AddChild(
            UI::Element<Label>()
                .Class("perf-budget-section-title")
                .Set(&Label::SetText, std::string("Heaviest Meshes"))
                .Build());

        for (const HeavyMeshEntry& mesh : sample.TopHeavyMeshes)
        {
            const std::string statsText = std::format("{} tris · {}",
                                                      mesh.Triangles,
                                                      mesh.HasLod ? "LODs" : "No LOD");
            auto row = UI::Element<UIElement>()
                .Class("perf-budget-heavy-row")
                .Children(
                    UI::Element<Label>()
                        .Class("perf-budget-heavy-name")
                        .Set(&Label::SetText, mesh.Name),
                    UI::Element<Label>()
                        .Class("perf-budget-heavy-stats")
                        .Set(&Label::SetText, statsText))
                .Build();
            if (row)
            {
                if (mesh.Entity.IsValid())
                {
                    row->AddClass("perf-budget-clickable-row");
                    row->SetTooltip("Click to select mesh entity in Hierarchy (hover previews in Scene View)");
                    const ECS::EntityHandle entity = mesh.Entity;
                    row->RegisterEventHandler(kEventMouseDown, [entity](UIEvent&) {
                        PerformanceBudgetState::Get().SelectEntity(entity);
                    });
                    row->RegisterEventHandler(kEventMouseEnter, [this, entity](UIEvent&) {
                        SetHoveredEntity(entity);
                    });
                    row->RegisterEventHandler(kEventMouseLeave, [this, entity](UIEvent&) {
                        if (m_HoveredEntity == entity)
                            ClearHoveredEntity();
                    });
                }
                content.AddChild(std::move(row));
            }
        }
    }

    if (m_HoveredEntity.IsValid())
    {
        bool stillPresent = false;
        for (const UnsupportedFeatureWarning& warning : report.UnsupportedFeatures)
        {
            if (warning.Entity == m_HoveredEntity)
            {
                stillPresent = true;
                break;
            }
        }
        if (!stillPresent)
        {
            for (const HeavyMeshEntry& mesh : sample.TopHeavyMeshes)
            {
                if (mesh.Entity == m_HoveredEntity)
                {
                    stillPresent = true;
                    break;
                }
            }
        }
        if (!stillPresent)
            ClearHoveredEntity();
    }
}

std::string PerformanceBudgetPanel::CurrentPromptText() const
{
    if (TextArea* promptText = m_PromptText.Get(); promptText && !promptText->GetValue().empty())
        return promptText->GetValue();
    PerformanceBudgetState& state = PerformanceBudgetState::Get();
    return BuildPerformanceFixPrompt(state.GetReport(), state.GetSample());
}

void PerformanceBudgetPanel::WriteClipboard(const std::string& text) const
{
    if (m_ClipboardWriter)
    {
        m_ClipboardWriter(text);
        return;
    }
    Platform::SetClipboardText(text.c_str());
}

void PerformanceBudgetPanel::OnCopyPromptClicked()
{
    const PerformanceBudgetReport& report = PerformanceBudgetState::Get().GetReport();
    if (report.Platform == TargetPlatform::None)
        return;

    WriteClipboard(CurrentPromptText());
    ShowFeedback("AI fix prompt copied to clipboard.");
}

void PerformanceBudgetPanel::OnAskAiClicked()
{
    const PerformanceBudgetReport& report = PerformanceBudgetState::Get().GetReport();
    if (report.Platform == TargetPlatform::None)
        return;

    const std::string prompt = CurrentPromptText();
    if (EditorAssistantBridge::Get().OpenWithPrompt(prompt))
    {
        ShowFeedback("Sent performance breakdown and fix request to AI Assistant.");
        return;
    }

    WriteClipboard(prompt);
    ShowFeedback("AI Assistant package is not active — optimization prompt copied to clipboard.");
}

void PerformanceBudgetPanel::OnCancelClicked()
{
    ClearHoveredEntity();
    EditorPanelRegistry::Get().ClosePanel(kPerformanceBudgetPanelId);
}

void PerformanceBudgetPanel::SetHoveredEntity(ECS::EntityHandle entity)
{
    if (m_HoveredEntity == entity)
        return;
    m_HoveredEntity = entity;
    PerformanceBudgetState::Get().HoverEntity(entity);
}

void PerformanceBudgetPanel::ClearHoveredEntity()
{
    if (m_HoveredEntity.IsValid())
        SetHoveredEntity({});
}

void PerformanceBudgetPanel::ShowFeedback(const std::string& message)
{
    Label* feedback = m_ActionFeedback.Get();
    if (!feedback)
        return;
    feedback->SetText(message);
    SetElementVisible(feedback, !message.empty());
}

void PerformanceBudgetPanel::Register()
{
    EditorPanelDescriptor descriptor;
    descriptor.PanelId = kPerformanceBudgetPanelId;
    descriptor.Title = "Performance Budget";
    descriptor.TabIconClass = "dock-performance-budget-icon";
    descriptor.DefaultDockAnchorPanelId = EditorPanelIds::Inspector;
    descriptor.Factory = []() -> std::unique_ptr<UIElement> {
        return std::make_unique<PerformanceBudgetPanel>();
    };
    EditorPanelRegistry::Get().RegisterPanel(std::move(descriptor));
}

void PerformanceBudgetPanel::SetElementVisible(UIElement* element, bool visible)
{
    if (!element)
        return;
    if (visible)
        element->RemoveClass(kHiddenClass);
    else
        element->AddClass(kHiddenClass);
}

void PerformanceBudgetPanel::ApplySeverityBarClass(ProgressBar& bar, BudgetSeverity severity)
{
    bar.RemoveClass(kBarGoodClass);
    bar.RemoveClass(kBarTightClass);
    bar.RemoveClass(kBarOverClass);
    switch (severity)
    {
    case BudgetSeverity::Good:
        bar.AddClass(kBarGoodClass);
        break;
    case BudgetSeverity::Tight:
        bar.AddClass(kBarTightClass);
        break;
    case BudgetSeverity::OverBudget:
        bar.AddClass(kBarOverClass);
        break;
    }
}

} // namespace GameEngine::Editor
