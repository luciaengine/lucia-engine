#include "Engine/Rendering/PathTracingRtPipeline.h"

#include "Platform/Environment.h"
#include "Rendering/Common/Utils.h"
#include "Rendering/Core/CommandList.h"
#include "Types/StringUtils.h"

#include <cstring>
#include <string_view>
#include <vector>

namespace GameEngine::Engine::Renderer
{

namespace
{

bool LoadStageSpirv(const char* path,
                    Rendering::RayTracingShaderStage stage,
                    Rendering::RayTracingShaderStageDesc& outStage,
                    std::string* outError)
{
    std::vector<uint8_t> bytes = Rendering::Utils::TryLoadShaderFile(path);
    if (bytes.size() < 4u || (bytes.size() % 4u) != 0u)
    {
        Rendering::SetRayTracingError(outError, std::string("Missing or invalid ray-tracing shader SPIR-V: ") + path);
        return false;
    }
    uint32_t magic = 0u;
    std::memcpy(&magic, bytes.data(), sizeof(uint32_t));
    if (magic != 0x07230203u)
    {
        Rendering::SetRayTracingError(outError, std::string("Invalid SPIR-V magic header in: ") + path);
        return false;
    }
    outStage.Stage = stage;
    outStage.SpirvBytecode = std::move(bytes);
    outStage.EntryPoint = "main";
    return true;
}

} // namespace

PathTracingRtPipelineMode ResolvePathTracingRtPipelinePolicy(
    const Rendering::RayTracingPipelineCapabilities& caps,
    const char* envOverride)
{
    if (!caps.SupportsRayTracingPipeline)
    {
        return PathTracingRtPipelineMode::Disabled;
    }

    if (envOverride != nullptr && envOverride[0] != '\0')
    {
        const std::string_view value(envOverride);
        if (Platform::IsEnvironmentSwitchOffValue(value))
        {
            return PathTracingRtPipelineMode::Disabled;
        }
        if (EqualsIgnoreCase(value, "1") ||
            EqualsIgnoreCase(value, "true") ||
            EqualsIgnoreCase(value, "on"))
        {
            return caps.SupportsShaderExecutionReordering
                       ? PathTracingRtPipelineMode::RtPipelineSer
                       : PathTracingRtPipelineMode::RtPipeline;
        }
    }

    return caps.SupportsShaderExecutionReordering
               ? PathTracingRtPipelineMode::RtPipelineSer
               : PathTracingRtPipelineMode::Disabled;
}

bool PathTracingRtPipeline::Initialize(Rendering::IDevice& device,
                                       const Rendering::DescriptorSetLayoutDesc& set0Layout,
                                       const Rendering::DescriptorSetLayoutDesc* bindlessSet1Layout,
                                       PathTracingRtPipelineMode mode,
                                       std::string* outError)
{
    Shutdown(&device);

    if (mode == PathTracingRtPipelineMode::Disabled)
    {
        Rendering::SetRayTracingError(outError, "PathTracingRtPipeline mode is disabled");
        return false;
    }

    const Rendering::RayTracingPipelineCapabilities caps = device.GetRayTracingPipelineCapabilities();
    if (!caps.SupportsRayTracingPipeline)
    {
        Rendering::SetRayTracingError(outError, "Device does not support hardware ray-tracing pipelines");
        return false;
    }
    if (mode == PathTracingRtPipelineMode::RtPipelineSer && !caps.SupportsShaderExecutionReordering)
    {
        mode = PathTracingRtPipelineMode::RtPipeline;
    }

    const char* rayGenPath = (mode == PathTracingRtPipelineMode::RtPipelineSer)
                                 ? "Shaders/path_trace_rt_ser.rgen.spv"
                                 : "Shaders/path_trace_rt.rgen.spv";

    Rendering::RayTracingPipelineDesc desc{};
    desc.Stages.resize(5u);
    if (!LoadStageSpirv(rayGenPath, Rendering::RayTracingShaderStage::RayGen, desc.Stages[0], outError) ||
        !LoadStageSpirv("Shaders/path_trace_rt.rmiss.spv",
                        Rendering::RayTracingShaderStage::Miss, desc.Stages[1], outError) ||
        !LoadStageSpirv("Shaders/path_trace_rt_shadow.rmiss.spv",
                        Rendering::RayTracingShaderStage::Miss, desc.Stages[2], outError) ||
        !LoadStageSpirv("Shaders/path_trace_rt.rchit.spv",
                        Rendering::RayTracingShaderStage::ClosestHit, desc.Stages[3], outError) ||
        !LoadStageSpirv("Shaders/path_trace_rt.rahit.spv",
                        Rendering::RayTracingShaderStage::AnyHit, desc.Stages[4], outError))
    {
        return false;
    }

    Rendering::RayTracingShaderGroupDesc rayGenGroup{};
    rayGenGroup.Type = Rendering::RayTracingShaderGroupType::General;
    rayGenGroup.GeneralShader = 0u;

    Rendering::RayTracingShaderGroupDesc missGroup{};
    missGroup.Type = Rendering::RayTracingShaderGroupType::General;
    missGroup.GeneralShader = 1u;

    Rendering::RayTracingShaderGroupDesc shadowMissGroup{};
    shadowMissGroup.Type = Rendering::RayTracingShaderGroupType::General;
    shadowMissGroup.GeneralShader = 2u;

    Rendering::RayTracingShaderGroupDesc hitGroup{};
    hitGroup.Type = Rendering::RayTracingShaderGroupType::TrianglesHitGroup;
    hitGroup.ClosestHitShader = 3u;
    hitGroup.AnyHitShader = 4u;

    desc.Groups = {rayGenGroup, missGroup, shadowMissGroup, hitGroup};
    const uint32_t rtStages = Rendering::kShaderStageRayGen | Rendering::kShaderStageAnyHit |
                              Rendering::kShaderStageClosestHit | Rendering::kShaderStageMiss;
    Rendering::DescriptorSetLayoutDesc rtSet0Layout = set0Layout;
    for (Rendering::DescriptorBinding& binding : rtSet0Layout.bindings)
    {
        binding.shaderStages = rtStages;
    }
    rtSet0Layout.debugName = "PathTracing.RtPipeline.Set0";
    desc.DescriptorSetLayouts.push_back(rtSet0Layout);
    if (bindlessSet1Layout != nullptr)
    {
        Rendering::DescriptorSetLayoutDesc rtSet1Layout = *bindlessSet1Layout;
        for (Rendering::DescriptorBinding& binding : rtSet1Layout.bindings)
        {
            binding.shaderStages |= rtStages;
        }
        desc.DescriptorSetLayouts.push_back(std::move(rtSet1Layout));
    }
    // All bounces execute iteratively in raygen so recursion depth stays minimal.
    desc.MaxRayRecursionDepth = 1u;
    desc.DebugName = (mode == PathTracingRtPipelineMode::RtPipelineSer)
                         ? "PathTracing.RtPipeline.SER"
                         : "PathTracing.RtPipeline";

    std::unique_ptr<Rendering::IRayTracingPipeline> pipeline = device.CreateRayTracingPipeline(desc);
    if (!pipeline || !pipeline->IsValid())
    {
        Rendering::SetRayTracingError(outError, "CreateRayTracingPipeline failed for path tracer");
        return false;
    }

    Rendering::ShaderBindingTableCounts counts{};
    counts.RayGenCount = 1u;
    counts.MissCount = 2u;
    counts.HitGroupCount = 1u;
    Rendering::ShaderBindingTableLayout layout{};
    if (!Rendering::ComputeShaderBindingTableLayout(caps, counts, layout, outError))
    {
        return false;
    }

    std::vector<uint8_t> sbtBytes(static_cast<size_t>(layout.TotalSizeBytes));
    const uint32_t rayGenIdx[] = {0u};
    const uint32_t missIdx[] = {1u, 2u};
    const uint32_t hitIdx[] = {3u};
    if (!Rendering::WriteShaderBindingTable(*pipeline, layout, rayGenIdx, missIdx, hitIdx, {}, sbtBytes, outError))
    {
        return false;
    }

    Rendering::BufferDesc sbtDesc{};
    sbtDesc.size = layout.TotalSizeBytes;
    sbtDesc.usage = static_cast<uint32_t>(Rendering::BufferUsage::ShaderBindingTable |
                                          Rendering::BufferUsage::ShaderDeviceAddress |
                                          Rendering::BufferUsage::TransferDst);
    sbtDesc.memoryUsage = Rendering::BufferMemoryUsage::Upload;
    sbtDesc.debugName = "PathTracing.RtPipeline.SBT";
    const Rendering::BufferHandle sbtBuffer = device.CreateBuffer(sbtDesc);
    if (!sbtBuffer.IsValid())
    {
        Rendering::SetRayTracingError(outError, "Failed to allocate path-tracer shader binding table buffer");
        return false;
    }

    void* mapped = device.MapBuffer(sbtBuffer);
    if (mapped == nullptr)
    {
        device.DestroyBuffer(sbtBuffer);
        Rendering::SetRayTracingError(outError, "Failed to map path-tracer shader binding table buffer");
        return false;
    }
    std::memcpy(mapped, sbtBytes.data(), sbtBytes.size());
    device.UnmapBuffer(sbtBuffer);

    m_Pipeline = std::move(pipeline);
    m_SbtBuffer = sbtBuffer;
    m_SbtLayout = layout;
    m_Set0Layout = std::move(rtSet0Layout);
    m_Mode = mode;
    return true;
}

void PathTracingRtPipeline::Shutdown(Rendering::IDevice* device)
{
    if (device != nullptr && m_SbtBuffer.IsValid())
    {
        device->DestroyBuffer(m_SbtBuffer);
    }
    m_SbtBuffer = {};
    m_Pipeline.reset();
    m_SbtLayout = {};
    m_Set0Layout = {};
    m_Mode = PathTracingRtPipelineMode::Disabled;
}

void PathTracingRtPipeline::RecordTrace(Rendering::CommandList& cmdList,
                                        Rendering::DescriptorSetHandle set0,
                                        Rendering::DescriptorSetHandle bindlessSet1,
                                        uint32_t width,
                                        uint32_t height) const
{
    if (!IsValid() || width == 0u || height == 0u || !set0.IsValid())
    {
        return;
    }
    cmdList.BindRayTracingPipeline(m_Pipeline.get());
    cmdList.BindRayTracingDescriptorSet(0u, set0);
    if (bindlessSet1.IsValid())
    {
        cmdList.BindRayTracingDescriptorSet(1u, bindlessSet1);
    }

    Rendering::DispatchRaysDesc rays{};
    rays.RayGen = {m_SbtBuffer, m_SbtLayout.RayGen.Offset, m_SbtLayout.RayGen.Stride, m_SbtLayout.RayGen.Size};
    rays.Miss = {m_SbtBuffer, m_SbtLayout.Miss.Offset, m_SbtLayout.Miss.Stride, m_SbtLayout.Miss.Size};
    rays.HitGroup = {m_SbtBuffer, m_SbtLayout.HitGroup.Offset, m_SbtLayout.HitGroup.Stride, m_SbtLayout.HitGroup.Size};
    rays.Width = width;
    rays.Height = height;
    rays.Depth = 1u;
    cmdList.TraceRays(rays);
}

} // namespace GameEngine::Engine::Renderer
