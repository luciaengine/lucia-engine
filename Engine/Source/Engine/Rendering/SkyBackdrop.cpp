#include "Engine/Rendering/SkyBackdrop.h"

#include "Components/Rendering/SkyEnvironment.h"
#include "Rendering/Sky/SkySettings.h"

namespace GameEngine::Engine::Renderer
{

static bool IsGradientSky(const Rendering::SkySettings& settings)
{
    return settings.skyMode == static_cast<uint32_t>(Components::SkyMode::Gradient);
}

SkyBackdropKind ClassifySkyBackdrop(const Rendering::SkySettings& settings)
{
    if (settings.backdropTexture.IsValid())
        return SkyBackdropKind::Hdri;
    if (settings.backdropColor)
        return SkyBackdropKind::Color;
    if (IsGradientSky(settings))
        return SkyBackdropKind::Gradient;
    return SkyBackdropKind::Atmosphere;
}

SkyLightingKind ClassifySkyLighting(const Rendering::SkySettings& settings)
{
    if (settings.environmentTexture.IsValid())
        return SkyLightingKind::Hdri;
    if (IsGradientSky(settings))
        return SkyLightingKind::Gradient;
    return SkyLightingKind::Atmosphere;
}

} // namespace GameEngine::Engine::Renderer
