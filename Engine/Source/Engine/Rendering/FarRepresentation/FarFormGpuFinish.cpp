#include "FarFormGpuFinish.h"

#include "Engine/Rendering/ViewReadbackUtils.h"
#include "Logger/Logger.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Pipeline/PipelineTypes.h"
#include "Rendering/Materials/Shader/ShaderLayoutShape.h"
#include "Rendering/Materials/Shader/ShaderMeta.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"

#include <algorithm>
#include <cstring>
#include <span>

namespace GameEngine::Engine::Renderer
{

namespace
{

namespace RG = ::GameEngine::Rendering::RenderGraph;
using ::GameEngine::Rendering::BufferDesc;
using ::GameEngine::Rendering::BufferReadbackResult;
using ::GameEngine::Rendering::BufferUsage;
using ::GameEngine::Rendering::ComputePipelineDesc;
using ::GameEngine::Rendering::ComputePipelineId;
using ::GameEngine::Rendering::DescriptorBinding;
using ::GameEngine::Rendering::DescriptorSetHandle;
using ::GameEngine::Rendering::DescriptorSetLayoutDesc;
using ::GameEngine::Rendering::DescriptorType;
using ::GameEngine::Rendering::DescriptorWrite;
using ::GameEngine::Rendering::GraphicsAPI;
using ::GameEngine::Rendering::IDevice;
using ::GameEngine::Rendering::PipelineBuildState;
using ::GameEngine::Rendering::PipelineHandle;
using ::GameEngine::Rendering::PipelineType;
using ::GameEngine::Rendering::SamplerDesc;
using ::GameEngine::Rendering::ShaderPackage;
using ::GameEngine::Rendering::TextureDesc;
using ::GameEngine::Rendering::TextureFormat;
using ::GameEngine::Rendering::TextureHandle;
using ::GameEngine::Rendering::TextureUsage;
using ::GameEngine::Rendering::TextureViewHandle;
using ::GameEngine::Rendering::TryGetSet0BindingByName;

enum KernelIndex : size_t
{
    kKernelResolve = 0,
    kKernelDilateJfa = 1,
    kKernelDilateApply = 2,
    kKernelMip = 3,
    kKernelBcenc = 4,
};

struct ResolvePC
{
    uint32 frameCount;
    uint32 frameW;
    uint32 frameH;
    uint32 row;
};

struct DilateJfaPC
{
    uint32 atlasW;
    uint32 atlasH;
    uint32 frameW;
    uint32 frameH;
    uint32 step;
};

struct DilateApplyPC
{
    uint32 atlasW;
    uint32 atlasH;
    uint32 frameW;
    uint32 frameH;
};

struct MipPC
{
    uint32 dstW;
    uint32 dstH;
};

struct BcencPC
{
    uint32 mode;
    uint32 blocksX;
    uint32 blocksY;
    uint32 wordOffset;
    uint32 texW;
    uint32 texH;
};

struct BindingSpec
{
    const char* Name;
    uint32 Fallback;
    DescriptorType Type;
    TextureFormat StorageFormat;
    bool StorageReadOnly;
};

bool LoadKernel(IDevice* device, const char* pkgPath, const char* debugName, std::span<const BindingSpec> specs,
                uint32_t pushConstantBytes, ComputePipelineId& outPipe, DescriptorSetLayoutDesc& outLayout,
                Vector<uint32>& outBindings)
{
    ShaderPackage pkg{};
    std::string err;
    if (!LoadShaderPkg(pkgPath, device->PreferredShaderSource(), pkg, &err))
    {
        Logger::Log::Info("FarFormGpuFinish: {} unavailable ({}); using CPU finish", pkgPath, err);
        return false;
    }
    const auto itCs = pkg.stageBytes.find("cs");
    if (itCs == pkg.stageBytes.end() || itCs->second.empty())
    {
        Logger::Log::Warning("FarFormGpuFinish: {} missing cs stage; using CPU finish", pkgPath);
        return false;
    }

    outBindings.clear();
    outBindings.reserve(specs.size());
    outLayout = DescriptorSetLayoutDesc{};
    outLayout.debugName = debugName;
    for (const BindingSpec& spec : specs)
    {
        uint32_t binding = spec.Fallback;
        DescriptorType reflectedType{};
        TryGetSet0BindingByName(pkg.meta, spec.Name, binding, reflectedType);
        outBindings.push_back(binding);

        DescriptorBinding b{};
        b.binding = binding;
        b.count = 1u;
        b.type = spec.Type;
        b.shaderStages = Rendering::kShaderStageCompute;
        if (spec.Type == DescriptorType::StorageImage)
        {
            b.storageTexelFormat = static_cast<uint32_t>(spec.StorageFormat);
            b.storageReadOnly = spec.StorageReadOnly;
        }
        outLayout.bindings.push_back(b);
    }
    ApplyMetaImageShapeToLayout(pkg.meta, outLayout);

    ComputePipelineDesc desc{};
    desc.ComputeShader = std::make_shared<const std::vector<uint8_t>>(itCs->second);
    desc.DescriptorSetLayouts.push_back(device->InternDescriptorSetLayout(outLayout));
    desc.PushConstants.Size = pushConstantBytes;
    desc.PushConstants.StageMask = Rendering::kShaderStageCompute;
    desc.DebugName = debugName;
    outPipe = device->InternComputePipeline(std::move(desc));
    return outPipe.IsValid();
}

TextureDesc AtlasTextureDesc(uint32 width, uint32 height, uint32 mipLevels, TextureFormat format, const char* debugName)
{
    TextureDesc desc{};
    desc.width = width;
    desc.height = height;
    desc.depth = 1u;
    desc.mipLevels = mipLevels;
    desc.arrayLayers = 1u;
    desc.sampleCount = 1u;
    desc.format = static_cast<uint32_t>(format);
    desc.usage = static_cast<uint32_t>(TextureUsage::UnorderedAccess | TextureUsage::ShaderResource);
    desc.debugName = debugName;
    return desc;
}

BufferDesc FlagsBufferDesc(uint32 frameCount)
{
    BufferDesc desc{};
    desc.size = static_cast<size_t>(frameCount) * frameCount * sizeof(uint32);
    desc.usage = static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::TransferDst | BufferUsage::TransferSrc);
    desc.debugName = "FarBake.Flags";
    return desc;
}

template <typename PC>
void DispatchKernel(RG::RGContext& ctx, ComputePipelineId pipelineId, const DescriptorSetLayoutDesc& layout,
                    std::span<const DescriptorWrite> writes, const PC& pc, uint32 groupsX, uint32 groupsY,
                    const char* setDebugName)
{
    IDevice* dev = ctx.GetDevice();
    Rendering::CommandList* cl = ctx.Cmd;
    if (!dev || !cl)
        return;
    const DescriptorSetHandle ds = dev->GetOrCreateDescriptorSet(layout, writes, setDebugName);
    const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(pipelineId);
    if (!ds.IsValid() || !pipe.IsValid())
        return;
    cl->SetPipeline(pipe);
    cl->BindDescriptorSet(0u, ds, pipe);
    cl->SetPushConstants(pc);
    cl->Dispatch(groupsX, groupsY, 1u);
}

uint32 GroupCount(uint32 extent)
{
    return (extent + 7u) / 8u;
}

} // namespace

FarFormGpuFinish::~FarFormGpuFinish()
{
    ResetDeviceResources();
}

void FarFormGpuFinish::ResetDeviceResources()
{
    if (m_Device && m_PointSampler.IsValid())
        m_Device->DestroySampler(m_PointSampler);
    m_PointSampler = {};
    for (Kernel& k : m_Kernels)
        k = {};
    m_InitAttempted = false;
    m_Available = false;
}

bool FarFormGpuFinish::EnsureInitialized(IDevice* device)
{
    if (!device)
        return false;
    const uint64_t rebuildGen = device->GetDeviceRebuildGeneration();
    if (m_Device != device || m_DeviceRebuildGen != rebuildGen)
    {
        ResetDeviceResources();
        m_Device = device;
        m_DeviceRebuildGen = rebuildGen;
    }
    if (m_InitAttempted)
        return m_Available;
    m_InitAttempted = true;

    if (device->GetAPI() == GraphicsAPI::WebGPU)
        return false;

    m_PointSampler = device->CreateSampler(SamplerDesc::PointClamp("FarFormGpuFinish.PointClamp"));
    if (!m_PointSampler.IsValid())
        return false;

    static constexpr std::array<BindingSpec, 8> kResolveSpecs = {{
        {"uCapColor", 0u, DescriptorType::CombinedImageSampler, TextureFormat::Unknown, false},
        {"uCapNormalDepth", 1u, DescriptorType::CombinedImageSampler, TextureFormat::Unknown, false},
        {"uCapSurface", 2u, DescriptorType::CombinedImageSampler, TextureFormat::Unknown, false},
        {"uRawA", 3u, DescriptorType::StorageImage, TextureFormat::R16G16B16A16_FLOAT, false},
        {"uRawB", 4u, DescriptorType::StorageImage, TextureFormat::R16G16B16A16_FLOAT, false},
        {"uRawC", 5u, DescriptorType::StorageImage, TextureFormat::R16G16B16A16_FLOAT, false},
        {"uSeed", 6u, DescriptorType::StorageImage, TextureFormat::R32_UINT, false},
        {"FrameFlags", 7u, DescriptorType::StorageBuffer, TextureFormat::Unknown, false},
    }};
    static constexpr std::array<BindingSpec, 2> kJfaSpecs = {{
        {"uSeedSrc", 0u, DescriptorType::StorageImage, TextureFormat::R32_UINT, true},
        {"uSeedDst", 1u, DescriptorType::StorageImage, TextureFormat::R32_UINT, false},
    }};
    static constexpr std::array<BindingSpec, 7> kApplySpecs = {{
        {"uSeed", 0u, DescriptorType::StorageImage, TextureFormat::R32_UINT, true},
        {"uRawA", 1u, DescriptorType::StorageImage, TextureFormat::R16G16B16A16_FLOAT, true},
        {"uRawB", 2u, DescriptorType::StorageImage, TextureFormat::R16G16B16A16_FLOAT, true},
        {"uRawC", 3u, DescriptorType::StorageImage, TextureFormat::R16G16B16A16_FLOAT, true},
        {"uPyrA", 4u, DescriptorType::StorageImage, TextureFormat::R16G16B16A16_FLOAT, false},
        {"uPyrB", 5u, DescriptorType::StorageImage, TextureFormat::R16G16B16A16_FLOAT, false},
        {"uPyrC", 6u, DescriptorType::StorageImage, TextureFormat::R16G16B16A16_FLOAT, false},
    }};
    static constexpr std::array<BindingSpec, 6> kMipSpecs = {{
        {"uSrcA", 0u, DescriptorType::StorageImage, TextureFormat::R16G16B16A16_FLOAT, true},
        {"uSrcB", 1u, DescriptorType::StorageImage, TextureFormat::R16G16B16A16_FLOAT, true},
        {"uSrcC", 2u, DescriptorType::StorageImage, TextureFormat::R16G16B16A16_FLOAT, true},
        {"uDstA", 3u, DescriptorType::StorageImage, TextureFormat::R16G16B16A16_FLOAT, false},
        {"uDstB", 4u, DescriptorType::StorageImage, TextureFormat::R16G16B16A16_FLOAT, false},
        {"uDstC", 5u, DescriptorType::StorageImage, TextureFormat::R16G16B16A16_FLOAT, false},
    }};
    static constexpr std::array<BindingSpec, 4> kBcencSpecs = {{
        {"uSrcA", 0u, DescriptorType::StorageImage, TextureFormat::R16G16B16A16_FLOAT, true},
        {"uSrcB", 1u, DescriptorType::StorageImage, TextureFormat::R16G16B16A16_FLOAT, true},
        {"uSrcC", 2u, DescriptorType::StorageImage, TextureFormat::R16G16B16A16_FLOAT, true},
        {"OutBlocks", 3u, DescriptorType::StorageBuffer, TextureFormat::Unknown, false},
    }};

    bool ok = true;
    ok &= LoadKernel(device, "Shaders/far_resolve.shaderpkg", "FarBake.Resolve", kResolveSpecs, sizeof(ResolvePC),
                     m_Kernels[kKernelResolve].Pipeline, m_Kernels[kKernelResolve].SetLayout,
                     m_Kernels[kKernelResolve].Bindings);
    ok &= LoadKernel(device, "Shaders/far_dilate_jfa.shaderpkg", "FarBake.DilateJfa", kJfaSpecs, sizeof(DilateJfaPC),
                     m_Kernels[kKernelDilateJfa].Pipeline, m_Kernels[kKernelDilateJfa].SetLayout,
                     m_Kernels[kKernelDilateJfa].Bindings);
    ok &= LoadKernel(device, "Shaders/far_dilate_apply.shaderpkg", "FarBake.DilateApply", kApplySpecs,
                     sizeof(DilateApplyPC), m_Kernels[kKernelDilateApply].Pipeline,
                     m_Kernels[kKernelDilateApply].SetLayout, m_Kernels[kKernelDilateApply].Bindings);
    ok &= LoadKernel(device, "Shaders/far_mip.shaderpkg", "FarBake.Mip", kMipSpecs, sizeof(MipPC),
                     m_Kernels[kKernelMip].Pipeline, m_Kernels[kKernelMip].SetLayout, m_Kernels[kKernelMip].Bindings);
    ok &= LoadKernel(device, "Shaders/far_bcenc.shaderpkg", "FarBake.Bcenc", kBcencSpecs, sizeof(BcencPC),
                     m_Kernels[kKernelBcenc].Pipeline, m_Kernels[kKernelBcenc].SetLayout,
                     m_Kernels[kKernelBcenc].Bindings);
    m_Available = ok;
    return m_Available;
}

bool FarFormGpuFinish::IsAvailable(IDevice* device)
{
    return EnsureInitialized(device);
}

bool FarFormGpuFinish::ArePipelinesReady(IDevice* device)
{
    if (!EnsureInitialized(device))
        return false;
    bool allWarm = true;
    for (const Kernel& kernel : m_Kernels)
    {
        const PipelineBuildState state = device->RequestComputePipeline(kernel.Pipeline);
        if (state == PipelineBuildState::Failed)
        {
            m_Available = false;
            return false;
        }
        if (state != PipelineBuildState::Warm)
            allWarm = false;
    }
    return allWarm;
}

bool FarFormGpuFinish::DeclareStripResolve(RG::RGFrame& frame, const FarFormLayout& layout, uint32 row,
                                           const FarCaptureTargets& targets)
{
    if (!m_Available || !targets.IsValid())
        return false;
    const uint32 frameW = layout.EffectiveFrameWidth();
    const uint32 frameH = layout.EffectiveFrameHeight();
    const uint32 atlasW = layout.FrameCount * frameW;
    const uint32 atlasH = layout.FrameCount * frameH;

    const RG::RGTexture rawA =
        frame.ImportPersistentTexture("FarBake.RawA", AtlasTextureDesc(atlasW, atlasH, 1u, TextureFormat::R16G16B16A16_FLOAT, "FarBake.RawA"));
    const RG::RGTexture rawB =
        frame.ImportPersistentTexture("FarBake.RawB", AtlasTextureDesc(atlasW, atlasH, 1u, TextureFormat::R16G16B16A16_FLOAT, "FarBake.RawB"));
    const RG::RGTexture rawC =
        frame.ImportPersistentTexture("FarBake.RawC", AtlasTextureDesc(atlasW, atlasH, 1u, TextureFormat::R16G16B16A16_FLOAT, "FarBake.RawC"));
    const RG::RGTexture seed0 =
        frame.ImportPersistentTexture("FarBake.Seed0", AtlasTextureDesc(atlasW, atlasH, 1u, TextureFormat::R32_UINT, "FarBake.Seed0"));

    bool flagsNeedsZeroInit = false;
    const RG::RGBuffer flags = frame.ImportPersistentBuffer("FarBake.Flags", FlagsBufferDesc(layout.FrameCount), &flagsNeedsZeroInit);
    if (!rawA.IsValid() || !rawB.IsValid() || !rawC.IsValid() || !seed0.IsValid() || !flags.IsValid())
        return false;

    if (row == 0u || flagsNeedsZeroInit)
        frame.AddBufferZeroInit(flags, "FarBake.ClearFlags");

    const Kernel& k = m_Kernels[kKernelResolve];
    const uint32 flagsBytes = layout.FrameCount * layout.FrameCount * sizeof(uint32);
    frame.AddComputePass(
        "FarBake.Resolve", Rendering::PassPhase::kEarlySetup,
        [&](RG::RGPassBuilder& p)
        {
            p.UsePipeline(k.Pipeline);
            p.Read(targets.Color, RG::RGTextureRead::Sampled);
            p.Read(targets.NormalDepth, RG::RGTextureRead::Sampled);
            p.Read(targets.Surface, RG::RGTextureRead::Sampled);
            p.Write(rawA, RG::RGTextureWrite::Storage);
            p.Write(rawB, RG::RGTextureWrite::Storage);
            p.Write(rawC, RG::RGTextureWrite::Storage);
            p.Write(seed0, RG::RGTextureWrite::Storage);
            p.Write(flags, RG::RGBufferWrite::Storage);
            p.PreventCulling();
        },
        [this, targets, rawA, rawB, rawC, seed0, flags, flagsBytes, layout, frameW, frameH, atlasW, row](RG::RGContext& ctx)
        {
            const TextureHandle capC = ctx.GetTexture(targets.Color);
            const TextureHandle capND = ctx.GetTexture(targets.NormalDepth);
            const TextureHandle capS = ctx.GetTexture(targets.Surface);
            const TextureViewHandle vRawA = ctx.GetOrCreatePooledMipView(rawA, 0u);
            const TextureViewHandle vRawB = ctx.GetOrCreatePooledMipView(rawB, 0u);
            const TextureViewHandle vRawC = ctx.GetOrCreatePooledMipView(rawC, 0u);
            const TextureViewHandle vSeed = ctx.GetOrCreatePooledMipView(seed0, 0u);
            const Rendering::BufferHandle bufFlags = ctx.GetBuffer(flags);
            if (!capC.IsValid() || !capND.IsValid() || !capS.IsValid() || !vRawA.IsValid() || !vRawB.IsValid() ||
                !vRawC.IsValid() || !vSeed.IsValid() || !bufFlags.IsValid())
                return;
            const auto& b = m_Kernels[kKernelResolve].Bindings;
            const DescriptorWrite writes[] = {
                {.Binding = b[0], .Type = DescriptorType::CombinedImageSampler, .Texture = capC, .Sampler = m_PointSampler},
                {.Binding = b[1], .Type = DescriptorType::CombinedImageSampler, .Texture = capND, .Sampler = m_PointSampler},
                {.Binding = b[2], .Type = DescriptorType::CombinedImageSampler, .Texture = capS, .Sampler = m_PointSampler},
                {.Binding = b[3], .Type = DescriptorType::StorageImage, .View = vRawA},
                {.Binding = b[4], .Type = DescriptorType::StorageImage, .View = vRawB},
                {.Binding = b[5], .Type = DescriptorType::StorageImage, .View = vRawC},
                {.Binding = b[6], .Type = DescriptorType::StorageImage, .View = vSeed},
                {.Binding = b[7], .Type = DescriptorType::StorageBuffer, .Buffer = bufFlags, .Offset = 0u, .Range = flagsBytes},
            };
            const ResolvePC pc{layout.FrameCount, frameW, frameH, row};
            DispatchKernel(ctx, m_Kernels[kKernelResolve].Pipeline, m_Kernels[kKernelResolve].SetLayout, writes, pc,
                           GroupCount(atlasW), GroupCount(frameH), "FarBake.Resolve.Set0");
        });
    return true;
}

bool FarFormGpuFinish::DeclareFinishEncode(IDevice* device, RG::RGFrame& frame, const FarFormLayout& layout,
                                           FarGpuFinishTickets& outTickets)
{
    if (!m_Available || !device)
        return false;
    const uint32 frameW = layout.EffectiveFrameWidth();
    const uint32 frameH = layout.EffectiveFrameHeight();
    const uint32 atlasW = layout.FrameCount * frameW;
    const uint32 atlasH = layout.FrameCount * frameH;
    const uint32 mips = layout.MipCount;

    const RG::RGTexture rawA =
        frame.ImportPersistentTexture("FarBake.RawA", AtlasTextureDesc(atlasW, atlasH, 1u, TextureFormat::R16G16B16A16_FLOAT, "FarBake.RawA"));
    const RG::RGTexture rawB =
        frame.ImportPersistentTexture("FarBake.RawB", AtlasTextureDesc(atlasW, atlasH, 1u, TextureFormat::R16G16B16A16_FLOAT, "FarBake.RawB"));
    const RG::RGTexture rawC =
        frame.ImportPersistentTexture("FarBake.RawC", AtlasTextureDesc(atlasW, atlasH, 1u, TextureFormat::R16G16B16A16_FLOAT, "FarBake.RawC"));
    const RG::RGTexture seed0 =
        frame.ImportPersistentTexture("FarBake.Seed0", AtlasTextureDesc(atlasW, atlasH, 1u, TextureFormat::R32_UINT, "FarBake.Seed0"));
    const RG::RGTexture seed1 =
        frame.ImportPersistentTexture("FarBake.Seed1", AtlasTextureDesc(atlasW, atlasH, 1u, TextureFormat::R32_UINT, "FarBake.Seed1"));
    const RG::RGTexture pyrA =
        frame.ImportPersistentTexture("FarBake.PyrA", AtlasTextureDesc(atlasW, atlasH, mips, TextureFormat::R16G16B16A16_FLOAT, "FarBake.PyrA"));
    const RG::RGTexture pyrB =
        frame.ImportPersistentTexture("FarBake.PyrB", AtlasTextureDesc(atlasW, atlasH, mips, TextureFormat::R16G16B16A16_FLOAT, "FarBake.PyrB"));
    const RG::RGTexture pyrC =
        frame.ImportPersistentTexture("FarBake.PyrC", AtlasTextureDesc(atlasW, atlasH, mips, TextureFormat::R16G16B16A16_FLOAT, "FarBake.PyrC"));
    const RG::RGBuffer flags = frame.ImportPersistentBuffer("FarBake.Flags", FlagsBufferDesc(layout.FrameCount));

    if (!rawA.IsValid() || !rawB.IsValid() || !rawC.IsValid() || !seed0.IsValid() || !seed1.IsValid() ||
        !pyrA.IsValid() || !pyrB.IsValid() || !pyrC.IsValid() || !flags.IsValid())
        return false;

    outTickets = {};
    outTickets.Map0WordOffsets.resize(mips);
    outTickets.Map1WordOffsets.resize(mips);
    outTickets.Map2WordOffsets.resize(mips);
    outTickets.Map3WordOffsets.resize(mips);
    outTickets.Map0Bytes.resize(mips);
    outTickets.Map1Bytes.resize(mips);
    outTickets.Map2Bytes.resize(mips);
    outTickets.Map3Bytes.resize(mips);

    uint32 totalWords = 0u;
    for (uint32 mip = 0u; mip < mips; ++mip)
    {
        const uint32 w = std::max(1u, atlasW >> mip);
        const uint32 h = std::max(1u, atlasH >> mip);
        const uint32 bx = std::max(1u, (w + 3u) / 4u);
        const uint32 by = std::max(1u, (h + 3u) / 4u);
        const uint32 bc16Bytes = bx * by * 16u;
        const uint32 bc8Bytes = bx * by * 8u;
        const uint32 bc16Words = bc16Bytes / sizeof(uint32);
        const uint32 bc8Words = bc8Bytes / sizeof(uint32);

        outTickets.Map0WordOffsets[mip] = totalWords;
        outTickets.Map0Bytes[mip] = bc16Bytes;
        totalWords += bc16Words;

        outTickets.Map1WordOffsets[mip] = totalWords;
        outTickets.Map1Bytes[mip] = bc16Bytes;
        totalWords += bc16Words;

        outTickets.Map2WordOffsets[mip] = totalWords;
        outTickets.Map2Bytes[mip] = bc16Bytes;
        totalWords += bc16Words;

        outTickets.Map3WordOffsets[mip] = totalWords;
        outTickets.Map3Bytes[mip] = bc8Bytes;
        totalWords += bc8Words;
    }

    const size_t totalBytes = static_cast<size_t>(totalWords) * sizeof(uint32);
    BufferDesc outDesc{};
    outDesc.size = totalBytes;
    outDesc.usage = static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::TransferSrc);
    outDesc.debugName = "FarBake.OutBlocks";
    const RG::RGBuffer outBlocks = frame.CreateBuffer("FarBake.OutBlocks", outDesc);
    if (!outBlocks.IsValid())
        return false;

    const uint32 maxTileDim = std::max(frameW, frameH);
    uint32 step = 1u;
    while ((step << 1u) < maxTileDim)
        step <<= 1u;
    bool seedInOne = false;
    while (step >= 1u)
    {
        const RG::RGTexture srcSeed = seedInOne ? seed1 : seed0;
        const RG::RGTexture dstSeed = seedInOne ? seed0 : seed1;
        const uint32 currentStep = step;
        frame.AddComputePass(
            "FarBake.DilateJfa", Rendering::PassPhase::kEarlySetup,
            [this, srcSeed, dstSeed](RG::RGPassBuilder& p)
            {
                p.UsePipeline(m_Kernels[kKernelDilateJfa].Pipeline);
                p.Read(srcSeed, RG::RGTextureRead::Storage);
                p.Write(dstSeed, RG::RGTextureWrite::Storage);
            },
            [this, srcSeed, dstSeed, atlasW, atlasH, frameW, frameH, currentStep](RG::RGContext& ctx)
            {
                const TextureViewHandle vSrc = ctx.GetOrCreatePooledMipView(srcSeed, 0u);
                const TextureViewHandle vDst = ctx.GetOrCreatePooledMipView(dstSeed, 0u);
                if (!vSrc.IsValid() || !vDst.IsValid())
                    return;
                const auto& b = m_Kernels[kKernelDilateJfa].Bindings;
                const DescriptorWrite writes[] = {
                    {.Binding = b[0], .Type = DescriptorType::StorageImage, .View = vSrc},
                    {.Binding = b[1], .Type = DescriptorType::StorageImage, .View = vDst},
                };
                const DilateJfaPC pc{atlasW, atlasH, frameW, frameH, currentStep};
                DispatchKernel(ctx, m_Kernels[kKernelDilateJfa].Pipeline, m_Kernels[kKernelDilateJfa].SetLayout,
                               writes, pc, GroupCount(atlasW), GroupCount(atlasH), "FarBake.DilateJfa.Set0");
            });
        seedInOne = !seedInOne;
        if (step == 1u)
            break;
        step >>= 1u;
    }

    const RG::RGTexture finalSeed = seedInOne ? seed1 : seed0;
    frame.AddComputePass(
        "FarBake.DilateApply", Rendering::PassPhase::kEarlySetup,
        [this, finalSeed, rawA, rawB, rawC, pyrA, pyrB, pyrC](RG::RGPassBuilder& p)
        {
            p.UsePipeline(m_Kernels[kKernelDilateApply].Pipeline);
            p.Read(finalSeed, RG::RGTextureRead::Storage);
            p.Read(rawA, RG::RGTextureRead::Storage);
            p.Read(rawB, RG::RGTextureRead::Storage);
            p.Read(rawC, RG::RGTextureRead::Storage);
            p.Write(pyrA, RG::RGTextureWrite::Storage, RG::RGRange{.BaseMip = 0u, .MipCount = 1u});
            p.Write(pyrB, RG::RGTextureWrite::Storage, RG::RGRange{.BaseMip = 0u, .MipCount = 1u});
            p.Write(pyrC, RG::RGTextureWrite::Storage, RG::RGRange{.BaseMip = 0u, .MipCount = 1u});
        },
        [this, finalSeed, rawA, rawB, rawC, pyrA, pyrB, pyrC, atlasW, atlasH, frameW, frameH](RG::RGContext& ctx)
        {
            const TextureViewHandle vSeed = ctx.GetOrCreatePooledMipView(finalSeed, 0u);
            const TextureViewHandle vRawA = ctx.GetOrCreatePooledMipView(rawA, 0u);
            const TextureViewHandle vRawB = ctx.GetOrCreatePooledMipView(rawB, 0u);
            const TextureViewHandle vRawC = ctx.GetOrCreatePooledMipView(rawC, 0u);
            const TextureViewHandle vPyrA = ctx.GetOrCreatePooledMipView(pyrA, 0u);
            const TextureViewHandle vPyrB = ctx.GetOrCreatePooledMipView(pyrB, 0u);
            const TextureViewHandle vPyrC = ctx.GetOrCreatePooledMipView(pyrC, 0u);
            if (!vSeed.IsValid() || !vRawA.IsValid() || !vRawB.IsValid() || !vRawC.IsValid() || !vPyrA.IsValid() ||
                !vPyrB.IsValid() || !vPyrC.IsValid())
                return;
            const auto& b = m_Kernels[kKernelDilateApply].Bindings;
            const DescriptorWrite writes[] = {
                {.Binding = b[0], .Type = DescriptorType::StorageImage, .View = vSeed},
                {.Binding = b[1], .Type = DescriptorType::StorageImage, .View = vRawA},
                {.Binding = b[2], .Type = DescriptorType::StorageImage, .View = vRawB},
                {.Binding = b[3], .Type = DescriptorType::StorageImage, .View = vRawC},
                {.Binding = b[4], .Type = DescriptorType::StorageImage, .View = vPyrA},
                {.Binding = b[5], .Type = DescriptorType::StorageImage, .View = vPyrB},
                {.Binding = b[6], .Type = DescriptorType::StorageImage, .View = vPyrC},
            };
            const DilateApplyPC pc{atlasW, atlasH, frameW, frameH};
            DispatchKernel(ctx, m_Kernels[kKernelDilateApply].Pipeline, m_Kernels[kKernelDilateApply].SetLayout,
                           writes, pc, GroupCount(atlasW), GroupCount(atlasH), "FarBake.DilateApply.Set0");
        });

    for (uint32 mip = 1u; mip < mips; ++mip)
    {
        const uint32 dstW = std::max(1u, atlasW >> mip);
        const uint32 dstH = std::max(1u, atlasH >> mip);
        frame.AddComputePass(
            "FarBake.Mip", Rendering::PassPhase::kEarlySetup,
            [this, pyrA, pyrB, pyrC, mip](RG::RGPassBuilder& p)
            {
                p.UsePipeline(m_Kernels[kKernelMip].Pipeline);
                p.Read(pyrA, RG::RGTextureRead::Storage, RG::RGRange{.BaseMip = mip - 1u, .MipCount = 1u});
                p.Read(pyrB, RG::RGTextureRead::Storage, RG::RGRange{.BaseMip = mip - 1u, .MipCount = 1u});
                p.Read(pyrC, RG::RGTextureRead::Storage, RG::RGRange{.BaseMip = mip - 1u, .MipCount = 1u});
                p.Write(pyrA, RG::RGTextureWrite::Storage, RG::RGRange{.BaseMip = mip, .MipCount = 1u});
                p.Write(pyrB, RG::RGTextureWrite::Storage, RG::RGRange{.BaseMip = mip, .MipCount = 1u});
                p.Write(pyrC, RG::RGTextureWrite::Storage, RG::RGRange{.BaseMip = mip, .MipCount = 1u});
            },
            [this, pyrA, pyrB, pyrC, mip, dstW, dstH](RG::RGContext& ctx)
            {
                const TextureViewHandle vSrcA = ctx.GetOrCreatePooledMipView(pyrA, mip - 1u);
                const TextureViewHandle vSrcB = ctx.GetOrCreatePooledMipView(pyrB, mip - 1u);
                const TextureViewHandle vSrcC = ctx.GetOrCreatePooledMipView(pyrC, mip - 1u);
                const TextureViewHandle vDstA = ctx.GetOrCreatePooledMipView(pyrA, mip);
                const TextureViewHandle vDstB = ctx.GetOrCreatePooledMipView(pyrB, mip);
                const TextureViewHandle vDstC = ctx.GetOrCreatePooledMipView(pyrC, mip);
                if (!vSrcA.IsValid() || !vSrcB.IsValid() || !vSrcC.IsValid() || !vDstA.IsValid() ||
                    !vDstB.IsValid() || !vDstC.IsValid())
                    return;
                const auto& b = m_Kernels[kKernelMip].Bindings;
                const DescriptorWrite writes[] = {
                    {.Binding = b[0], .Type = DescriptorType::StorageImage, .View = vSrcA},
                    {.Binding = b[1], .Type = DescriptorType::StorageImage, .View = vSrcB},
                    {.Binding = b[2], .Type = DescriptorType::StorageImage, .View = vSrcC},
                    {.Binding = b[3], .Type = DescriptorType::StorageImage, .View = vDstA},
                    {.Binding = b[4], .Type = DescriptorType::StorageImage, .View = vDstB},
                    {.Binding = b[5], .Type = DescriptorType::StorageImage, .View = vDstC},
                };
                const MipPC pc{dstW, dstH};
                DispatchKernel(ctx, m_Kernels[kKernelMip].Pipeline, m_Kernels[kKernelMip].SetLayout, writes, pc,
                               GroupCount(dstW), GroupCount(dstH), "FarBake.Mip.Set0");
            });
    }

    for (uint32 mip = 0u; mip < mips; ++mip)
    {
        const uint32 texW = std::max(1u, atlasW >> mip);
        const uint32 texH = std::max(1u, atlasH >> mip);
        const uint32 bx = std::max(1u, (texW + 3u) / 4u);
        const uint32 by = std::max(1u, (texH + 3u) / 4u);
        const uint32 wordOffsets[4] = {outTickets.Map0WordOffsets[mip], outTickets.Map1WordOffsets[mip],
                                       outTickets.Map2WordOffsets[mip], outTickets.Map3WordOffsets[mip]};
        for (uint32 mode = 0u; mode < 4u; ++mode)
        {
            const uint32 wordOffset = wordOffsets[mode];
            frame.AddComputePass(
                "FarBake.Bcenc", Rendering::PassPhase::kEarlySetup,
                [this, pyrA, pyrB, pyrC, outBlocks, mip](RG::RGPassBuilder& p)
                {
                    p.UsePipeline(m_Kernels[kKernelBcenc].Pipeline);
                    p.Read(pyrA, RG::RGTextureRead::Storage, RG::RGRange{.BaseMip = mip, .MipCount = 1u});
                    p.Read(pyrB, RG::RGTextureRead::Storage, RG::RGRange{.BaseMip = mip, .MipCount = 1u});
                    p.Read(pyrC, RG::RGTextureRead::Storage, RG::RGRange{.BaseMip = mip, .MipCount = 1u});
                    p.Write(outBlocks, RG::RGBufferWrite::Storage);
                },
                [this, pyrA, pyrB, pyrC, outBlocks, mip, mode, bx, by, wordOffset, texW, texH,
                 totalBytes](RG::RGContext& ctx)
                {
                    const TextureViewHandle vSrcA = ctx.GetOrCreatePooledMipView(pyrA, mip);
                    const TextureViewHandle vSrcB = ctx.GetOrCreatePooledMipView(pyrB, mip);
                    const TextureViewHandle vSrcC = ctx.GetOrCreatePooledMipView(pyrC, mip);
                    const Rendering::BufferHandle bufOut = ctx.GetBuffer(outBlocks);
                    if (!vSrcA.IsValid() || !vSrcB.IsValid() || !vSrcC.IsValid() || !bufOut.IsValid())
                        return;
                    const auto& b = m_Kernels[kKernelBcenc].Bindings;
                    const DescriptorWrite writes[] = {
                        {.Binding = b[0], .Type = DescriptorType::StorageImage, .View = vSrcA},
                        {.Binding = b[1], .Type = DescriptorType::StorageImage, .View = vSrcB},
                        {.Binding = b[2], .Type = DescriptorType::StorageImage, .View = vSrcC},
                        {.Binding = b[3], .Type = DescriptorType::StorageBuffer, .Buffer = bufOut, .Offset = 0u, .Range = totalBytes},
                    };
                    const BcencPC pc{mode, bx, by, wordOffset, texW, texH};
                    DispatchKernel(ctx, m_Kernels[kKernelBcenc].Pipeline, m_Kernels[kKernelBcenc].SetLayout, writes,
                                   pc, GroupCount(bx), GroupCount(by), "FarBake.Bcenc.Set0");
                });
        }
    }

    const size_t flagsBytes = static_cast<size_t>(layout.FrameCount) * layout.FrameCount * sizeof(uint32);
    outTickets.Blocks =
        Rendering::RequestBufferReadbackRG(device, frame, outBlocks, 0u, totalBytes, "FarBake.BlocksReadback");
    outTickets.Flags =
        Rendering::RequestBufferReadbackRG(device, frame, flags, 0u, flagsBytes, "FarBake.FlagsReadback");
    return outTickets.Blocks != nullptr && outTickets.Flags != nullptr;
}

bool FarFormGpuFinish::UnpackEncodedBlocks(const FarFormLayout& layout, const FarGpuFinishTickets& tickets,
                                           const BufferReadbackResult& blocks, const BufferReadbackResult& flags,
                                           FarFormMaps& outMaps, Vector<uint32>& outEmptyFrames, std::string& outError)
{
    outEmptyFrames.clear();
    const uint32 frameTotal = layout.FrameCount * layout.FrameCount;
    if (flags.bytes.size() < static_cast<size_t>(frameTotal) * sizeof(uint32))
    {
        outError = "GPU finish flags readback was truncated";
        return false;
    }

    bool transmits = false;
    for (uint32 i = 0u; i < frameTotal; ++i)
    {
        uint32 flag = 0u;
        std::memcpy(&flag, flags.bytes.data() + static_cast<size_t>(i) * sizeof(uint32), sizeof(uint32));
        if ((flag & 1u) == 0u)
            outEmptyFrames.push_back(i);
        if ((flag & 2u) != 0u)
            transmits = true;
    }
    if (outEmptyFrames.size() == frameTotal)
    {
        outError = "the model drew nothing in any frame: every material discarded every fragment, or no submesh drew";
        outEmptyFrames.clear();
        return false;
    }

    const uint32 mips = layout.MipCount;
    outMaps.Map0.assign(mips, {});
    outMaps.Map1.assign(mips, {});
    outMaps.Map2.assign(mips, {});
    outMaps.Map3.assign(transmits ? mips : 0u, {});

    auto copySlice = [&](uint32 wordOffset, uint32 byteSize, Vector<uint8>& dst) -> bool {
        const size_t byteOffset = static_cast<size_t>(wordOffset) * sizeof(uint32);
        if (byteOffset + byteSize > blocks.bytes.size())
            return false;
        dst.resize(byteSize);
        std::memcpy(dst.data(), blocks.bytes.data() + byteOffset, byteSize);
        return true;
    };

    for (uint32 mip = 0u; mip < mips; ++mip)
    {
        if (!copySlice(tickets.Map0WordOffsets[mip], tickets.Map0Bytes[mip], outMaps.Map0[mip]) ||
            !copySlice(tickets.Map1WordOffsets[mip], tickets.Map1Bytes[mip], outMaps.Map1[mip]) ||
            !copySlice(tickets.Map2WordOffsets[mip], tickets.Map2Bytes[mip], outMaps.Map2[mip]) ||
            (transmits && !copySlice(tickets.Map3WordOffsets[mip], tickets.Map3Bytes[mip], outMaps.Map3[mip])))
        {
            outError = "GPU block encode readback was truncated";
            return false;
        }
    }
    return true;
}

} // namespace GameEngine::Engine::Renderer
