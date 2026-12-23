#pragma once

#include "Types/Types.h"

namespace GameEngine::Rendering
{
struct ViewDesc;
} // namespace GameEngine::Rendering

namespace GameEngine::Engine::Renderer
{

class RenderServices;

/**
 * @brief The linear exposure scale the tonemap will apply to `view`.
 *
 * Reads the same effective post-process settings the AutoExposure and Tonemap
 * nodes consume. When auto exposure meters the view it turns the view's
 * exposure readback on and returns last frame's adapted scale; until the first
 * readback lands, the settings' base exposure. Clamped to [1e-6, 1e4] so a
 * degenerate metered scale cannot produce inf or NaN colours.
 */
float32 ResolveViewExposureScale(RenderServices& renderServices, const Rendering::ViewDesc& view);

/**
 * @brief Nearest power of two to `scale`, matching pre_exposure_snapshot.comp's
 * QuantisePreExposure so CPU-side pre-exposure matches frame 0 with zero lag.
 */
float32 QuantisePreExposureScale(float32 scale);

/**
 * @brief The pre-exposure scale P stored in the view's target (`1` when not pre-exposed).
 */
float32 ResolveViewPreExposureScale(RenderServices& renderServices, const Rendering::ViewDesc& view,
                                    bool targetPreExposed);

/**
 * @brief Scale factor for display-referred art written into the scene colour target:
 * returns `P / E` when the target is pre-exposed (or `1 / E` otherwise), so after the
 * tonemap multiplies by `E / P` the art keeps its authored brightness.
 */
float32 ResolveDisplayReferredScale(RenderServices& renderServices, const Rendering::ViewDesc& view,
                                    bool targetPreExposed);

} // namespace GameEngine::Engine::Renderer
