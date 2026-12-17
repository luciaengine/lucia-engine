#pragma once

#include "Engine/Rendering/VirtualMaterial/VirtualMaterialRenderFeature.h"
#include "PageStreaming/VirtualMaterial/VirtualMaterialResidency.h"
#include "PageStreaming/VirtualMaterial/VirtualMaterialTypes.h"

#include <cstdint>
#include <filesystem>
#include <string_view>

#include <nlohmann/json_fwd.hpp>

namespace GameEngine::Engine::Renderer
{
class RenderServices;
}

namespace GameEngine::Rendering
{

const char* VirtualMaterialDebugModeToToken(Engine::Renderer::VirtualMaterialDebugMode mode);
bool TryParseVirtualMaterialDebugMode(std::string_view token,
                                      Engine::Renderer::VirtualMaterialDebugMode& outMode);

const char* VirtualMaterialEncodingToToken(PageStreaming::VirtualMaterialEncoding encoding);
bool TryParseVirtualMaterialEncoding(std::string_view token,
                                     PageStreaming::VirtualMaterialEncoding& outEncoding);

/// Project-wide virtual material streaming pool, encoding, mip-bias, and visualization settings.
/// Serialized under `"rendering": { "virtualMaterials": { ... } }` in `.Editor/ProjectSettings.json`
/// and copied into shipped `game.config`.
struct VirtualMaterialProjectSettings
{
    static constexpr uint32_t kMinPoolBudgetMB = 8u;
    static constexpr uint32_t kMaxPoolBudgetMB = 1024u;
    static constexpr uint32_t kDefaultPoolBudgetMB = 64u;
    static constexpr float kMinMipBias = -4.0f;
    static constexpr float kMaxMipBias = 4.0f;
    static constexpr float kMinMipFadeDurationSeconds = 0.0f;
    static constexpr float kMaxMipFadeDurationSeconds = 1.0f;
    static constexpr float kDefaultMipFadeDurationSeconds = 0.15f;

    uint32_t PoolBudgetMB = kDefaultPoolBudgetMB;
    PageStreaming::VirtualMaterialEncoding Encoding = PageStreaming::VirtualMaterialEncoding::Bc7Bc5;
    bool SharePoolPerWorld = true;
    float MipBias = 0.0f;
    float MipFadeDurationSeconds = kDefaultMipFadeDurationSeconds;
    Engine::Renderer::VirtualMaterialDebugMode DebugMode =
        Engine::Renderer::VirtualMaterialDebugMode::None;

    bool operator==(const VirtualMaterialProjectSettings&) const = default;

    static VirtualMaterialProjectSettings ReadFrom(const nlohmann::json& rendering);
    static VirtualMaterialProjectSettings Load(const std::filesystem::path& projectRoot);
    void WriteTo(nlohmann::json& rendering) const;

    PageStreaming::VirtualMaterialPoolBudget ToPoolBudget(uint32_t framesInFlight = 3u) const;
    void ApplyTo(Engine::Renderer::RenderServices& renderServices,
                 const std::filesystem::path& assetRoot = {}) const;
};

} // namespace GameEngine::Rendering
