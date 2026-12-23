#include "Engine/Rendering/ViewExposureScale.h"

#include "Engine/Rendering/ExposureReadbackFeature.h"
#include "Engine/Rendering/RenderServices.h"
#include "Rendering/Camera/CameraTypes.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Engine::Renderer
{

namespace
{
constexpr float32 kMinExposureScale = 1.0e-6f;
constexpr float32 kMaxExposureScale = 1.0e4f;
constexpr float32 kMaxPreExposureLog2 = 64.0f;
} // namespace

float32 QuantisePreExposureScale(float32 scale)
{
    if (!std::isfinite(scale) || scale <= 0.0f)
        return 1.0f;
    const float32 exponent = std::clamp(std::floor(std::log2(scale) + 0.5f),
                                        -kMaxPreExposureLog2, kMaxPreExposureLog2);
    return std::ldexp(1.0f, static_cast<int>(exponent));
}

float32 ResolveViewExposureScale(RenderServices& renderServices, const Rendering::ViewDesc& view)
{
    const PostProcessSettings& settings = renderServices.GetEffectivePostProcessSettings(view.id, view.worldId);
    float32 exposureScale = settings.Exposure;
    if (settings.IsAutoExposureActive())
    {
        auto& readback = renderServices.EnsureFeature<ExposureReadbackFeature>(renderServices.Views());
        readback.SetReadbackEnabled(view.id, true);
        float32 adapted = 0.0f;
        if (readback.TryResolveAdaptedExposure(view.id, adapted))
            exposureScale = adapted;
    }
    return std::clamp(exposureScale, kMinExposureScale, kMaxExposureScale);
}

float32 ResolveViewPreExposureScale(RenderServices& renderServices, const Rendering::ViewDesc& view,
                                    bool targetPreExposed)
{
    if (!targetPreExposed)
        return 1.0f;
    return QuantisePreExposureScale(ResolveViewExposureScale(renderServices, view));
}

float32 ResolveDisplayReferredScale(RenderServices& renderServices, const Rendering::ViewDesc& view,
                                    bool targetPreExposed)
{
    const float32 exposureScale = ResolveViewExposureScale(renderServices, view);
    const float32 preExposureScale = targetPreExposed ? QuantisePreExposureScale(exposureScale) : 1.0f;
    return preExposureScale / exposureScale;
}

} // namespace GameEngine::Engine::Renderer
