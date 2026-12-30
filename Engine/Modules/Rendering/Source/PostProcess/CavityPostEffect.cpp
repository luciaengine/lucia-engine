#include "Rendering/PostProcess/CavityConfig.h"

#include <algorithm>

namespace GameEngine::Rendering
{

CavityUniformBlock PackCavityUniforms(const CavitySettings& settings, float32 viewportHeightPx)
{
    // Scale pixel radius linearly from a 1080p reference so lines keep consistent visual weight at 720p and 4K.
    const float32 resScale = std::clamp(viewportHeightPx / 1080.0f, 0.5f, 4.0f);
    CavityUniformBlock u{};
    u.Mode = static_cast<uint32>(settings.Mode);
    u.ScreenRidge = std::clamp(settings.ScreenRidge, 0.0f, 2.0f);
    u.ScreenValley = std::clamp(settings.ScreenValley, 0.0f, 2.0f);
    u.ScreenRadiusPx = std::clamp(settings.ScreenRadiusPx * resScale, 0.5f, 8.0f);
    u.WorldRidge = std::clamp(settings.WorldRidge, 0.0f, 2.0f);
    u.WorldValley = std::clamp(settings.WorldValley, 0.0f, 2.0f);
    u.WorldRadiusMeters = std::max(0.01f, settings.WorldRadiusMeters);
    u.ClearFar = ReverseZ::kClearFar;
    return u;
}

} // namespace GameEngine::Rendering
