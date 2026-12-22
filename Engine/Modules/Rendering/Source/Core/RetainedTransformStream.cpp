#include "Rendering/Core/RetainedTransformStream.h"

#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/GPUScene.h"
#include "Rendering/Core/Pipeline/PipelineDescTranslator.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <string>

namespace GameEngine::Rendering
{

RetainedTransformRecordGPU PackRetainedTransformRecord(
    const uint32 headSlot, const uint32 spanCount, const Mathematics::Matrix4x4& transform,
    const Mathematics::Vector3& boundingCenter, const float boundingRadius, const uint32 sectorPacked0,
    const uint32 sectorPacked1, const uint32 flags)
{
    RetainedTransformRecordGPU record{};
    const float* m = transform.Data();
    // Mathematics::Matrix4x4 stores 4 columns contiguously (column c, row r => m[c * 4 + r]).
    record.row0[0] = m[0];
    record.row0[1] = m[4];
    record.row0[2] = m[8];
    record.row0[3] = m[12];
    record.row1[0] = m[1];
    record.row1[1] = m[5];
    record.row1[2] = m[9];
    record.row1[3] = m[13];
    record.row2[0] = m[2];
    record.row2[1] = m[6];
    record.row2[2] = m[10];
    record.row2[3] = m[14];

    record.boundingSphere[0] = boundingCenter.x;
    record.boundingSphere[1] = boundingCenter.y;
    record.boundingSphere[2] = boundingCenter.z;
    record.boundingSphere[3] = boundingRadius;
    record.sectorPacked0 = sectorPacked0;
    record.sectorPacked1 = sectorPacked1;

    const uint32 clampedHead = std::min(headSlot, kRetainedTransformMaxHeadSlot);
    const uint32 clampedSpan = std::clamp(spanCount, 1u, kRetainedTransformMaxSpan);
    record.slotAndSpan = clampedHead | ((clampedSpan - 1u) << 24u);
    record.flags = flags;
    return record;
}

RetainedTransformStream::~RetainedTransformStream()
{
    Shutdown();
}

void RetainedTransformStream::Shutdown()
{
    m_PipeId = {};
    m_Device = nullptr;
    m_Initialized = false;
}

void RetainedTransformStream::RequestPipelinesAhead() const
{
    if (m_Initialized && m_Device && m_PipeId.IsValid())
        m_Device->RequestComputePipeline(m_PipeId);
}

bool RetainedTransformStream::Initialize(IDevice& device)
{
    Shutdown();
    m_Device = &device;

    m_Layout = {};
    m_Layout.bindings = {
        {0u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
        {1u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
    };
    m_Layout.bindings[0].storageReadOnly = true;
    m_Layout.debugName = "RetainedTransformStream.Set0";

    ShaderPackage pkg{};
    std::string err;
    if (!LoadShaderPkg("Shaders/retained_transform_scatter.shaderpkg", device.PreferredShaderSource(), pkg, &err))
    {
        Shutdown();
        return false;
    }
    const auto cs = pkg.stageBytes.find("cs");
    if (cs == pkg.stageBytes.end() || cs->second.empty())
    {
        Shutdown();
        return false;
    }

    PipelineDesc pd{};
    pd.type = PipelineType::Compute;
    pd.computeShader = cs->second;
    pd.descriptorSetLayouts.push_back(m_Layout);
    pd.pushConstantSize = static_cast<uint32>(sizeof(RetainedTransformScatterPush));
    pd.pushConstantStagesMask = kShaderStageCompute;
    pd.debugName = "RetainedTransformScatter";
    m_PipeId = PipelineDescTranslator::InternCompute(device, pd);
    m_Initialized = m_PipeId.IsValid();
    if (!m_Initialized)
        Shutdown();
    return m_Initialized;
}

void RetainedTransformStream::RecordScatter(CommandList& cmd, const BufferHandle recordsBuf,
                                            const uint64 recordsOffset, const BufferHandle instancesBuf,
                                            const uint32 recordCount, const uint32 instanceCapacity)
{
    if (!m_Initialized || !m_Device || !recordsBuf.IsValid() || !instancesBuf.IsValid() ||
        recordCount == 0u || instanceCapacity == 0u)
        return;

    const PipelineHandle pipe = m_Device->GetOrCreateComputePipeline(m_PipeId);
    if (!pipe.IsValid())
        return;

    DescriptorSetDesc dsd{};
    dsd.layout = m_Layout;
    dsd.transient = true;
    const DescriptorSetHandle ds = m_Device->CreateDescriptorSet(dsd);
    if (!ds.IsValid())
        return;

    m_Device->UpdateStorageBufferBinding(ds, 0u, recordsBuf, recordsOffset,
                                         static_cast<uint64>(recordCount) * sizeof(RetainedTransformRecordGPU));
    m_Device->UpdateStorageBufferBinding(ds, 1u, instancesBuf, 0u,
                                         static_cast<uint64>(instanceCapacity) * sizeof(GPUInstance));

    const RetainedTransformScatterPush pc{recordCount, instanceCapacity, 0u, 0u};
    cmd.SetPipeline(pipe);
    cmd.BindDescriptorSet(0u, ds, pipe);
    cmd.SetPushConstants(pc);
    cmd.Dispatch((recordCount + 63u) / 64u, 1u, 1u);
}

bool RetainedTransformStream::DeclareScatterPass(RenderGraph::RGFrame& frame, RenderGraph::RGBuffer instancesBuf,
                                                 const std::span<const RetainedTransformRecordGPU> records,
                                                 const uint32 instanceCapacity, const char* passName,
                                                 const int32 phase)
{
    if (!m_Initialized || !instancesBuf.IsValid() || records.empty() || instanceCapacity == 0u)
        return false;

    const size_t bytes = records.size() * sizeof(RetainedTransformRecordGPU);
    const RenderGraph::RGUploadRing::Alloc upload = frame.AllocUpload(bytes);
    if (!upload.Valid())
        return false;
    std::memcpy(upload.Ptr, records.data(), bytes);

    const uint32 recordCount = static_cast<uint32>(records.size());
    const RenderGraph::RGPass pass = frame.AddComputePass(
        passName, phase,
        [this, instancesBuf](RenderGraph::RGPassBuilder& p)
        {
            p.UsePipeline(m_PipeId);
            p.Read(instancesBuf, RenderGraph::RGBufferRead::Storage);
            p.Write(instancesBuf, RenderGraph::RGBufferWrite::Storage);
        },
        [this, instancesBuf, upload, recordCount, instanceCapacity](RenderGraph::RGContext& ctx)
        {
            if (!ctx.Cmd)
                return;
            RecordScatter(*ctx.Cmd, upload.Buffer, upload.Offset, ctx.GetBuffer(instancesBuf), recordCount,
                          instanceCapacity);
        });
    return pass.IsValid();
}

} // namespace GameEngine::Rendering
