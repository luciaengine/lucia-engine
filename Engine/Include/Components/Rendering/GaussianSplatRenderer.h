#pragma once

#include "Types/Types.h"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <string_view>

namespace GameEngine::Components
{

enum class GaussianSplatSourceMode : uint32
{
    Asset = 0u,
    Procedural = 1u,
};

/// Renders a 3D Gaussian Splatting cloud (.ply/.sog asset or GPU-generated procedural cloud)
/// with optional per-frame GPU Shader Modifiers through the active GaussianSplatting render pass.
struct GaussianSplatRenderer
{
    GaussianSplatSourceMode SourceMode = GaussianSplatSourceMode::Asset;
    char AssetPath[256]{};
    char ProceduralGeneratorShader[256]{};
    char ModifierShader[256]{};
    uint32 ProceduralSplatCount = 0u;
    uint32 ProceduralSeed = 1337u;
    bool Visible = true;
    float32 OpacityScale = 1.0f;
    float32 NearZ = 0.1f;
    uint32 MaxShDegree = 3u;
    float32 WindStrength = 1.0f;
    float32 AnimationSpeed = 1.0f;
    float32 AtmosphericFogStrength = 1.0f;
    float32 SunRimStrength = 1.0f;
    float32 ModifierParam0 = 1.0f;
    float32 ModifierParam1 = 1.0f;
    float32 ModifierParam2 = 0.0f;
    float32 ModifierParam3 = 0.0f;

    inline void SetAssetPath(std::string_view path) noexcept
    {
        const std::size_t n = std::min(path.size(), sizeof(AssetPath) - 1u);
        if (n > 0u)
            std::memcpy(AssetPath, path.data(), n);
        AssetPath[n] = '\0';
    }

    inline void SetProceduralGeneratorShader(std::string_view path) noexcept
    {
        const std::size_t n = std::min(path.size(), sizeof(ProceduralGeneratorShader) - 1u);
        if (n > 0u)
            std::memcpy(ProceduralGeneratorShader, path.data(), n);
        ProceduralGeneratorShader[n] = '\0';
    }

    inline void SetModifierShader(std::string_view path) noexcept
    {
        const std::size_t n = std::min(path.size(), sizeof(ModifierShader) - 1u);
        if (n > 0u)
            std::memcpy(ModifierShader, path.data(), n);
        ModifierShader[n] = '\0';
    }
};

} // namespace GameEngine::Components
