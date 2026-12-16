// Adapted from SamG-Coder/solstice (MIT License, Copyright (c) 2026 SamG-Coder).
// Manages compute pipelines for ClusterLOD frustum/error/HZB culling, dual-ended SW/HW
// classification, 2-pass race-free 32-bit SW rasterization, and visibility attribute resolve.

#include "Engine/Rendering/ClusterLOD/ClusterLODSoftwareRaster.h"

#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/DeviceFormatting.h"
#include "Rendering/Core/Pipeline/PipelineDescTranslator.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace GameEngine::Engine::Renderer
{
using namespace ::GameEngine::Rendering;

namespace
{
bool LoadComputeKernel(IDevice& device, const char* pkgPath, const DescriptorSetLayoutDesc& layout,
                       const char* debugName, ComputePipelineId& outPipeId)
{
    ShaderPackage pkg{};
    std::string err;
    if (!LoadShaderPkg(pkgPath, device.PreferredShaderSource(), pkg, &err))
        return false;
    auto it = pkg.stageBytes.find("cs");
    if (it == pkg.stageBytes.end() || it->second.empty())
        return false;

    PipelineDesc pd{};
    pd.type = PipelineType::Compute;
    pd.computeShader = it->second;
    pd.descriptorSetLayouts.push_back(layout);
    pd.debugName = debugName;
    outPipeId = PipelineDescTranslator::InternCompute(device, pd);
    return outPipeId.IsValid();
}
} // namespace

ClusterLODSoftwareRasterizer::~ClusterLODSoftwareRasterizer()
{
    Shutdown();
}

void ClusterLODSoftwareRasterizer::Shutdown()
{
    m_CullPipeId = {};
    m_RasterPipeId = {};
    m_ResolvePipeId = {};
    m_Device = nullptr;
    m_Initialized = false;
}

void ClusterLODSoftwareRasterizer::RequestPipelinesAhead() const
{
    if (!m_Initialized || !m_Device)
        return;
    m_Device->RequestComputePipeline(m_CullPipeId);
    m_Device->RequestComputePipeline(m_RasterPipeId);
    m_Device->RequestComputePipeline(m_ResolvePipeId);
}

bool ClusterLODSoftwareRasterizer::Initialize(IDevice& device)
{
    Shutdown();
    m_Device = &device;

    constexpr uint32 kCompute = kShaderStageCompute;

    m_CullLayout = {};
    m_CullLayout.bindings = {
        {0u, DescriptorType::UniformBuffer, 1u, kCompute},
        {1u, DescriptorType::StorageBuffer, 1u, kCompute},
        {2u, DescriptorType::StorageBuffer, 1u, kCompute},
        {3u, DescriptorType::StorageBuffer, 1u, kCompute},
        {4u, DescriptorType::CombinedImageSampler, 1u, kCompute},
        {5u, DescriptorType::StorageBuffer, 1u, kCompute},
        {6u, DescriptorType::StorageBuffer, 1u, kCompute},
        {7u, DescriptorType::StorageBuffer, 1u, kCompute},
        {8u, DescriptorType::StorageBuffer, 1u, kCompute},
    };
    m_CullLayout.bindings[1].storageReadOnly = true;
    m_CullLayout.bindings[2].storageReadOnly = true;
    m_CullLayout.bindings[3].storageReadOnly = true;
    m_CullLayout.bindings[4].imageFilterableFloat = true;
    m_CullLayout.debugName = "ClusterLOD.Cull.Set0";

    m_RasterLayout = {};
    m_RasterLayout.bindings = {
        {0u, DescriptorType::UniformBuffer, 1u, kCompute},
        {1u, DescriptorType::StorageBuffer, 1u, kCompute},
        {2u, DescriptorType::StorageBuffer, 1u, kCompute},
        {3u, DescriptorType::StorageBuffer, 1u, kCompute},
        {4u, DescriptorType::StorageBuffer, 1u, kCompute},
        {5u, DescriptorType::StorageBuffer, 1u, kCompute},
        {6u, DescriptorType::StorageBuffer, 1u, kCompute},
        {7u, DescriptorType::StorageBuffer, 1u, kCompute},
    };
    for (uint32 i = 1u; i <= 6u; ++i)
        m_RasterLayout.bindings[i].storageReadOnly = true;
    m_RasterLayout.debugName = "ClusterLOD.RasterSW.Set0";

    m_ResolveLayout = {};
    m_ResolveLayout.bindings = {
        {0u, DescriptorType::UniformBuffer, 1u, kCompute},
        {1u, DescriptorType::StorageBuffer, 1u, kCompute},
        {2u, DescriptorType::StorageBuffer, 1u, kCompute},
        {3u, DescriptorType::StorageBuffer, 1u, kCompute},
        {4u, DescriptorType::StorageBuffer, 1u, kCompute},
        {5u, DescriptorType::StorageBuffer, 1u, kCompute},
        {6u, DescriptorType::StorageBuffer, 1u, kCompute},
        {7u, DescriptorType::StorageImage, 1u, kCompute},
        {8u, DescriptorType::StorageImage, 1u, kCompute},
    };
    for (uint32 i = 1u; i <= 6u; ++i)
        m_ResolveLayout.bindings[i].storageReadOnly = true;
    m_ResolveLayout.bindings[7].storageTexelFormat = static_cast<uint32>(TextureFormat::R32_FLOAT);
    m_ResolveLayout.bindings[8].storageTexelFormat = static_cast<uint32>(TextureFormat::R16G16B16A16_FLOAT);
    m_ResolveLayout.debugName = "ClusterLOD.VisResolve.Set0";

    m_Initialized =
        LoadComputeKernel(device, "Shaders/cluster_lod_cull.shaderpkg", m_CullLayout, "ClusterLOD_Cull", m_CullPipeId) &&
        LoadComputeKernel(device, "Shaders/cluster_lod_raster_sw.shaderpkg", m_RasterLayout, "ClusterLOD_RasterSW", m_RasterPipeId) &&
        LoadComputeKernel(device, "Shaders/cluster_lod_vis_resolve.shaderpkg", m_ResolveLayout, "ClusterLOD_VisResolve", m_ResolvePipeId);

    if (!m_Initialized)
        Shutdown();
    return m_Initialized;
}

void ClusterLODSoftwareRasterizer::ExtractReverseZFrustumPlanes(const Mathematics::Matrix4x4& m,
                                                               float outPlanes[6][4])
{
    auto setPlane = [](float (&dst)[4], float a, float b, float c, float d)
    {
        const float len = std::sqrt(a * a + b * b + c * c);
        const float inv = len > 1.0e-7f ? (1.0f / len) : 1.0f;
        dst[0] = a * inv;
        dst[1] = b * inv;
        dst[2] = c * inv;
        dst[3] = d * inv;
    };

    // Column-major matrix rows: row r = (m[0][r], m[1][r], m[2][r], m[3][r]).
    const float r0x = m[0][0], r0y = m[1][0], r0z = m[2][0], r0w = m[3][0];
    const float r1x = m[0][1], r1y = m[1][1], r1z = m[2][1], r1w = m[3][1];
    const float r2x = m[0][2], r2y = m[1][2], r2z = m[2][2], r2w = m[3][2];
    const float r3x = m[0][3], r3y = m[1][3], r3z = m[2][3], r3w = m[3][3];

    setPlane(outPlanes[0], r3x + r0x, r3y + r0y, r3z + r0z, r3w + r0w); // Left
    setPlane(outPlanes[1], r3x - r0x, r3y - r0y, r3z - r0z, r3w - r0w); // Right
    setPlane(outPlanes[2], r3x + r1x, r3y + r1y, r3z + r1z, r3w + r1w); // Bottom
    setPlane(outPlanes[3], r3x - r1x, r3y - r1y, r3z - r1z, r3w - r1w); // Top
    setPlane(outPlanes[4], r3x - r2x, r3y - r2y, r3z - r2z, r3w - r2w); // Reverse-Z Near (z <= w)
    setPlane(outPlanes[5], r2x,       r2y,       r2z,       r2w);       // Reverse-Z Far (z >= 0)
}

void ClusterLODSoftwareRasterizer::RecordCull(CommandList& cmd, const ClusterLODSoftwareRasterInputs& in)
{
    if (!m_Initialized || !m_Device || in.CandidateCount == 0u)
        return;
    const PipelineHandle cullPipe = m_Device->GetOrCreateComputePipeline(m_CullPipeId);
    if (!cullPipe.IsValid())
        return;

    DescriptorSetDesc dsd{};
    dsd.layout = m_CullLayout;
    dsd.transient = true;
    const DescriptorSetHandle ds = m_Device->CreateDescriptorSet(dsd);
    m_Device->UpdateBufferBinding(ds, 0u, in.ViewBuffer, 0u, in.ViewSize);
    m_Device->UpdateStorageBufferBinding(ds, 1u, in.InstancesBuffer, 0u, in.InstancesSize);
    m_Device->UpdateStorageBufferBinding(ds, 2u, in.ClustersBuffer, 0u, in.ClustersSize);
    m_Device->UpdateStorageBufferBinding(ds, 3u, in.CandidatesBuffer, 0u, in.CandidatesSize);
    m_Device->UpdateCombinedImageSamplerBinding(ds, 4u, in.HzbTexture, in.HzbSampler);
    m_Device->UpdateStorageBufferBinding(ds, 5u, in.StateBuffer, 0u, in.StateSize);
    m_Device->UpdateStorageBufferBinding(ds, 6u, in.VisibleBuffer, 0u, in.VisibleSize);
    m_Device->UpdateStorageBufferBinding(ds, 7u, in.RetryBuffer, 0u, in.RetrySize);
    m_Device->UpdateStorageBufferBinding(ds, 8u, in.PageRequestsBuffer, 0u, in.PageRequestsSize);

    cmd.SetPipeline(cullPipe);
    cmd.BindDescriptorSet(0u, ds, cullPipe);
    cmd.Dispatch((in.CandidateCount + 63u) / 64u, 1u, 1u);
}

void ClusterLODSoftwareRasterizer::RecordSoftwareRasterPass(CommandList& cmd,
                                                            const ClusterLODSoftwareRasterInputs& in,
                                                            uint32 passMode)
{
    if (!m_Initialized || !m_Device || in.MaxSwWorkgroups == 0u)
        return;
    const PipelineHandle rasterPipe = m_Device->GetOrCreateComputePipeline(m_RasterPipeId);
    if (!rasterPipe.IsValid())
        return;

    DescriptorSetDesc dsd{};
    dsd.layout = m_RasterLayout;
    dsd.transient = true;
    const DescriptorSetHandle ds = m_Device->CreateDescriptorSet(dsd);
    m_Device->UpdateBufferBinding(ds, 0u, in.ViewBuffer, 0u, in.ViewSize);
    m_Device->UpdateStorageBufferBinding(ds, 1u, in.InstancesBuffer, 0u, in.InstancesSize);
    m_Device->UpdateStorageBufferBinding(ds, 2u, in.ClustersBuffer, 0u, in.ClustersSize);
    m_Device->UpdateStorageBufferBinding(ds, 3u, in.VerticesBuffer, 0u, in.VerticesSize);
    m_Device->UpdateStorageBufferBinding(ds, 4u, in.IndicesBuffer, 0u, in.IndicesSize);
    m_Device->UpdateStorageBufferBinding(ds, 5u, in.StateBuffer, 0u, in.StateSize);
    m_Device->UpdateStorageBufferBinding(ds, 6u, in.VisibleBuffer, 0u, in.VisibleSize);
    m_Device->UpdateStorageBufferBinding(ds, 7u, in.VisBuffer, 0u, in.VisBufferSize);

    struct RasterPC
    {
        uint32 passMode = 0u;
        uint32 pad[3] = {0u, 0u, 0u};
    } pc{passMode};

    cmd.SetPipeline(rasterPipe);
    cmd.BindDescriptorSet(0u, ds, rasterPipe);
    cmd.SetPushConstants(pc);
    cmd.Dispatch(in.MaxSwWorkgroups, 1u, 1u);
}

void ClusterLODSoftwareRasterizer::RecordResolve(CommandList& cmd, const ClusterLODSoftwareRasterInputs& in)
{
    if (!m_Initialized || !m_Device || in.Width == 0u || in.Height == 0u)
        return;
    const PipelineHandle resolvePipe = m_Device->GetOrCreateComputePipeline(m_ResolvePipeId);
    if (!resolvePipe.IsValid())
        return;

    DescriptorSetDesc dsd{};
    dsd.layout = m_ResolveLayout;
    dsd.transient = true;
    const DescriptorSetHandle ds = m_Device->CreateDescriptorSet(dsd);
    m_Device->UpdateBufferBinding(ds, 0u, in.ViewBuffer, 0u, in.ViewSize);
    m_Device->UpdateStorageBufferBinding(ds, 1u, in.InstancesBuffer, 0u, in.InstancesSize);
    m_Device->UpdateStorageBufferBinding(ds, 2u, in.ClustersBuffer, 0u, in.ClustersSize);
    m_Device->UpdateStorageBufferBinding(ds, 3u, in.VerticesBuffer, 0u, in.VerticesSize);
    m_Device->UpdateStorageBufferBinding(ds, 4u, in.IndicesBuffer, 0u, in.IndicesSize);
    m_Device->UpdateStorageBufferBinding(ds, 5u, in.VisibleBuffer, 0u, in.VisibleSize);
    m_Device->UpdateStorageBufferBinding(ds, 6u, in.VisBuffer, 0u, in.VisBufferSize);
    m_Device->UpdateStorageImageBinding(ds, 7u, in.OutDepthTexture);
    m_Device->UpdateStorageImageBinding(ds, 8u, in.OutNormalUvTexture);

    cmd.SetPipeline(resolvePipe);
    cmd.BindDescriptorSet(0u, ds, resolvePipe);
    cmd.Dispatch((in.Width + 7u) / 8u, (in.Height + 7u) / 8u, 1u);
}

} // namespace GameEngine::Engine::Renderer
