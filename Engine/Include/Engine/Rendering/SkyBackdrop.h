#pragma once

namespace GameEngine::Rendering
{
struct SkySettings;
} // namespace GameEngine::Rendering

namespace GameEngine::Engine::Renderer
{

/// What the sky pass draws behind the scene for a frame's sky settings.
enum class SkyBackdropKind
{
    /// The physical atmosphere: the sky-view LUT plus the ground and night composite.
    Atmosphere,
    /// An equirectangular image sampled by view direction; the LUT work is unused.
    Hdri,
    /// The stylized three-colour gradient; the LUT work is unused.
    Gradient,
    /// One scene-linear color in every direction, drawn through the gradient branch; the LUT work is unused.
    Color,
};

/// What the image-based-lighting capture bakes for a frame's sky settings.
enum class SkyLightingKind
{
    /// The physical atmosphere, through the sky-view LUT.
    Atmosphere,
    /// The equirectangular environment texture.
    Hdri,
    /// The stylized three-colour gradient.
    Gradient,
};

/// Reads only the backdrop fields and the sky mode. A backdrop texture wins over a backdrop color, and both win
/// over the gradient and the atmosphere.
SkyBackdropKind ClassifySkyBackdrop(const Rendering::SkySettings& settings);

/// Reads only the environment texture and the sky mode. An environment texture wins over a gradient sky.
SkyLightingKind ClassifySkyLighting(const Rendering::SkySettings& settings);

/// The blur, 0 to 1, that the sky draws its image backdrop with. The prefiltered environment cube holds only the
/// environment texture, so a backdrop blurs only when it is that texture and the environment intensity is above 0.
/// 0: the sky draws the image sharp.
float SkyBackdropBlur(const Rendering::SkySettings& settings);

} // namespace GameEngine::Engine::Renderer
