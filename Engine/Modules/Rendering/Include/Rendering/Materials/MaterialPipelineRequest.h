#pragma once

#include "Rendering/Core/Device.h"

namespace GameEngine::Rendering
{
// Material draws already defer and retry while a concrete pipeline is pending.
// Other passes may require their pipeline immediately on the same frame.
#if defined(__EMSCRIPTEN__)
PipelineBuildState RequestMaterialPipeline(IDevice& device, GraphicsPipelineId id, const PipelineFormatKey& format);
#else
inline PipelineBuildState RequestMaterialPipeline(IDevice& device, GraphicsPipelineId id, const PipelineFormatKey& format)
{
    return device.RequestGraphicsPipeline(id, format);
}
#endif
} // namespace GameEngine::Rendering
