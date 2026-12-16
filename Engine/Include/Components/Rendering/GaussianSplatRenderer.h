#pragma once

#include "Types/Types.h"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <string_view>

namespace GameEngine::Components
{

/// Renders a 3D Gaussian Splatting cloud (.ply or .sog) through the active GaussianSplatting render pass.
struct GaussianSplatRenderer
{
    char AssetPath[256]{};
    bool Visible = true;
    float32 OpacityScale = 1.0f;
    float32 NearZ = 0.1f;
    uint32 MaxShDegree = 3u;

    inline void SetAssetPath(std::string_view path) noexcept
    {
        const std::size_t n = std::min(path.size(), sizeof(AssetPath) - 1u);
        if (n > 0u)
            std::memcpy(AssetPath, path.data(), n);
        AssetPath[n] = '\0';
    }
};

} // namespace GameEngine::Components
