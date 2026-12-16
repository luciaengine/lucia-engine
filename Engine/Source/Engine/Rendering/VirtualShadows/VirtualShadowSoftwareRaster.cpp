#include "Engine/Rendering/VirtualShadows/VirtualShadowSoftwareRaster.h"

#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Pipeline/PipelineDescTranslator.h"
#include "Rendering/Core/ReverseZ.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>

namespace GameEngine::Engine::Renderer
{
using namespace ::GameEngine::Rendering;

namespace
{
bool BindSlice(IDevice& device, DescriptorSetHandle set, uint32 binding, const VsmSwBufferSlice& slice)
{
    if (!slice.buffer.IsValid())
        return false;
    const uint64 range = slice.size > 0u ? slice.size : 0u;
    device.UpdateStorageBufferBinding(set, binding, slice.buffer, slice.offset, range);
    return true;
}

PipelineFormatKey MergeFormatKey()
{
    PipelineFormatKey key{};
    key.DepthFormat = TextureFormat::D32_FLOAT;
    key.RasterizationSamples = 1u;
    return key;
}
} // namespace

bool ClassifyMeshletForVsmSoftwareRaster(const float projectedDiameterTexels, const bool opaque, const bool alphaTested,
                                         const bool deformed, const float maxDiameterTexels)
{
    if (!opaque || alphaTested || deformed)
        return false;
    if (!std::isfinite(projectedDiameterTexels) || !std::isfinite(maxDiameterTexels))
        return false;
    if (projectedDiameterTexels <= 0.0f || maxDiameterTexels <= 0.0f)
        return false;
    return projectedDiameterTexels <= maxDiameterTexels;
}

VsmSwPageViewGPU MakeVsmSwPageView(const Mathematics::Matrix4x4& viewProjRel, const uint32 physicalTile,
                                   const uint32 pageSlot, const bool depthClamp, const float constantBias,
                                   const float slopeBias, const float maxSpanTexels)
{
    VsmSwPageViewGPU view{};
    view.viewProjRel = viewProjRel;
    view.tileAndFlags[0] = physicalTile;
    view.tileAndFlags[1] = pageSlot;
    view.tileAndFlags[2] = depthClamp ? 1u : 0u;
    view.tileAndFlags[3] = 0u;
    view.depthBias = Mathematics::Vector4(constantBias, slopeBias, std::max(maxSpanTexels, 1.0f), 0.0f);
    return view;
}

VirtualShadowSoftwareRasterizer::~VirtualShadowSoftwareRasterizer()
{
    Shutdown();
}

void VirtualShadowSoftwareRasterizer::Shutdown()
{
    m_RasterPipeId = {};
    m_MergePipeId = {};
    m_Device = nullptr;
    m_Initialized = false;
}

void VirtualShadowSoftwareRasterizer::RequestPipelinesAhead() const
{
    if (!m_Initialized || !m_Device)
        return;
    m_Device->RequestComputePipeline(m_RasterPipeId);
    m_Device->RequestGraphicsPipeline(m_MergePipeId, MergeFormatKey());
}

bool VirtualShadowSoftwareRasterizer::Initialize(IDevice& device)
{
    Shutdown();
    m_Device = &device;

    constexpr uint32 kCompute = kShaderStageCompute;
    m_RasterLayout = {};
    m_RasterLayout.bindings = {
        {0u, DescriptorType::StorageBuffer, 1u, kCompute},
        {1u, DescriptorType::StorageBuffer, 1u, kCompute},
        {2u, DescriptorType::StorageBuffer, 1u, kCompute},
        {3u, DescriptorType::StorageBuffer, 1u, kCompute},
        {4u, DescriptorType::StorageBuffer, 1u, kCompute},
        {5u, DescriptorType::StorageBuffer, 1u, kCompute},
        {6u, DescriptorType::StorageBuffer, 1u, kCompute},
        {7u, DescriptorType::StorageBuffer, 1u, kCompute},
    };
    for (uint32 i = 0u; i <= 6u; ++i)
        m_RasterLayout.bindings[i].storageReadOnly = true;
    m_RasterLayout.debugName = "VirtualShadow.SwRaster.Set0";

    m_MergeLayout = {};
    m_MergeLayout.bindings = {
        {0u, DescriptorType::StorageBuffer, 1u, kShaderStageFragment},
    };
    m_MergeLayout.bindings[0].storageReadOnly = true;
    m_MergeLayout.debugName = "VirtualShadow.SwMerge.Set0";

    std::string err;
    ShaderPackage rasterPkg{};
    if (!LoadShaderPkg("Shaders/virtual_shadow_sw_raster.shaderpkg", device.PreferredShaderSource(), rasterPkg, &err))
    {
        Shutdown();
        return false;
    }
    auto rasterCs = rasterPkg.stageBytes.find("cs");
    if (rasterCs == rasterPkg.stageBytes.end() || rasterCs->second.empty())
    {
        Shutdown();
        return false;
    }

    PipelineDesc rasterPd{};
    rasterPd.type = PipelineType::Compute;
    rasterPd.computeShader = std::move(rasterCs->second);
    rasterPd.descriptorSetLayouts.push_back(m_RasterLayout);
    rasterPd.pushConstantSize = static_cast<uint32>(sizeof(VsmSwRasterPushConstants));
    rasterPd.pushConstantStagesMask = kShaderStageCompute;
    rasterPd.debugName = "VirtualShadow_SwRaster";
    m_RasterPipeId = PipelineDescTranslator::InternCompute(device, rasterPd);

    ShaderPackage mergePkg{};
    if (!LoadShaderPkg("Shaders/virtual_shadow_sw_merge.shaderpkg", device.PreferredShaderSource(), mergePkg, &err))
    {
        Shutdown();
        return false;
    }
    auto mergeVs = mergePkg.stageBytes.find("vs");
    auto mergeFs = mergePkg.stageBytes.find("fs");
    if (mergeVs == mergePkg.stageBytes.end() || mergeVs->second.empty() ||
        mergeFs == mergePkg.stageBytes.end() || mergeFs->second.empty())
    {
        Shutdown();
        return false;
    }

    PipelineDesc mergePd{};
    mergePd.type = PipelineType::Graphics;
    mergePd.vertexShader = std::move(mergeVs->second);
    mergePd.pixelShader = std::move(mergeFs->second);
    mergePd.topology = PrimitiveTopology::TriangleList;
    mergePd.SetCullingMode(CullModeFlagBits::None);
    mergePd.EnableBlending(false);
    mergePd.AddDynamicState(DynamicState::Viewport);
    mergePd.AddDynamicState(DynamicState::Scissor);
    mergePd.depthAttachmentFormat = static_cast<uint32>(TextureFormat::D32_FLOAT);
    mergePd.rasterizationSamples = 1u;
    mergePd.EnableDepthTest(true, ReverseZ::kNearerOrEqual);
    mergePd.depthStencilState.depthWriteEnable = true;
    mergePd.descriptorSetLayouts.push_back(m_MergeLayout);
    mergePd.pushConstantSize = static_cast<uint32>(sizeof(VsmSwMergePushConstants));
    mergePd.pushConstantStagesMask = kShaderStageFragment;
    mergePd.debugName = "VirtualShadow_SwMerge";
    m_MergePipeId = PipelineDescTranslator::InternGraphics(device, mergePd);

    m_Initialized = m_RasterPipeId.IsValid() && m_MergePipeId.IsValid();
    if (!m_Initialized)
        Shutdown();
    return m_Initialized;
}

void VirtualShadowSoftwareRasterizer::RecordRasterize(CommandList& cmd, const VsmSwRasterBindings& bindings,
                                                      const uint32 workItemCount, const uint32 pageTexels)
{
    if (!m_Initialized || !m_Device || workItemCount == 0u || pageTexels == 0u)
        return;

    const PipelineHandle pipe = m_Device->GetOrCreateComputePipeline(m_RasterPipeId);
    if (!pipe.IsValid())
        return;

    DescriptorSetDesc dsd{};
    dsd.layout = m_RasterLayout;
    dsd.transient = true;
    const DescriptorSetHandle ds = m_Device->CreateDescriptorSet(dsd);
    if (!ds.IsValid())
        return;

    if (!BindSlice(*m_Device, ds, 0u, bindings.pageViews) ||
        !BindSlice(*m_Device, ds, 1u, bindings.instances) ||
        !BindSlice(*m_Device, ds, 2u, bindings.clusters) ||
        !BindSlice(*m_Device, ds, 3u, bindings.vertices) ||
        !BindSlice(*m_Device, ds, 4u, bindings.indices) ||
        !BindSlice(*m_Device, ds, 5u, bindings.workItems) ||
        !BindSlice(*m_Device, ds, 6u, bindings.dispatchState) ||
        !BindSlice(*m_Device, ds, 7u, bindings.depthScratch))
        return;

    const VsmSwRasterPushConstants pc{pageTexels, workItemCount, 0u, 0u};
    cmd.SetPipeline(pipe);
    cmd.BindDescriptorSet(0u, ds, pipe);
    cmd.SetPushConstants(pc);
    cmd.Dispatch(workItemCount, 1u, 1u);
}

void VirtualShadowSoftwareRasterizer::RecordMerge(CommandList& cmd, const VsmSwMergeBindings& bindings,
                                                  const uint32 pageSlot, const uint32 pageTexels)
{
    if (!m_Initialized || !m_Device || pageTexels == 0u)
        return;

    const PipelineHandle pipe = m_Device->GetOrCreateGraphicsPipeline(m_MergePipeId, MergeFormatKey());
    if (!pipe.IsValid())
        return;

    DescriptorSetDesc dsd{};
    dsd.layout = m_MergeLayout;
    dsd.transient = true;
    const DescriptorSetHandle ds = m_Device->CreateDescriptorSet(dsd);
    if (!ds.IsValid() || !BindSlice(*m_Device, ds, 0u, bindings.depthScratch))
        return;

    const VsmSwMergePushConstants pc{pageSlot, pageTexels, 0u, 0u};
    cmd.SetPipeline(pipe);
    cmd.BindDescriptorSet(0u, ds, pipe);
    cmd.SetPushConstants(pc);
    cmd.SetViewport(0.0f, 0.0f, static_cast<float>(pageTexels), static_cast<float>(pageTexels));
    cmd.SetScissor(0, 0, static_cast<int>(pageTexels), static_cast<int>(pageTexels));
    cmd.Draw(3u, 1u);
}

} // namespace GameEngine::Engine::Renderer
