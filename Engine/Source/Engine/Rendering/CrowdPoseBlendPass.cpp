#include "Engine/Rendering/CrowdPoseBlendPass.h"

#include "Engine/Rendering/GPUAnimationDataStore.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Pipeline/PipelineDescTranslator.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"

#include <cstring>
#include <string>

namespace GameEngine::Engine::Renderer
{

using namespace GameEngine::Rendering;

CrowdPoseBlendPass::~CrowdPoseBlendPass()
{
    Shutdown();
}

void CrowdPoseBlendPass::Shutdown()
{
    m_PipelineId = {};
    m_Layout = {};
    m_Device = nullptr;
    m_Initialized = false;
}

bool CrowdPoseBlendPass::Initialize(IDevice& device)
{
    Shutdown();
    m_Device = &device;

    constexpr uint32 kStorageBindingCount = 7u;
    constexpr uint32 kBonePaletteBinding = 5u;
    m_Layout = {};
    m_Layout.debugName = "CrowdPoseBlend.Set0";
    m_Layout.bindings.reserve(kStorageBindingCount);
    for (uint32 i = 0u; i < kStorageBindingCount; ++i)
    {
        DescriptorBinding b{};
        b.binding = i;
        b.type = DescriptorType::StorageBuffer;
        b.count = 1u;
        b.shaderStages = kShaderStageCompute;
        b.storageReadOnly = (i != kBonePaletteBinding);
        m_Layout.bindings.push_back(b);
    }

    ShaderPackage pkg{};
    std::string err;
    if (!LoadShaderPkg("Shaders/anim_crowd_pose_blend.shaderpkg", device.PreferredShaderSource(), pkg, &err))
    {
        Shutdown();
        return false;
    }
    const auto csIt = pkg.stageBytes.find("cs");
    if (csIt == pkg.stageBytes.end() || csIt->second.empty())
    {
        Shutdown();
        return false;
    }

    PipelineDesc pd{};
    pd.type = PipelineType::Compute;
    pd.computeShader = csIt->second;
    pd.descriptorSetLayouts.push_back(m_Layout);
    pd.pushConstantSize = static_cast<uint32>(sizeof(CrowdBlendPushConstants));
    pd.pushConstantStagesMask = kShaderStageCompute;
    pd.debugName = "AnimCrowdPoseBlend";
    m_PipelineId = PipelineDescTranslator::InternCompute(device, pd);
    m_Initialized = m_PipelineId.IsValid();
    if (!m_Initialized)
        Shutdown();
    return m_Initialized;
}

bool CrowdPoseBlendPass::Declare(RenderGraph::RGFrame& frame,
                                 const std::span<const GPUCrowdBlendInstance> instances,
                                 const RenderGraph::RGBuffer atlas,
                                 const RenderGraph::RGBuffer runtimeVisible)
{
    if (!m_Initialized || !m_Device || !m_DataStore || !atlas.IsValid() || instances.empty())
        return false;

    const size_t bytes = instances.size() * sizeof(GPUCrowdBlendInstance);
    const RenderGraph::RGUploadRing::Alloc upload = frame.AllocUpload(bytes);
    if (!upload.Valid())
        return false;
    std::memcpy(upload.Ptr, instances.data(), bytes);

    const uint32 instanceCount = static_cast<uint32>(instances.size());
    const bool gate = m_GateEnabled && runtimeVisible.IsValid();
    const uint32 cap = gate ? m_RuntimeVisibleCap : 0u;

    const RenderGraph::RGPass pass = frame.AddPass(
        "AnimCrowdPoseBlend",
        static_cast<int32_t>(PassPhase::kEarlySetup),
        [this, atlas, runtimeVisible, gate](RenderGraph::RGPassBuilder& builder)
        {
            builder.UsePipeline(m_PipelineId);
            builder.Write(atlas, RenderGraph::RGBufferWrite::Storage);
            if (gate)
                builder.Read(runtimeVisible, RenderGraph::RGBufferRead::Storage);
        },
        [this, atlas, runtimeVisible, gate, upload, instanceCount, cap](RenderGraph::RGContext& ctx)
        {
            if (!ctx.Cmd || !m_DataStore)
                return;

            const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(m_PipelineId);
            const BufferHandle skelHdrs = m_DataStore->GetSkeletonHeaderBuffer();
            const BufferHandle skelData = m_DataStore->GetSkeletonDataBuffer();
            const BufferHandle clipHdrs = m_DataStore->GetClipHeaderBuffer();
            const BufferHandle clipData = m_DataStore->GetClipDataBuffer();
            const BufferHandle atlasBuf = ctx.GetBuffer(atlas);
            const BufferHandle visBuf = gate ? ctx.GetBuffer(runtimeVisible) : BufferHandle{};
            if (!pipe.IsValid() || !skelHdrs.IsValid() || !skelData.IsValid() ||
                !clipHdrs.IsValid() || !clipData.IsValid() || !atlasBuf.IsValid())
                return;

            DescriptorSetDesc dsDesc{};
            dsDesc.layout = m_Layout;
            dsDesc.transient = true;
            dsDesc.debugName = "AnimCrowdPoseBlend.DS0";
            const DescriptorSetHandle ds = m_Device->CreateDescriptorSet(dsDesc);
            if (!ds.IsValid())
                return;

            m_Device->UpdateStorageBufferBinding(ds, 0u, skelHdrs, 0u, m_DataStore->GetSkeletonHeaderUsedBytes());
            m_Device->UpdateStorageBufferBinding(ds, 1u, skelData, 0u, m_DataStore->GetSkeletonDataUsedBytes());
            m_Device->UpdateStorageBufferBinding(ds, 2u, clipHdrs, 0u, m_DataStore->GetClipHeaderUsedBytes());
            m_Device->UpdateStorageBufferBinding(ds, 3u, clipData, 0u, m_DataStore->GetClipDataUsedBytes());
            m_Device->UpdateStorageBufferBinding(ds, 4u, upload.Buffer, upload.Offset,
                                                 static_cast<uint64>(instanceCount) * sizeof(GPUCrowdBlendInstance));
            m_Device->UpdateStorageBufferBinding(ds, 5u, atlasBuf, 0u, 0u);
            m_Device->UpdateStorageBufferBinding(ds, 6u, visBuf.IsValid() ? visBuf : upload.Buffer,
                                                 visBuf.IsValid() ? 0u : upload.Offset, 0u);

            const CrowdBlendPushConstants pc{instanceCount, visBuf.IsValid() ? 1u : 0u, cap, 0u};
            ctx.Cmd->SetPipeline(pipe);
            ctx.Cmd->BindDescriptorSet(0u, ds, pipe);
            ctx.Cmd->SetPushConstants(pc);
            ctx.Cmd->Dispatch(instanceCount, 1u, 1u);
        });
    return pass.IsValid();
}

} // namespace GameEngine::Engine::Renderer
