#pragma once

#include "Engine/Rendering/RuntimeVirtualTexture/RuntimeVirtualTextureGpuCache.h"
#include "Engine/Rendering/RuntimeVirtualTexture/RuntimeVirtualTextureTypes.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Handle.h"
#include "Rendering/Core/Pipeline/PipelineIdentifiers.h"

#include <array>

namespace GameEngine::Rendering
{
class CommandList;
} // namespace GameEngine::Rendering

namespace GameEngine::Engine::Renderer
{

struct RuntimeVirtualTextureProjectionInputs
{
    std::array<Rendering::TextureHandle, kRuntimeVirtualTextureMaxLayers> Layers{};
    Rendering::TextureHandle WeightMap{};
    std::array<RuntimeVirtualTextureLayerConfig, kRuntimeVirtualTextureMaxLayers> LayerConfigs{};
};

/// Runs `runtime_virtual_texture_project.comp`: composites the weighted material layers into one
/// physical cache layer for a page. The caller records barriers around the cache texture and marks
/// the page projected only after the submission retires.
class RuntimeVirtualTextureProjector
{
  public:
    bool Initialize(Rendering::IDevice& device);
    void Release(Rendering::IDevice* device);
    bool IsInitialized() const { return m_Initialized; }

    bool RecordProjection(Rendering::IDevice& device, Rendering::CommandList& cmd,
                          const RuntimeVirtualTextureGpuCache& cache,
                          const RuntimeVirtualTexturePageRequest& request,
                          const RuntimeVirtualTextureProjectionInputs& inputs) const;

  private:
    bool m_Initialized = false;
    Rendering::ComputePipelineId m_PipelineId{};
    Rendering::PipelineHandle m_Pipeline{};
    Rendering::SamplerHandle m_RepeatSampler{};
    Rendering::SamplerHandle m_ClampSampler{};
    Rendering::DescriptorSetLayoutDesc m_Layout{};
};

} // namespace GameEngine::Engine::Renderer
