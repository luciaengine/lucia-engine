#include "Engine/Rendering/VirtualMaterial/VirtualMaterialProjectSettings.h"

#include "Engine/Build/GameConfig.h"
#include "Engine/Rendering/RenderServices.h"
#include "Rendering/Core/Device.h"
#include "Types/StringUtils.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <string>

#include <nlohmann/json.hpp>

namespace GameEngine::Rendering
{
namespace
{

constexpr const char* kVirtualMaterialsKey = "virtualMaterials";
constexpr const char* kPoolBudgetMbKey = "poolBudgetMB";
constexpr const char* kEncodingKey = "encoding";
constexpr const char* kSharePoolPerWorldKey = "sharePoolPerWorld";
constexpr const char* kMipBiasKey = "mipBias";
constexpr const char* kMipFadeDurationKey = "mipFadeDurationSeconds";
constexpr const char* kDebugModeKey = "debugMode";

float ClampMipBias(float value)
{
    if (!std::isfinite(value))
        return 0.0f;
    return std::clamp(value, VirtualMaterialProjectSettings::kMinMipBias,
                      VirtualMaterialProjectSettings::kMaxMipBias);
}

float ClampMipFadeDuration(float value)
{
    if (!std::isfinite(value))
        return VirtualMaterialProjectSettings::kDefaultMipFadeDurationSeconds;
    return std::clamp(value, VirtualMaterialProjectSettings::kMinMipFadeDurationSeconds,
                      VirtualMaterialProjectSettings::kMaxMipFadeDurationSeconds);
}

} // namespace

const char* VirtualMaterialDebugModeToToken(Engine::Renderer::VirtualMaterialDebugMode mode)
{
    using Engine::Renderer::VirtualMaterialDebugMode;
    switch (mode)
    {
        case VirtualMaterialDebugMode::MipHeatmap: return "mip_heatmap";
        case VirtualMaterialDebugMode::PageBorders: return "page_borders";
        case VirtualMaterialDebugMode::FallbackTint: return "fallback_tint";
        case VirtualMaterialDebugMode::PhysicalLayerHash: return "physical_layer";
        case VirtualMaterialDebugMode::None:
        default: return "none";
    }
}

bool TryParseVirtualMaterialDebugMode(std::string_view token,
                                      Engine::Renderer::VirtualMaterialDebugMode& outMode)
{
    using Engine::Renderer::VirtualMaterialDebugMode;
    const std::string lower = ToLowerAscii(std::string(token));
    if (lower.empty() || lower == "none" || lower == "off" || lower == "0")
    {
        outMode = VirtualMaterialDebugMode::None;
        return true;
    }
    if (lower == "mip" || lower == "mip_heatmap" || lower == "heatmap" || lower == "1")
    {
        outMode = VirtualMaterialDebugMode::MipHeatmap;
        return true;
    }
    if (lower == "border" || lower == "borders" || lower == "page_borders" || lower == "2")
    {
        outMode = VirtualMaterialDebugMode::PageBorders;
        return true;
    }
    if (lower == "fallback" || lower == "fallback_tint" || lower == "3")
    {
        outMode = VirtualMaterialDebugMode::FallbackTint;
        return true;
    }
    if (lower == "layer" || lower == "physical" || lower == "physical_layer" || lower == "4")
    {
        outMode = VirtualMaterialDebugMode::PhysicalLayerHash;
        return true;
    }
    return false;
}

const char* VirtualMaterialEncodingToToken(PageStreaming::VirtualMaterialEncoding encoding)
{
    switch (encoding)
    {
        case PageStreaming::VirtualMaterialEncoding::Bc7Bc5: return "bc7bc5";
        case PageStreaming::VirtualMaterialEncoding::Rgba8:
        default: return "rgba8";
    }
}

bool TryParseVirtualMaterialEncoding(std::string_view token,
                                     PageStreaming::VirtualMaterialEncoding& outEncoding)
{
    const std::string lower = ToLowerAscii(std::string(token));
    if (lower == "bc7bc5" || lower == "bc7")
    {
        outEncoding = PageStreaming::VirtualMaterialEncoding::Bc7Bc5;
        return true;
    }
    if (lower == "rgba8")
    {
        outEncoding = PageStreaming::VirtualMaterialEncoding::Rgba8;
        return true;
    }
    return false;
}

VirtualMaterialProjectSettings VirtualMaterialProjectSettings::ReadFrom(
    const nlohmann::json& rendering)
{
    VirtualMaterialProjectSettings out{};
    if (!rendering.is_object())
        return out;

    const auto it = rendering.find(kVirtualMaterialsKey);
    if (it == rendering.end() || !it->is_object())
        return out;

    const nlohmann::json& vm = *it;
    if (const auto budgetIt = vm.find(kPoolBudgetMbKey);
        budgetIt != vm.end() && budgetIt->is_number())
    {
        const double raw = budgetIt->get<double>();
        if (std::isfinite(raw))
        {
            const uint32_t mb = static_cast<uint32_t>(
                std::clamp(raw, static_cast<double>(kMinPoolBudgetMB),
                           static_cast<double>(kMaxPoolBudgetMB)));
            out.PoolBudgetMB = mb;
        }
    }

    if (const auto encIt = vm.find(kEncodingKey); encIt != vm.end() && encIt->is_string())
    {
        PageStreaming::VirtualMaterialEncoding parsed = out.Encoding;
        if (TryParseVirtualMaterialEncoding(encIt->get_ref<const std::string&>(), parsed))
            out.Encoding = parsed;
    }

    if (const auto shareIt = vm.find(kSharePoolPerWorldKey);
        shareIt != vm.end() && shareIt->is_boolean())
    {
        out.SharePoolPerWorld = shareIt->get<bool>();
    }

    if (const auto biasIt = vm.find(kMipBiasKey); biasIt != vm.end() && biasIt->is_number())
        out.MipBias = ClampMipBias(biasIt->get<float>());

    if (const auto fadeIt = vm.find(kMipFadeDurationKey);
        fadeIt != vm.end() && fadeIt->is_number())
    {
        out.MipFadeDurationSeconds = ClampMipFadeDuration(fadeIt->get<float>());
    }

    if (const auto modeIt = vm.find(kDebugModeKey); modeIt != vm.end() && modeIt->is_string())
    {
        Engine::Renderer::VirtualMaterialDebugMode parsed = out.DebugMode;
        if (TryParseVirtualMaterialDebugMode(modeIt->get_ref<const std::string&>(), parsed))
            out.DebugMode = parsed;
    }

    return out;
}

VirtualMaterialProjectSettings VirtualMaterialProjectSettings::Load(
    const std::filesystem::path& projectRoot)
{
    if (projectRoot.empty())
        return {};
    std::ifstream input(ProjectSettingsFilePath(projectRoot));
    if (!input.is_open())
        return {};
    const nlohmann::json doc = nlohmann::json::parse(input, nullptr, false);
    if (!doc.is_object())
        return {};
    const auto rendering = doc.find("rendering");
    if (rendering == doc.end())
        return {};
    return ReadFrom(*rendering);
}

void VirtualMaterialProjectSettings::WriteTo(nlohmann::json& rendering) const
{
    if (!rendering.is_object())
        rendering = nlohmann::json::object();

    const uint32_t clampedBudget = std::clamp(PoolBudgetMB, kMinPoolBudgetMB, kMaxPoolBudgetMB);
    const float clampedBias = ClampMipBias(MipBias);
    const float clampedFade = ClampMipFadeDuration(MipFadeDurationSeconds);

    nlohmann::json vm = nlohmann::json::object();
    vm[kPoolBudgetMbKey] = clampedBudget;
    vm[kEncodingKey] = VirtualMaterialEncodingToToken(Encoding);
    vm[kSharePoolPerWorldKey] = SharePoolPerWorld;
    vm[kMipBiasKey] = clampedBias;
    vm[kMipFadeDurationKey] = clampedFade;
    vm[kDebugModeKey] = VirtualMaterialDebugModeToToken(DebugMode);
    rendering[kVirtualMaterialsKey] = std::move(vm);
}

PageStreaming::VirtualMaterialPoolBudget VirtualMaterialProjectSettings::ToPoolBudget(
    uint32_t framesInFlight) const
{
    const uint32_t clampedMb = std::clamp(PoolBudgetMB, kMinPoolBudgetMB, kMaxPoolBudgetMB);
    PageStreaming::VirtualMaterialPoolBudget budget{};
    budget.Encoding = Encoding;
    budget.MaterialTextureBudgetBytes = static_cast<uint64_t>(clampedMb) * 1024ull * 1024ull;
    budget.ProfileLayerCap =
        Encoding == PageStreaming::VirtualMaterialEncoding::Bc7Bc5 ? 1024u : 256u;
    budget.MinUsableLayers = 2u;
    budget.FramesInFlight = std::max(1u, framesInFlight);
    budget.MaxReadsPerFrame = 32u;
    budget.MaxUploadsPerFrame = 16u;
    budget.MaxTableUpdatesPerFrame = 32u;
    return budget;
}

void VirtualMaterialProjectSettings::ApplyTo(Engine::Renderer::RenderServices& renderServices,
                                           const std::filesystem::path& assetRoot) const
{
    auto& feature = renderServices.EnsureFeature<Engine::Renderer::VirtualMaterialRenderFeature>();
    const IDevice* device = renderServices.GetDevice();
    const uint32_t framesInFlight = device ? std::max(1u, device->GetFramesInFlight()) : 3u;
    PageStreaming::VirtualMaterialPoolBudget budget = ToPoolBudget(framesInFlight);
    if (device)
    {
        const uint32_t maxLayers =
            std::max<uint32_t>(12u, device->GetCapabilities().maxTextureArrayLayers);
        const uint32_t tailReserve =
            maxLayers <= 64u ? std::max<uint32_t>(4u, maxLayers / 4u) : 64u;
        budget.DeviceMaxArrayLayers = std::max<uint32_t>(8u, maxLayers - tailReserve);
    }
    feature.ApplyProjectConfiguration(budget, SharePoolPerWorld, DebugMode, ClampMipBias(MipBias),
                                      assetRoot, ClampMipFadeDuration(MipFadeDurationSeconds));
}

} // namespace GameEngine::Rendering
