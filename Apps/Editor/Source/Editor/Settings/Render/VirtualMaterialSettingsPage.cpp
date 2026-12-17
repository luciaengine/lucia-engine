#include "Assets/AssetManager.h"
#include "Core/Engine.h"
#include "Editor/Settings/EditorSettingsRegistry.h"
#include "Editor/Settings/Render/RenderProjectSettings.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/VirtualMaterial/VirtualMaterialProjectSettings.h"
#include "Engine/Rendering/VirtualMaterial/VirtualMaterialRenderFeature.h"
#include "Logger/Logger.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace GameEngine::Editor
{
namespace
{
using Option = SettingsFieldDescriptor::DropdownField::Option;
using Engine::Renderer::VirtualMaterialDebugMode;
using Engine::Renderer::VirtualMaterialRenderFeature;
using PageStreaming::VirtualMaterialEncoding;

constexpr float kPoolBudgetStepMB = 8.0f;
constexpr float kMipBiasStep = 0.25f;
constexpr float kMipBiasTolerance = 1e-4f;
constexpr float kMipFadeStep = 0.05f;
constexpr float kMipFadeTolerance = 1e-4f;

struct PageState
{
    std::function<void()> ApplyToAllWindows;
};

Rendering::VirtualMaterialProjectSettings Load()
{
    return LoadProjectVirtualMaterialSettings(EngineCore::GetInstance().GetWorkspaceRoot());
}

void ApplyLiveToRenderServices(const Rendering::VirtualMaterialProjectSettings& settings)
{
    if (auto* rs = EngineCore::GetInstance().GetRenderServices())
        settings.ApplyTo(*rs, EngineCore::GetInstance().GetAssetManager().GetAssetRoot());
}

template <typename Fn>
bool SaveAndApply(PageState& state, const char* what, Fn&& mutate)
{
    Rendering::VirtualMaterialProjectSettings settings = Load();
    mutate(settings);
    if (!SaveProjectVirtualMaterialSettings(EngineCore::GetInstance().GetWorkspaceRoot(), settings))
    {
        Logger::Log::Warning("VirtualMaterialSettings: failed to save '{}'", what);
        return false;
    }
    if (state.ApplyToAllWindows)
        state.ApplyToAllWindows();
    else
        ApplyLiveToRenderServices(settings);
    return true;
}

void PreviewPoolBudget(float mb)
{
    auto* rs = EngineCore::GetInstance().GetRenderServices();
    if (!rs)
        return;

    Rendering::VirtualMaterialProjectSettings preview = Load();
    const uint32_t clamped = static_cast<uint32_t>(
        std::clamp(std::lround(mb),
                   static_cast<long>(Rendering::VirtualMaterialProjectSettings::kMinPoolBudgetMB),
                   static_cast<long>(Rendering::VirtualMaterialProjectSettings::kMaxPoolBudgetMB)));
    preview.PoolBudgetMB = clamped;
    preview.ApplyTo(*rs, EngineCore::GetInstance().GetAssetManager().GetAssetRoot());
}

void SetPoolBudget(PageState& state, float mb)
{
    const uint32_t clamped = static_cast<uint32_t>(
        std::clamp(std::lround(mb),
                   static_cast<long>(Rendering::VirtualMaterialProjectSettings::kMinPoolBudgetMB),
                   static_cast<long>(Rendering::VirtualMaterialProjectSettings::kMaxPoolBudgetMB)));
    if (Load().PoolBudgetMB == clamped)
        return;
    SaveAndApply(state, "pool budget",
                 [clamped](Rendering::VirtualMaterialProjectSettings& s) { s.PoolBudgetMB = clamped; });
}

void SetEncoding(PageState& state, const std::string& token)
{
    VirtualMaterialEncoding encoding = VirtualMaterialEncoding::Bc7Bc5;
    if (!Rendering::TryParseVirtualMaterialEncoding(token, encoding))
        return;
    if (Load().Encoding == encoding)
        return;
    SaveAndApply(state, "encoding",
                 [encoding](Rendering::VirtualMaterialProjectSettings& s) { s.Encoding = encoding; });
}

void SetSharePoolPerWorld(PageState& state, bool value)
{
    if (Load().SharePoolPerWorld == value)
        return;
    SaveAndApply(state, "share pool per world",
                 [value](Rendering::VirtualMaterialProjectSettings& s) { s.SharePoolPerWorld = value; });
}

void PreviewMipBias(float bias)
{
    if (auto* rs = EngineCore::GetInstance().GetRenderServices())
    {
        if (auto* vm = rs->GetFeature<VirtualMaterialRenderFeature>())
            vm->SetDefaultMipBias(bias);
    }
}

void SetMipBias(PageState& state, float bias)
{
    const float clamped = std::clamp(bias,
                                     Rendering::VirtualMaterialProjectSettings::kMinMipBias,
                                     Rendering::VirtualMaterialProjectSettings::kMaxMipBias);
    if (std::abs(Load().MipBias - clamped) < kMipBiasTolerance)
        return;
    SaveAndApply(state, "mip bias",
                 [clamped](Rendering::VirtualMaterialProjectSettings& s) { s.MipBias = clamped; });
}

void PreviewMipFadeDuration(float durationSeconds)
{
    if (auto* rs = EngineCore::GetInstance().GetRenderServices())
    {
        if (auto* vm = rs->GetFeature<VirtualMaterialRenderFeature>())
            vm->SetDefaultMipFadeDurationSeconds(durationSeconds);
    }
}

void SetMipFadeDuration(PageState& state, float durationSeconds)
{
    const float clamped = std::clamp(
        durationSeconds, Rendering::VirtualMaterialProjectSettings::kMinMipFadeDurationSeconds,
        Rendering::VirtualMaterialProjectSettings::kMaxMipFadeDurationSeconds);
    if (std::abs(Load().MipFadeDurationSeconds - clamped) < kMipFadeTolerance)
        return;
    SaveAndApply(state, "mip fade duration",
                 [clamped](Rendering::VirtualMaterialProjectSettings& s)
                 { s.MipFadeDurationSeconds = clamped; });
}

void SetDebugMode(PageState& state, const std::string& token)
{
    VirtualMaterialDebugMode mode = VirtualMaterialDebugMode::None;
    if (!Rendering::TryParseVirtualMaterialDebugMode(token, mode))
        return;
    if (Load().DebugMode == mode)
        return;
    SaveAndApply(state, "debug mode",
                 [mode](Rendering::VirtualMaterialProjectSettings& s) { s.DebugMode = mode; });
}

void PreparePage(SettingsCategoryDescriptor& page)
{
    for (SettingsFieldDescriptor& field : page.Fields)
    {
        if (auto* dropdown = std::get_if<SettingsFieldDescriptor::DropdownField>(&field.Control))
            dropdown->DefaultValue = dropdown->Get();
        else if (auto* slider = std::get_if<SettingsFieldDescriptor::SliderField>(&field.Control))
            slider->DefaultValue = slider->Get();
    }
}

} // namespace

void RegisterVirtualMaterialSettingsCategory(std::function<void()> onProjectRenderSettingsChanged)
{
    auto state = std::make_shared<PageState>();
    state->ApplyToAllWindows = std::move(onProjectRenderSettingsChanged);

    SettingsCategoryDescriptor page;
    page.CategoryId = "virtualMaterials";
    page.Title = "Virtual Materials";
    page.Group = SettingsCategoryGroup::ProjectSettings;
    page.TreeRowClass = "virtual-materials-row";
    page.SearchKeywords =
        "virtual material vmat texture streaming pool vram budget bc7 bc5 rgba8 mip bias debug heatmap borders";
    page.PrepareFields = [](SettingsCategoryDescriptor& p) { PreparePage(p); };

    SettingsFieldDescriptor budgetRow = MakeSettingsFieldRow(
        "Physical Pool Budget (MB)",
        "virtual material vmat pool budget vram megabytes physical cache pages",
        "Total VRAM budget in megabytes reserved for the streaming virtual material page pool "
        "(fine mip pages plus resident tail pages). Lower budgets save GPU memory; higher budgets "
        "reduce page eviction thrashing in dense scenes.");
    budgetRow.SectionHeader = "Pool & Streaming";
    SettingsFieldDescriptor::SliderField budgetSlider;
    budgetSlider.MinValue = static_cast<float>(Rendering::VirtualMaterialProjectSettings::kMinPoolBudgetMB);
    budgetSlider.MaxValue = static_cast<float>(Rendering::VirtualMaterialProjectSettings::kMaxPoolBudgetMB);
    budgetSlider.Step = kPoolBudgetStepMB;
    budgetSlider.Get = []() { return static_cast<float>(Load().PoolBudgetMB); };
    budgetSlider.Set = [state](float value) { SetPoolBudget(*state, value); };
    budgetSlider.Preview = PreviewPoolBudget;
    budgetRow.Control = std::move(budgetSlider);
    page.Fields.push_back(std::move(budgetRow));

    SettingsFieldDescriptor encodingRow = MakeSettingsFieldRow(
        "Bundle Page Encoding",
        "virtual material vmat encoding bc7 bc5 rgba8 compressed uncompressed",
        "Pixel format used when cooking .vmat bundles for the editor and packaged builds. "
        "BC7 / BC5 cuts physical pool VRAM usage by ~4x; RGBA8 keeps uncompressed quality when "
        "block compression is not desired.");
    SettingsFieldDescriptor::DropdownField encodingDropdown;
    encodingDropdown.OptionsProvider = []()
    {
        return std::vector<Option>{
            Option{"bc7bc5", "BC7 / BC5 (Compressed)"},
            Option{"rgba8", "RGBA8 (Uncompressed)"},
        };
    };
    encodingDropdown.Get = []() { return std::string(Rendering::VirtualMaterialEncodingToToken(Load().Encoding)); };
    encodingDropdown.Set = [state](const std::string& token) { SetEncoding(*state, token); };
    encodingRow.Control = std::move(encodingDropdown);
    page.Fields.push_back(std::move(encodingRow));

    SettingsFieldDescriptor sharePoolRow = MakeSettingsFieldRow(
        "Share Pool Across World Views",
        "virtual material vmat share pool world views scene game vram",
        "When enabled, views in the same World share one physical page pool instead of allocating "
        "separate page tables and caches per viewport.");
    SettingsFieldDescriptor::ToggleField sharePoolToggle;
    sharePoolToggle.DefaultValue = Rendering::VirtualMaterialProjectSettings{}.SharePoolPerWorld;
    sharePoolToggle.Get = []() { return Load().SharePoolPerWorld; };
    sharePoolToggle.Set = [state](bool value) { SetSharePoolPerWorld(*state, value); };
    sharePoolRow.Control = std::move(sharePoolToggle);
    page.Fields.push_back(std::move(sharePoolRow));

    SettingsFieldDescriptor mipBiasRow = MakeSettingsFieldRow(
        "Global Mip Bias",
        "virtual material vmat mip bias sharpness detail lod",
        "Global LOD offset applied to virtual material lookups across all surface shaders. "
        "Negative values sharpen by requesting finer mips sooner; positive values bias toward coarser mips.");
    mipBiasRow.SectionHeader = "Diagnostics & Sampling";
    SettingsFieldDescriptor::SliderField mipBiasSlider;
    mipBiasSlider.MinValue = Rendering::VirtualMaterialProjectSettings::kMinMipBias;
    mipBiasSlider.MaxValue = Rendering::VirtualMaterialProjectSettings::kMaxMipBias;
    mipBiasSlider.Step = kMipBiasStep;
    mipBiasSlider.Get = []() { return Load().MipBias; };
    mipBiasSlider.Set = [state](float value) { SetMipBias(*state, value); };
    mipBiasSlider.Preview = PreviewMipBias;
    mipBiasRow.Control = std::move(mipBiasSlider);
    page.Fields.push_back(std::move(mipBiasRow));

    SettingsFieldDescriptor mipFadeRow = MakeSettingsFieldRow(
        "Mip Arrival Crossfade (s)",
        "virtual material vmat mip fade crossfade arrival blend smooth transition",
        "Duration in seconds to crossfade newly streamed fine mip pages over their coarse parent "
        "pages. Set to 0 for instant snapping.");
    SettingsFieldDescriptor::SliderField mipFadeSlider;
    mipFadeSlider.MinValue =
        Rendering::VirtualMaterialProjectSettings::kMinMipFadeDurationSeconds;
    mipFadeSlider.MaxValue =
        Rendering::VirtualMaterialProjectSettings::kMaxMipFadeDurationSeconds;
    mipFadeSlider.Step = kMipFadeStep;
    mipFadeSlider.Get = []() { return Load().MipFadeDurationSeconds; };
    mipFadeSlider.Set = [state](float value) { SetMipFadeDuration(*state, value); };
    mipFadeSlider.Preview = PreviewMipFadeDuration;
    mipFadeRow.Control = std::move(mipFadeSlider);
    page.Fields.push_back(std::move(mipFadeRow));

    SettingsFieldDescriptor debugModeRow = MakeSettingsFieldRow(
        "Debug Visualization",
        "virtual material vmat debug overlay mip heatmap page borders fallback tint physical layer hash",
        "Live shader visualization mode for virtual material page lookups in all active views.");
    SettingsFieldDescriptor::DropdownField debugDropdown;
    debugDropdown.OptionsProvider = []()
    {
        return std::vector<Option>{
            Option{"none", "None"},
            Option{"mip_heatmap", "Mip Heatmap"},
            Option{"page_borders", "Page Borders"},
            Option{"fallback_tint", "Fallback Tint"},
            Option{"physical_layer", "Physical Layer Hash"},
        };
    };
    debugDropdown.Get = []() { return std::string(Rendering::VirtualMaterialDebugModeToToken(Load().DebugMode)); };
    debugDropdown.Set = [state](const std::string& token) { SetDebugMode(*state, token); };
    debugModeRow.Control = std::move(debugDropdown);
    page.Fields.push_back(std::move(debugModeRow));

    EditorSettingsRegistry::Get().RegisterCategory(std::move(page));
}

} // namespace GameEngine::Editor
