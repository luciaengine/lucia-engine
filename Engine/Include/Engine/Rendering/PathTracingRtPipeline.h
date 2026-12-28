#pragma once

#include "Rendering/Core/Device.h"
#include "Rendering/RayTracing/RayTracingPipeline.h"

#include <cstdint>
#include <memory>
#include <string>

namespace GameEngine::Rendering
{
class CommandList;
} // namespace GameEngine::Rendering

namespace GameEngine::Engine::Renderer
{

/// Execution mode for the path tracer's primary/bounce ray-tracing pass.
enum class PathTracingRtPipelineMode : uint8_t
{
    Disabled = 0, // Use compute ray-query path (wavefront or monolithic).
    RtPipeline,   // VK_KHR_ray_tracing_pipeline (traceRayEXT + SBT).
    RtPipelineSer // VK_KHR_ray_tracing_pipeline + VK_NV_ray_tracing_invocation_reorder (SER).
};

/// Resolves whether dedicated hardware ray-tracing pipeline / SER should be used
/// for @p caps given an optional environment override (@c GE_PT_USE_RT_PIPELINE).
/// Accepts null/empty/"auto", "0"/"false"/"off", or "1"/"true"/"on" (case-insensitive).
/// Auto enables RtPipelineSer only when both SupportsRayTracingPipeline and
/// SupportsShaderExecutionReordering are true; devices without SER remain on the
/// compute wavefront ray-query path unless explicitly forced with "1".
PathTracingRtPipelineMode ResolvePathTracingRtPipelinePolicy(
    const Rendering::RayTracingPipelineCapabilities& caps,
    const char* envOverride);

/// Owns the compiled VK_KHR_ray_tracing_pipeline object and shader binding table
/// (SBT) backing the dedicated ray-tracing pipeline / SER path tracer.
class PathTracingRtPipeline
{
  public:
    PathTracingRtPipeline() = default;
    ~PathTracingRtPipeline() = default;

    PathTracingRtPipeline(const PathTracingRtPipeline&) = delete;
    PathTracingRtPipeline& operator=(const PathTracingRtPipeline&) = delete;

    bool Initialize(Rendering::IDevice& device,
                    const Rendering::DescriptorSetLayoutDesc& set0Layout,
                    const Rendering::DescriptorSetLayoutDesc* bindlessSet1Layout,
                    PathTracingRtPipelineMode mode,
                    std::string* outError = nullptr);

    void Shutdown(Rendering::IDevice* device);

    bool IsValid() const { return m_Pipeline != nullptr && m_Pipeline->IsValid() && m_SbtBuffer.IsValid(); }
    PathTracingRtPipelineMode GetMode() const { return m_Mode; }
    bool UsesSer() const { return m_Mode == PathTracingRtPipelineMode::RtPipelineSer; }
    const Rendering::DescriptorSetLayoutDesc& GetSet0Layout() const { return m_Set0Layout; }

    void RecordTrace(Rendering::CommandList& cmdList,
                     Rendering::DescriptorSetHandle set0,
                     Rendering::DescriptorSetHandle bindlessSet1,
                     uint32_t width,
                     uint32_t height) const;

  private:
    std::unique_ptr<Rendering::IRayTracingPipeline> m_Pipeline;
    Rendering::BufferHandle m_SbtBuffer{};
    Rendering::ShaderBindingTableLayout m_SbtLayout{};
    Rendering::DescriptorSetLayoutDesc m_Set0Layout{};
    PathTracingRtPipelineMode m_Mode = PathTracingRtPipelineMode::Disabled;
};

} // namespace GameEngine::Engine::Renderer
