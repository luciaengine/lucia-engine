#include "Rendering/PostProcess/CavityConfig.h"

#include <algorithm>

namespace GameEngine::Rendering
{

CavityUniformBlock CavitySettings::PackUniforms(float32 viewportHeightPx) const
{
    // Scale pixel radius linearly from a 1080p reference so lines keep consistent visual weight at 720p and 4K.
    const float32 resScale = std::clamp(viewportHeightPx / 1080.0f, 0.5f, 4.0f);
    CavityUniformBlock u{};
    u.Mode = static_cast<uint32>(Mode);
    u.ScreenRidge = std::clamp(ScreenRidge, 0.0f, 2.0f);
    u.ScreenValley = std::clamp(ScreenValley, 0.0f, 2.0f);
    u.ScreenRadiusPx = std::clamp(ScreenRadiusPx * resScale, 0.5f, 8.0f);
    u.WorldRidge = std::clamp(WorldRidge, 0.0f, 2.0f);
    u.WorldValley = std::clamp(WorldValley, 0.0f, 2.0f);
    u.WorldRadiusMeters = std::max(0.01f, WorldRadiusMeters);
    u.ClearFar = ReverseZ::kClearFar;
    return u;
}

CavityUniformBlock PackCavityUniforms(const CavitySettings& settings, float32 viewportHeightPx)
{
    return settings.PackUniforms(viewportHeightPx);
}

} // namespace GameEngine::Rendering
