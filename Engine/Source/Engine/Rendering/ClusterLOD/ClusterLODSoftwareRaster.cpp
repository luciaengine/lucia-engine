// Adapted from SamG-Coder/solstice (MIT License, Copyright (c) 2026 SamG-Coder).
// Manages compute pipelines for ClusterLOD frustum/error/HZB culling, dual-ended SW/HW
// classification, 2-pass race-free 32-bit SW rasterization, and visibility attribute resolve.

#include "Engine/Rendering/ClusterLOD/ClusterLODSoftwareRaster.h"

#include "Logger/Logger.h"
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
                       const char* debugName, uint32 pushConstantSize, ComputePipelineId& outPipeId)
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
    pd.pushConstantSize = pushConstantSize;
    pd.pushConstantStagesMask = pushConstantSize > 0u ? kShaderStageCompute : 0u;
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
    if (m_Device)
    {
        if (m_FallbackCompressedDesc.IsValid())
            m_Device->DestroyBuffer(m_FallbackCompressedDesc);
        if (m_FallbackCompressedWords.IsValid())
            m_Device->DestroyBuffer(m_FallbackCompressedWords);
    }
    m_FallbackCompressedDesc = {};
    m_FallbackCompressedWords = {};
    m_DagPipeId = {};
    m_BuildIndirectPipeId = {};
    m_CullPipeId = {};
    m_SkinPipeId = {};
    m_RasterPipeId = {};
    m_ResolvePipeId = {};
    m_Device = nullptr;
    m_Initialized = false;
}

void ClusterLODSoftwareRasterizer::RequestPipelinesAhead() const
{
    if (!m_Initialized || !m_Device)
        return;
    m_Device->RequestComputePipeline(m_DagPipeId);
    m_Device->RequestComputePipeline(m_BuildIndirectPipeId);
    m_Device->RequestComputePipeline(m_CullPipeId);
    m_Device->RequestComputePipeline(m_SkinPipeId);
    m_Device->RequestComputePipeline(m_RasterPipeId);
    m_Device->RequestComputePipeline(m_ResolvePipeId);
}

bool ClusterLODSoftwareRasterizer::IsDeviceSupported(const IDevice& device, uint32 minStorageBuffers,
                                                     std::string* outReason)
{
    if (device.PreferredShaderSource() != ShaderSourceKind::SpirV)
    {
        if (outReason)
            *outReason = "requires SPIR-V shaders (WGSL shaders fail barrier uniformity validation and coherent storage translation)";
        return false;
    }
    const uint32 maxStorageBuffers = device.GetCapabilities().maxPerStageStorageBuffers;
    if (maxStorageBuffers != 0u && maxStorageBuffers < minStorageBuffers)
    {
        if (outReason)
            *outReason = "requires " + std::to_string(minStorageBuffers) +
                         " storage buffers per stage (device reports " + std::to_string(maxStorageBuffers) + ")";
        return false;
    }
    return true;
}

bool ClusterLODSoftwareRasterizer::Initialize(IDevice& device)
{
    Shutdown();
    std::string reason;
    if (!IsDeviceSupported(device, kClusterLODSoftwareRasterMinStorageBuffers, &reason))
    {
        Logger::Log::Warning("ClusterLODSoftwareRasterizer: disabled on this device ({})", reason);
        return false;
    }
    m_Device = &device;

    constexpr uint32 kCompute = kShaderStageCompute;

    m_DagLayout = {};
    m_DagLayout.bindings = {
        {0u, DescriptorType::UniformBuffer, 1u, kCompute},
        {1u, DescriptorType::StorageBuffer, 1u, kCompute},
        {2u, DescriptorType::StorageBuffer, 1u, kCompute},
        {3u, DescriptorType::StorageBuffer, 1u, kCompute},
        {4u, DescriptorType::CombinedImageSampler, 1u, kCompute},
        {5u, DescriptorType::StorageBuffer, 1u, kCompute},
        {6u, DescriptorType::StorageBuffer, 1u, kCompute},
        {7u, DescriptorType::StorageBuffer, 1u, kCompute},
        {8u, DescriptorType::StorageBuffer, 1u, kCompute},
        {9u, DescriptorType::StorageBuffer, 1u, kCompute},
    };
    m_DagLayout.bindings[1].storageReadOnly = true;
    m_DagLayout.bindings[2].storageReadOnly = true;
    m_DagLayout.bindings[3].storageReadOnly = true;
    m_DagLayout.bindings[4].imageFilterableFloat = true;
    m_DagLayout.debugName = "ClusterLOD.DagTraverse.Set0";

    m_BuildIndirectLayout = {};
    m_BuildIndirectLayout.bindings = {
        {0u, DescriptorType::StorageBuffer, 1u, kCompute},
        {1u, DescriptorType::StorageBuffer, 1u, kCompute},
        {2u, DescriptorType::StorageBuffer, 1u, kCompute},
        {3u, DescriptorType::StorageBuffer, 1u, kCompute},
        {4u, DescriptorType::StorageBuffer, 1u, kCompute},
        {5u, DescriptorType::StorageBuffer, 1u, kCompute},
    };
    m_BuildIndirectLayout.bindings[2].storageReadOnly = true;
    m_BuildIndirectLayout.bindings[3].storageReadOnly = true;
    m_BuildIndirectLayout.debugName = "ClusterLOD.BuildIndirect.Set0";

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

    m_SkinLayout = {};
    m_SkinLayout.bindings = {
        {0u, DescriptorType::StorageBuffer, 1u, kCompute},
        {1u, DescriptorType::StorageBuffer, 1u, kCompute},
        {2u, DescriptorType::StorageBuffer, 1u, kCompute},
        {3u, DescriptorType::StorageBuffer, 1u, kCompute},
        {4u, DescriptorType::StorageBuffer, 1u, kCompute},
        {5u, DescriptorType::StorageBuffer, 1u, kCompute},
        {6u, DescriptorType::StorageBuffer, 1u, kCompute},
        {7u, DescriptorType::StorageBuffer, 1u, kCompute},
        {8u, DescriptorType::StorageBuffer, 1u, kCompute},
        {9u, DescriptorType::StorageBuffer, 1u, kCompute},
        {10u, DescriptorType::StorageBuffer, 1u, kCompute},
        {11u, DescriptorType::StorageBuffer, 1u, kCompute},
    };
    for (uint32 i = 0u; i <= 3u; ++i)
        m_SkinLayout.bindings[i].storageReadOnly = true;
    for (uint32 i = 6u; i <= 10u; ++i)
        m_SkinLayout.bindings[i].storageReadOnly = true;
    m_SkinLayout.debugName = "ClusterLOD.Skin.Set0";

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
        {8u, DescriptorType::StorageBuffer, 1u, kCompute},
        {9u, DescriptorType::StorageBuffer, 1u, kCompute},
        {10u, DescriptorType::StorageBuffer, 1u, kCompute},
    };
    for (uint32 i = 1u; i <= 6u; ++i)
        m_RasterLayout.bindings[i].storageReadOnly = true;
    m_RasterLayout.bindings[8].storageReadOnly = true;
    m_RasterLayout.bindings[9].storageReadOnly = true;
    m_RasterLayout.bindings[10].storageReadOnly = true;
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
        {9u, DescriptorType::StorageBuffer, 1u, kCompute},
        {10u, DescriptorType::StorageBuffer, 1u, kCompute},
    };
    for (uint32 i = 1u; i <= 6u; ++i)
        m_ResolveLayout.bindings[i].storageReadOnly = true;
    m_ResolveLayout.bindings[7].storageTexelFormat = static_cast<uint32>(TextureFormat::R32_FLOAT);
    m_ResolveLayout.bindings[8].storageTexelFormat = static_cast<uint32>(TextureFormat::R16G16B16A16_FLOAT);
    m_ResolveLayout.bindings[9].storageReadOnly = true;
    m_ResolveLayout.bindings[10].storageReadOnly = true;
    m_ResolveLayout.debugName = "ClusterLOD.VisResolve.Set0";

    m_Initialized =
        LoadComputeKernel(device, "Shaders/cluster_lod_dag_traverse.shaderpkg", m_DagLayout,
                          "ClusterLOD_DagTraverse", 0u, m_DagPipeId) &&
        LoadComputeKernel(device, "Shaders/cluster_lod_build_indirect.shaderpkg", m_BuildIndirectLayout,
                          "ClusterLOD_BuildIndirect", 16u, m_BuildIndirectPipeId) &&
        LoadComputeKernel(device, "Shaders/cluster_lod_cull.shaderpkg", m_CullLayout,
                          "ClusterLOD_Cull", 0u, m_CullPipeId) &&
        LoadComputeKernel(device, "Shaders/cluster_lod_skin.shaderpkg", m_SkinLayout,
                          "ClusterLOD_Skin", 16u, m_SkinPipeId) &&
        LoadComputeKernel(device, "Shaders/cluster_lod_raster_sw.shaderpkg", m_RasterLayout,
                          "ClusterLOD_RasterSW", 16u, m_RasterPipeId) &&
        LoadComputeKernel(device, "Shaders/cluster_lod_vis_resolve.shaderpkg", m_ResolveLayout,
                          "ClusterLOD_VisResolve", 0u, m_ResolvePipeId);

    if (m_Initialized)
    {
        BufferDesc fbDesc{};
        fbDesc.size = 64u;
        fbDesc.usage = static_cast<uint32>(BufferUsage::Storage);
        fbDesc.memoryUsage = BufferMemoryUsage::DeviceLocal;
        fbDesc.debugName = "ClusterLOD.FallbackCompDesc";
        m_FallbackCompressedDesc = device.CreateBuffer(fbDesc);
        fbDesc.size = 16u;
        fbDesc.debugName = "ClusterLOD.FallbackCompWords";
        m_FallbackCompressedWords = device.CreateBuffer(fbDesc);
    }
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

ClusterLODCameraCutResult AdvanceClusterLODCameraCut(ClusterLODCameraCutState& state,
                                                     const Mathematics::WorldPosition& eye,
                                                     const Mathematics::Vector3& forward)
{
    Mathematics::Vector3 fwd = forward;
    const float fwdLenSq = fwd.LengthSquared();
    if (fwdLenSq > 1.0e-8f)
        fwd = fwd * (1.0f / std::sqrt(fwdLenSq));
    else
        fwd = Mathematics::Vector3{0.0f, 0.0f, 1.0f};

    constexpr double kCutDistanceSq = 16.0;   // 4 m teleport/cut threshold
    constexpr float kCutForwardDot = 0.92f;   // ~23 deg orientation snap
    constexpr uint32 kFullRelaxFrames = 2u;
    constexpr uint32 kDecayFrames = 6u;
    constexpr float kMaxRelaxDelta = 0.93f;

    bool isCut = !state.Valid;
    if (!isCut)
    {
        const double dx = eye.X - state.PrevEye.X;
        const double dy = eye.Y - state.PrevEye.Y;
        const double dz = eye.Z - state.PrevEye.Z;
        const double distSq = dx * dx + dy * dy + dz * dz;
        const float dot = Mathematics::Vector3::Dot(fwd, state.PrevForward);
        isCut = distSq > kCutDistanceSq || dot < kCutForwardDot;
    }

    state.PrevEye = eye;
    state.PrevForward = fwd;
    state.Valid = true;
    if (isCut)
        state.FramesSinceCut = 0u;
    else if (state.FramesSinceCut < kDecayFrames)
        ++state.FramesSinceCut;

    ClusterLODCameraCutResult result{};
    result.IsCutFrame = isCut;
    result.DisablePhase1Hzb = isCut;
    const uint32 age = state.FramesSinceCut;
    if (age < kFullRelaxFrames)
    {
        result.RenderErrorScale = 1.0f + kMaxRelaxDelta;
    }
    else if (age < kDecayFrames)
    {
        const float t = static_cast<float>(kDecayFrames - age) * 0.25f;
        result.RenderErrorScale = 1.0f + kMaxRelaxDelta * (t * t);
    }
    else
    {
        result.RenderErrorScale = 1.0f;
    }
    return result;
}

void ClusterLODSoftwareRasterizer::RecordDagTraverse(CommandList& cmd,
                                                     const ClusterLODDagTraverseInputs& in,
                                                     uint32 workgroupCount)
{
    if (!m_Initialized || !m_Device || workgroupCount == 0u)
        return;
    const PipelineHandle pipe = m_Device->GetOrCreateComputePipeline(m_DagPipeId);
    if (!pipe.IsValid())
        return;

    DescriptorSetDesc dsd{};
    dsd.layout = m_DagLayout;
    dsd.transient = true;
    const DescriptorSetHandle ds = m_Device->CreateDescriptorSet(dsd);
    m_Device->UpdateBufferBinding(ds, 0u, in.ViewBuffer, 0u, in.ViewSize);
    m_Device->UpdateStorageBufferBinding(ds, 1u, in.InstancesBuffer, 0u, in.InstancesSize);
    m_Device->UpdateStorageBufferBinding(ds, 2u, in.NodesBuffer, 0u, in.NodesSize);
    m_Device->UpdateStorageBufferBinding(ds, 3u, in.QueueInBuffer, 0u, in.QueueInSize);
    m_Device->UpdateCombinedImageSamplerBinding(ds, 4u, in.HzbTexture, in.HzbSampler);
    m_Device->UpdateStorageBufferBinding(ds, 5u, in.DagStateBuffer, 0u, in.DagStateSize);
    m_Device->UpdateStorageBufferBinding(ds, 6u, in.QueueOutBuffer, 0u, in.QueueOutSize);
    m_Device->UpdateStorageBufferBinding(ds, 7u, in.CandidatesOutBuffer, 0u, in.CandidatesOutSize);
    m_Device->UpdateStorageBufferBinding(ds, 8u, in.PageRequestsBuffer, 0u, in.PageRequestsSize);
    m_Device->UpdateStorageBufferBinding(ds, 9u, in.VisitedNodesBuffer, 0u, in.VisitedNodesSize);

    cmd.SetPipeline(pipe);
    cmd.BindDescriptorSet(0u, ds, pipe);
    cmd.Dispatch(workgroupCount, 1u, 1u);
}

void ClusterLODSoftwareRasterizer::RecordDagTraverseIndirect(CommandList& cmd,
                                                             const ClusterLODDagTraverseInputs& in,
                                                             BufferHandle argsBuffer,
                                                             uint64 argsOffsetBytes)
{
    if (!m_Initialized || !m_Device || !argsBuffer.IsValid())
        return;
    const PipelineHandle pipe = m_Device->GetOrCreateComputePipeline(m_DagPipeId);
    if (!pipe.IsValid())
        return;

    DescriptorSetDesc dsd{};
    dsd.layout = m_DagLayout;
    dsd.transient = true;
    const DescriptorSetHandle ds = m_Device->CreateDescriptorSet(dsd);
    m_Device->UpdateBufferBinding(ds, 0u, in.ViewBuffer, 0u, in.ViewSize);
    m_Device->UpdateStorageBufferBinding(ds, 1u, in.InstancesBuffer, 0u, in.InstancesSize);
    m_Device->UpdateStorageBufferBinding(ds, 2u, in.NodesBuffer, 0u, in.NodesSize);
    m_Device->UpdateStorageBufferBinding(ds, 3u, in.QueueInBuffer, 0u, in.QueueInSize);
    m_Device->UpdateCombinedImageSamplerBinding(ds, 4u, in.HzbTexture, in.HzbSampler);
    m_Device->UpdateStorageBufferBinding(ds, 5u, in.DagStateBuffer, 0u, in.DagStateSize);
    m_Device->UpdateStorageBufferBinding(ds, 6u, in.QueueOutBuffer, 0u, in.QueueOutSize);
    m_Device->UpdateStorageBufferBinding(ds, 7u, in.CandidatesOutBuffer, 0u, in.CandidatesOutSize);
    m_Device->UpdateStorageBufferBinding(ds, 8u, in.PageRequestsBuffer, 0u, in.PageRequestsSize);
    m_Device->UpdateStorageBufferBinding(ds, 9u, in.VisitedNodesBuffer, 0u, in.VisitedNodesSize);

    cmd.SetPipeline(pipe);
    cmd.BindDescriptorSet(0u, ds, pipe);
    cmd.DispatchIndirect(argsBuffer, static_cast<size_t>(argsOffsetBytes));
}

void ClusterLODSoftwareRasterizer::RecordBuildIndirect(CommandList& cmd,
                                                       const ClusterLODBuildIndirectInputs& in,
                                                       uint32 mode, uint32 maxHwDraws)
{
    if (!m_Initialized || !m_Device)
        return;
    const PipelineHandle pipe = m_Device->GetOrCreateComputePipeline(m_BuildIndirectPipeId);
    if (!pipe.IsValid())
        return;

    DescriptorSetDesc dsd{};
    dsd.layout = m_BuildIndirectLayout;
    dsd.transient = true;
    const DescriptorSetHandle ds = m_Device->CreateDescriptorSet(dsd);
    m_Device->UpdateStorageBufferBinding(ds, 0u, in.DagStateBuffer, 0u, in.DagStateSize);
    m_Device->UpdateStorageBufferBinding(ds, 1u, in.CullStateBuffer, 0u, in.CullStateSize);
    m_Device->UpdateStorageBufferBinding(ds, 2u, in.ClustersBuffer, 0u, in.ClustersSize);
    m_Device->UpdateStorageBufferBinding(ds, 3u, in.VisibleBuffer, 0u, in.VisibleSize);
    m_Device->UpdateStorageBufferBinding(ds, 4u, in.IndirectArgsBuffer, 0u, in.IndirectArgsSize);
    m_Device->UpdateStorageBufferBinding(ds, 5u, in.HwDrawsOutBuffer, 0u, in.HwDrawsOutSize);

    struct BuildPC
    {
        uint32 mode = 0u;
        uint32 pad[3] = {0u, 0u, 0u};
    } pc{mode};

    cmd.SetPipeline(pipe);
    cmd.BindDescriptorSet(0u, ds, pipe);
    cmd.SetPushConstants(pc);
    const uint32 groups = (mode == 0u) ? 1u : std::max(1u, (maxHwDraws + 63u) / 64u);
    cmd.Dispatch(groups, 1u, 1u);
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

void ClusterLODSoftwareRasterizer::RecordCullIndirect(CommandList& cmd,
                                                      const ClusterLODSoftwareRasterInputs& in,
                                                      BufferHandle argsBuffer, uint64 argsOffsetBytes)
{
    if (!m_Initialized || !m_Device || !argsBuffer.IsValid())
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
    cmd.DispatchIndirect(argsBuffer, static_cast<size_t>(argsOffsetBytes));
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
    const BufferHandle compDesc = in.CompressedDescBuffer.IsValid() ? in.CompressedDescBuffer : m_FallbackCompressedDesc;
    const uint64 compDescBytes = in.CompressedDescBuffer.IsValid() ? in.CompressedDescSize : 64u;
    const BufferHandle compWords = in.CompressedWordsBuffer.IsValid() ? in.CompressedWordsBuffer : m_FallbackCompressedWords;
    const uint64 compWordsBytes = in.CompressedWordsBuffer.IsValid() ? in.CompressedWordsSize : 16u;
    m_Device->UpdateStorageBufferBinding(ds, 8u, compDesc, 0u, compDescBytes);
    m_Device->UpdateStorageBufferBinding(ds, 9u, compWords, 0u, compWordsBytes);
    const BufferHandle voxelBricks = in.VoxelBricksBuffer.IsValid() ? in.VoxelBricksBuffer : m_FallbackCompressedDesc;
    const uint64 voxelBricksBytes = in.VoxelBricksBuffer.IsValid() ? in.VoxelBricksSize : 32u;
    m_Device->UpdateStorageBufferBinding(ds, 10u, voxelBricks, 0u, voxelBricksBytes);

    struct RasterPC
    {
        uint32 passMode = 0u;
        uint32 voxelBrickCount = 0u;
        uint32 pad[2] = {0u, 0u};
    } pc{passMode, in.VoxelBricksBuffer.IsValid() ? in.VoxelBrickCount : 0u};

    cmd.SetPipeline(rasterPipe);
    cmd.BindDescriptorSet(0u, ds, rasterPipe);
    cmd.SetPushConstants(pc);
    cmd.Dispatch(in.MaxSwWorkgroups, 1u, 1u);
}

void ClusterLODSoftwareRasterizer::RecordSoftwareRasterPassIndirect(CommandList& cmd,
                                                                    const ClusterLODSoftwareRasterInputs& in,
                                                                    uint32 passMode,
                                                                    BufferHandle argsBuffer,
                                                                    uint64 argsOffsetBytes)
{
    if (!m_Initialized || !m_Device || !argsBuffer.IsValid())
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
    const BufferHandle compDesc = in.CompressedDescBuffer.IsValid() ? in.CompressedDescBuffer : m_FallbackCompressedDesc;
    const uint64 compDescBytes = in.CompressedDescBuffer.IsValid() ? in.CompressedDescSize : 64u;
    const BufferHandle compWords = in.CompressedWordsBuffer.IsValid() ? in.CompressedWordsBuffer : m_FallbackCompressedWords;
    const uint64 compWordsBytes = in.CompressedWordsBuffer.IsValid() ? in.CompressedWordsSize : 16u;
    m_Device->UpdateStorageBufferBinding(ds, 8u, compDesc, 0u, compDescBytes);
    m_Device->UpdateStorageBufferBinding(ds, 9u, compWords, 0u, compWordsBytes);
    const BufferHandle voxelBricks = in.VoxelBricksBuffer.IsValid() ? in.VoxelBricksBuffer : m_FallbackCompressedDesc;
    const uint64 voxelBricksBytes = in.VoxelBricksBuffer.IsValid() ? in.VoxelBricksSize : 32u;
    m_Device->UpdateStorageBufferBinding(ds, 10u, voxelBricks, 0u, voxelBricksBytes);

    struct RasterPC
    {
        uint32 passMode = 0u;
        uint32 voxelBrickCount = 0u;
        uint32 pad[2] = {0u, 0u};
    } pc{passMode, in.VoxelBricksBuffer.IsValid() ? in.VoxelBrickCount : 0u};

    cmd.SetPipeline(rasterPipe);
    cmd.BindDescriptorSet(0u, ds, rasterPipe);
    cmd.SetPushConstants(pc);
    cmd.DispatchIndirect(argsBuffer, static_cast<size_t>(argsOffsetBytes));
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
    const BufferHandle compDesc = in.CompressedDescBuffer.IsValid() ? in.CompressedDescBuffer : m_FallbackCompressedDesc;
    const uint64 compDescBytes = in.CompressedDescBuffer.IsValid() ? in.CompressedDescSize : 64u;
    const BufferHandle compWords = in.CompressedWordsBuffer.IsValid() ? in.CompressedWordsBuffer : m_FallbackCompressedWords;
    const uint64 compWordsBytes = in.CompressedWordsBuffer.IsValid() ? in.CompressedWordsSize : 16u;
    m_Device->UpdateStorageBufferBinding(ds, 9u, compDesc, 0u, compDescBytes);
    m_Device->UpdateStorageBufferBinding(ds, 10u, compWords, 0u, compWordsBytes);

    cmd.SetPipeline(resolvePipe);
    cmd.BindDescriptorSet(0u, ds, resolvePipe);
    cmd.Dispatch((in.Width + 7u) / 8u, (in.Height + 7u) / 8u, 1u);
}

namespace
{
void BindSkinSet(IDevice& device, DescriptorSetHandle ds, const ClusterLODSkinInputs& in,
                 BufferHandle fallbackDesc, BufferHandle fallbackWords)
{
    const auto bindOrFallback = [&](uint32 slot, BufferHandle buf, uint64 size, BufferHandle fb, uint64 fbSize)
    {
        if (buf.IsValid() && size > 0u)
            device.UpdateStorageBufferBinding(ds, slot, buf, 0u, size);
        else
            device.UpdateStorageBufferBinding(ds, slot, fb, 0u, fbSize);
    };
    device.UpdateStorageBufferBinding(ds, 0u, in.RestVerticesBuffer, 0u, in.RestVerticesSize);
    bindOrFallback(1u, in.VertexSkinsBuffer, in.VertexSkinsSize, fallbackDesc, 64u);
    bindOrFallback(2u, in.BonePaletteAtlasBuffer, in.BonePaletteAtlasSize, fallbackDesc, 48u);
    device.UpdateStorageBufferBinding(ds, 3u, in.SkinDispatchesBuffer, 0u, in.SkinDispatchesSize);
    device.UpdateStorageBufferBinding(ds, 4u, in.DeformedVerticesBuffer, 0u, in.DeformedVerticesSize);
    device.UpdateStorageBufferBinding(ds, 5u, in.ClustersBuffer, 0u, in.ClustersSize);
    bindOrFallback(6u, in.MorphHeadersBuffer, in.MorphHeadersSize, fallbackWords, 16u);
    bindOrFallback(7u, in.MorphDeltasBuffer, in.MorphDeltasSize, fallbackDesc, 64u);
    bindOrFallback(8u, in.MorphWeightsBuffer, in.MorphWeightsSize, fallbackWords, 16u);
    bindOrFallback(9u, in.StaticClustersBuffer, in.StaticClustersSize, in.ClustersBuffer, in.ClustersSize);
    bindOrFallback(10u, in.StaticNodesBuffer, in.StaticNodesSize, fallbackDesc, 64u);
    bindOrFallback(11u, in.DeformedNodesBuffer, in.DeformedNodesSize, fallbackDesc, 64u);
}
} // namespace

void ClusterLODSoftwareRasterizer::RecordPrepareDeformedSlices(CommandList& cmd, const ClusterLODSkinInputs& in,
                                                               uint32 dispatchIndex, uint32 elemCount)
{
    if (!m_Initialized || !m_Device || elemCount == 0u)
        return;
    const PipelineHandle pipe = m_Device->GetOrCreateComputePipeline(m_SkinPipeId);
    if (!pipe.IsValid())
        return;

    DescriptorSetDesc dsd{};
    dsd.layout = m_SkinLayout;
    dsd.transient = true;
    const DescriptorSetHandle ds = m_Device->CreateDescriptorSet(dsd);
    BindSkinSet(*m_Device, ds, in, m_FallbackCompressedDesc, m_FallbackCompressedWords);

    struct SkinPC
    {
        uint32 mode = 2u;
        uint32 dispatchIndex = 0u;
        uint32 count = 0u;
        uint32 pad0 = 0u;
    } pc{2u, dispatchIndex, elemCount, 0u};

    cmd.SetPipeline(pipe);
    cmd.BindDescriptorSet(0u, ds, pipe);
    cmd.SetPushConstants(pc);
    cmd.Dispatch((elemCount + 63u) / 64u, 1u, 1u);
}

void ClusterLODSoftwareRasterizer::RecordSkinVertices(CommandList& cmd, const ClusterLODSkinInputs& in,
                                                       uint32 dispatchIndex, uint32 vertexCount)
{
    if (!m_Initialized || !m_Device || vertexCount == 0u)
        return;
    const PipelineHandle pipe = m_Device->GetOrCreateComputePipeline(m_SkinPipeId);
    if (!pipe.IsValid())
        return;

    DescriptorSetDesc dsd{};
    dsd.layout = m_SkinLayout;
    dsd.transient = true;
    const DescriptorSetHandle ds = m_Device->CreateDescriptorSet(dsd);
    BindSkinSet(*m_Device, ds, in, m_FallbackCompressedDesc, m_FallbackCompressedWords);

    struct SkinPC
    {
        uint32 mode = 0u;
        uint32 dispatchIndex = 0u;
        uint32 count = 0u;
        uint32 pad0 = 0u;
    } pc{0u, dispatchIndex, vertexCount, 0u};

    cmd.SetPipeline(pipe);
    cmd.BindDescriptorSet(0u, ds, pipe);
    cmd.SetPushConstants(pc);
    cmd.Dispatch((vertexCount + 63u) / 64u, 1u, 1u);
}

void ClusterLODSoftwareRasterizer::RecordRefitSkinnedClusterBounds(CommandList& cmd, const ClusterLODSkinInputs& in,
                                                                    uint32 dispatchIndex, uint32 clusterCount)
{
    if (!m_Initialized || !m_Device || clusterCount == 0u)
        return;
    const PipelineHandle pipe = m_Device->GetOrCreateComputePipeline(m_SkinPipeId);
    if (!pipe.IsValid())
        return;

    DescriptorSetDesc dsd{};
    dsd.layout = m_SkinLayout;
    dsd.transient = true;
    const DescriptorSetHandle ds = m_Device->CreateDescriptorSet(dsd);
    BindSkinSet(*m_Device, ds, in, m_FallbackCompressedDesc, m_FallbackCompressedWords);

    struct SkinPC
    {
        uint32 mode = 1u;
        uint32 dispatchIndex = 0u;
        uint32 count = 0u;
        uint32 pad0 = 0u;
    } pc{1u, dispatchIndex, clusterCount, 0u};

    cmd.SetPipeline(pipe);
    cmd.BindDescriptorSet(0u, ds, pipe);
    cmd.SetPushConstants(pc);
    cmd.Dispatch(clusterCount, 1u, 1u);
}

} // namespace GameEngine::Engine::Renderer
