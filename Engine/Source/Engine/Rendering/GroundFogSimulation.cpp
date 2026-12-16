#include "Engine/Rendering/GroundFogSimulation.h"

#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Pipeline/PipelineDescTranslator.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>

namespace GameEngine::Engine::Renderer
{

using namespace GameEngine::Rendering;

namespace
{

float ForceTypeBits(const GroundFogForceType t)
{
    const uint32 raw = static_cast<uint32>(t);
    float bits = 0.0f;
    std::memcpy(&bits, &raw, sizeof(bits));
    return bits;
}

} // namespace

GroundFogWindow ComputeGroundFogWindow(
    const Mathematics::Vector2& focusXZ,
    const float cellSize,
    const uint32 gridRes,
    const Mathematics::Vector2& prevMinXZ,
    const bool hasPrevWindow)
{
    const float cSize = std::max(cellSize, 0.05f);
    const float halfSpan = 0.5f * static_cast<float>(std::max(gridRes, 4u)) * cSize;
    const float snappedCenterX = std::round(focusXZ.x / cSize) * cSize;
    const float snappedCenterZ = std::round(focusXZ.y / cSize) * cSize;

    GroundFogWindow w{};
    w.minXZ = Mathematics::Vector2(snappedCenterX - halfSpan, snappedCenterZ - halfSpan);
    if (hasPrevWindow)
    {
        w.scrollCells = Mathematics::Vector2(
            std::round((w.minXZ.x - prevMinXZ.x) / cSize),
            std::round((w.minXZ.y - prevMinXZ.y) / cSize));
    }
    return w;
}

GroundFogForceGPU MakeGroundFogWake(const Mathematics::Vector2& posXZ, const float radius,
                                    const Mathematics::Vector2& velXZ, const float strength,
                                    const float radialPush)
{
    GroundFogForceGPU f{};
    f.posRadius = Mathematics::Vector4(posXZ.x, posXZ.y, std::max(radius, 0.01f), 2.0f);
    f.velStrength = Mathematics::Vector4(velXZ.x, velXZ.y, strength, radialPush);
    f.flagsAndPad = Mathematics::Vector4(ForceTypeBits(GroundFogForceType::Wake), 0.0f, 0.0f, 0.0f);
    return f;
}

GroundFogForceGPU MakeGroundFogObstacle(const Mathematics::Vector2& posXZ, const float radius)
{
    GroundFogForceGPU f{};
    f.posRadius = Mathematics::Vector4(posXZ.x, posXZ.y, std::max(radius, 0.01f), 2.0f);
    f.flagsAndPad = Mathematics::Vector4(ForceTypeBits(GroundFogForceType::Obstacle), 0.0f, 0.0f, 0.0f);
    return f;
}

GroundFogForceGPU MakeGroundFogEmitter(const Mathematics::Vector2& posXZ, const float radius, const float rate)
{
    GroundFogForceGPU f{};
    f.posRadius = Mathematics::Vector4(posXZ.x, posXZ.y, std::max(radius, 0.01f), 2.0f);
    f.velStrength = Mathematics::Vector4(0.0f, 0.0f, rate, 0.0f);
    f.flagsAndPad = Mathematics::Vector4(ForceTypeBits(GroundFogForceType::Emitter), 0.0f, 0.0f, 0.0f);
    return f;
}

GroundFogSimulationPass::~GroundFogSimulationPass()
{
    Shutdown();
}

void GroundFogSimulationPass::Shutdown()
{
    if (m_Device && m_LinearSampler.IsValid())
        m_Device->DestroySampler(m_LinearSampler);
    m_LinearSampler = {};
    m_SimPipe = {};
    m_MarchPipe = {};
    m_FilterPipe = {};
    m_SimLayout = {};
    m_MarchLayout = {};
    m_FilterLayout = {};
    m_Device = nullptr;
    m_Initialized = false;
}

bool GroundFogSimulationPass::Initialize(IDevice& device)
{
    Shutdown();
    m_Device = &device;

    SamplerDesc sd{};
    sd.minFilter = 1u;
    sd.magFilter = 1u;
    sd.addressModeU = 2u;
    sd.addressModeV = 2u;
    sd.addressModeW = 2u;
    sd.debugName = "GroundFog.LinearClamp";
    m_LinearSampler = device.CreateSampler(sd);
    if (!m_LinearSampler.IsValid())
    {
        Shutdown();
        return false;
    }

    m_SimLayout = {};
    m_SimLayout.bindings = {
        {0u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
        {1u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
        {2u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
        {3u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
    };
    m_SimLayout.bindings[0].storageReadOnly = true;
    m_SimLayout.bindings[2].storageReadOnly = true;
    m_SimLayout.bindings[3].storageReadOnly = true;
    m_SimLayout.debugName = "GroundFogSim.Set0";

    m_MarchLayout = {};
    m_MarchLayout.bindings = {
        {0u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
        {1u, DescriptorType::CombinedImageSampler, 1u, kShaderStageCompute},
        {2u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
        {3u, DescriptorType::StorageImage, 1u, kShaderStageCompute},
    };
    m_MarchLayout.bindings[0].storageReadOnly = true;
    m_MarchLayout.bindings[1].imageDim = 2u;
    m_MarchLayout.bindings[2].storageReadOnly = true;
    m_MarchLayout.bindings[3].storageTexelFormat = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
    m_MarchLayout.debugName = "GroundFogMarch.Set0";

    m_FilterLayout = {};
    m_FilterLayout.bindings = {
        {0u, DescriptorType::CombinedImageSampler, 1u, kShaderStageCompute},
        {1u, DescriptorType::CombinedImageSampler, 1u, kShaderStageCompute},
        {2u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
        {3u, DescriptorType::StorageImage, 1u, kShaderStageCompute},
    };
    m_FilterLayout.bindings[0].imageDim = 2u;
    m_FilterLayout.bindings[1].imageDim = 2u;
    m_FilterLayout.bindings[2].storageReadOnly = true;
    m_FilterLayout.bindings[3].storageTexelFormat = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
    m_FilterLayout.debugName = "GroundFogFilter.Set0";

    std::vector<uint8_t> simCs;
    std::vector<uint8_t> marchCs;
    std::vector<uint8_t> filterCs;
    const std::pair<const char*, std::vector<uint8_t>*> stages[] = {
        {"Shaders/ground_fog_sim.shaderpkg", &simCs},
        {"Shaders/ground_fog_march.shaderpkg", &marchCs},
        {"Shaders/ground_fog_filter.shaderpkg", &filterCs},
    };
    for (const auto& [pkgPath, outBytes] : stages)
    {
        ShaderPackage pkg{};
        std::string err;
        if (!LoadShaderPkg(pkgPath, device.PreferredShaderSource(), pkg, &err))
        {
            Shutdown();
            return false;
        }
        const auto it = pkg.stageBytes.find("cs");
        if (it == pkg.stageBytes.end() || it->second.empty())
        {
            Shutdown();
            return false;
        }
        *outBytes = it->second;
    }

    PipelineDesc simPd{};
    simPd.type = PipelineType::Compute;
    simPd.computeShader = std::move(simCs);
    simPd.descriptorSetLayouts.push_back(m_SimLayout);
    simPd.debugName = "GroundFogSim";
    m_SimPipe = PipelineDescTranslator::InternCompute(device, simPd);

    PipelineDesc marchPd{};
    marchPd.type = PipelineType::Compute;
    marchPd.computeShader = std::move(marchCs);
    marchPd.descriptorSetLayouts.push_back(m_MarchLayout);
    marchPd.debugName = "GroundFogMarch";
    m_MarchPipe = PipelineDescTranslator::InternCompute(device, marchPd);

    PipelineDesc filterPd{};
    filterPd.type = PipelineType::Compute;
    filterPd.computeShader = std::move(filterCs);
    filterPd.descriptorSetLayouts.push_back(m_FilterLayout);
    filterPd.debugName = "GroundFogFilter";
    m_FilterPipe = PipelineDescTranslator::InternCompute(device, filterPd);

    m_Initialized = m_SimPipe.IsValid() && m_MarchPipe.IsValid() && m_FilterPipe.IsValid();
    if (!m_Initialized)
        Shutdown();
    return m_Initialized;
}

bool GroundFogSimulationPass::DeclareStep(RenderGraph::RGFrame& frame,
                                          const RenderGraph::RGBuffer prevGrid,
                                          const RenderGraph::RGBuffer nextGrid,
                                          const std::span<const GroundFogForceGPU> forces,
                                          const GroundFogSimParamsGPU& params)
{
    if (!m_Initialized || !m_Device || !prevGrid.IsValid() || !nextGrid.IsValid())
        return false;

    const uint32 res = static_cast<uint32>(params.gridOriginCellRes.w);
    if (res == 0u)
        return false;

    GroundFogSimParamsGPU finalParams = params;
    finalParams.scrollAndCounts.z = static_cast<float>(forces.size());

    const size_t forceBytes = std::max<size_t>(forces.size() * sizeof(GroundFogForceGPU), sizeof(GroundFogForceGPU));
    const RenderGraph::RGUploadRing::Alloc forceUpload = frame.AllocUpload(forceBytes);
    const RenderGraph::RGUploadRing::Alloc paramUpload = frame.AllocUpload(sizeof(GroundFogSimParamsGPU));
    if (!forceUpload.Valid() || !paramUpload.Valid())
        return false;

    if (!forces.empty())
        std::memcpy(forceUpload.Ptr, forces.data(), forces.size() * sizeof(GroundFogForceGPU));
    else
        std::memset(forceUpload.Ptr, 0, forceBytes);
    std::memcpy(paramUpload.Ptr, &finalParams, sizeof(GroundFogSimParamsGPU));

    const uint32 forceCount = static_cast<uint32>(forces.size());

    const RenderGraph::RGPass pass = frame.AddPass(
        "GroundFogSim",
        static_cast<int32_t>(PassPhase::kEarlySetup),
        [this, prevGrid, nextGrid](RenderGraph::RGPassBuilder& builder)
        {
            builder.UsePipeline(m_SimPipe);
            builder.Read(prevGrid, RenderGraph::RGBufferRead::Storage);
            builder.Write(nextGrid, RenderGraph::RGBufferWrite::Storage);
        },
        [this, prevGrid, nextGrid, forceUpload, paramUpload, forceCount, res](RenderGraph::RGContext& ctx)
        {
            if (!ctx.Cmd)
                return;

            const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(m_SimPipe);
            const BufferHandle pBuf = ctx.GetBuffer(prevGrid);
            const BufferHandle nBuf = ctx.GetBuffer(nextGrid);
            if (!pipe.IsValid() || !pBuf.IsValid() || !nBuf.IsValid())
                return;

            DescriptorSetDesc dsDesc{};
            dsDesc.layout = m_SimLayout;
            dsDesc.transient = true;
            dsDesc.debugName = "GroundFogSim.DS0";
            const DescriptorSetHandle ds = m_Device->CreateDescriptorSet(dsDesc);
            if (!ds.IsValid())
                return;

            m_Device->UpdateStorageBufferBinding(ds, 0u, pBuf, 0u, 0u);
            m_Device->UpdateStorageBufferBinding(ds, 1u, nBuf, 0u, 0u);
            m_Device->UpdateStorageBufferBinding(ds, 2u, forceUpload.Buffer, forceUpload.Offset,
                                                 std::max<uint64>(forceCount, 1u) * sizeof(GroundFogForceGPU));
            m_Device->UpdateStorageBufferBinding(ds, 3u, paramUpload.Buffer, paramUpload.Offset,
                                                 sizeof(GroundFogSimParamsGPU));

            ctx.Cmd->SetPipeline(pipe);
            ctx.Cmd->BindDescriptorSet(0u, ds, pipe);
            ctx.Cmd->Dispatch((res + 7u) / 8u, (res + 7u) / 8u, 1u);
        });
    return pass.IsValid();
}

bool GroundFogSimulationPass::DeclareMarch(RenderGraph::RGFrame& frame,
                                           const RenderGraph::RGBuffer fogGrid,
                                           const RenderGraph::RGTexture depthTex,
                                           const GroundFogMarchParamsGPU& params,
                                           const uint32 outWidth,
                                           const uint32 outHeight,
                                           const RenderGraph::RGTexture outFog)
{
    if (!m_Initialized || !m_Device || !fogGrid.IsValid() || !depthTex.IsValid() ||
        !outFog.IsValid() || outWidth == 0u || outHeight == 0u)
        return false;

    const RenderGraph::RGUploadRing::Alloc paramUpload = frame.AllocUpload(sizeof(GroundFogMarchParamsGPU));
    if (!paramUpload.Valid())
        return false;
    std::memcpy(paramUpload.Ptr, &params, sizeof(GroundFogMarchParamsGPU));

    const RenderGraph::RGPass pass = frame.AddPass(
        "GroundFogMarch",
        static_cast<int32_t>(PassPhase::kEarlySetup) + 1,
        [this, fogGrid, depthTex, outFog](RenderGraph::RGPassBuilder& builder)
        {
            builder.UsePipeline(m_MarchPipe);
            builder.Read(fogGrid, RenderGraph::RGBufferRead::Storage);
            builder.Read(depthTex, RenderGraph::RGTextureRead::SampledCompute);
            builder.Write(outFog, RenderGraph::RGTextureWrite::Storage);
        },
        [this, fogGrid, depthTex, outFog, paramUpload, outWidth, outHeight](RenderGraph::RGContext& ctx)
        {
            if (!ctx.Cmd)
                return;

            const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(m_MarchPipe);
            const BufferHandle gBuf = ctx.GetBuffer(fogGrid);
            const TextureHandle dTex = ctx.GetTexture(depthTex);
            const TextureHandle oTex = ctx.GetTexture(outFog);
            if (!pipe.IsValid() || !gBuf.IsValid() || !dTex.IsValid() || !oTex.IsValid())
                return;

            DescriptorSetDesc dsDesc{};
            dsDesc.layout = m_MarchLayout;
            dsDesc.transient = true;
            dsDesc.debugName = "GroundFogMarch.DS0";
            const DescriptorSetHandle ds = m_Device->CreateDescriptorSet(dsDesc);
            if (!ds.IsValid())
                return;

            m_Device->UpdateStorageBufferBinding(ds, 0u, gBuf, 0u, 0u);
            m_Device->UpdateCombinedImageSamplerBinding(ds, 1u, dTex, m_LinearSampler);
            m_Device->UpdateStorageBufferBinding(ds, 2u, paramUpload.Buffer, paramUpload.Offset,
                                                 sizeof(GroundFogMarchParamsGPU));
            m_Device->UpdateStorageImageBinding(ds, 3u, oTex);

            ctx.Cmd->SetPipeline(pipe);
            ctx.Cmd->BindDescriptorSet(0u, ds, pipe);
            ctx.Cmd->Dispatch((outWidth + 7u) / 8u, (outHeight + 7u) / 8u, 1u);
        });
    return pass.IsValid();
}

bool GroundFogSimulationPass::DeclareFilter(RenderGraph::RGFrame& frame,
                                            const RenderGraph::RGTexture rawFogTex,
                                            const RenderGraph::RGTexture depthTex,
                                            const GroundFogFilterParamsGPU& params,
                                            const uint32 outWidth,
                                            const uint32 outHeight,
                                            const RenderGraph::RGTexture outFilteredFog)
{
    if (!m_Initialized || !m_Device || !rawFogTex.IsValid() || !depthTex.IsValid() ||
        !outFilteredFog.IsValid() || outWidth == 0u || outHeight == 0u)
        return false;

    const RenderGraph::RGUploadRing::Alloc paramUpload = frame.AllocUpload(sizeof(GroundFogFilterParamsGPU));
    if (!paramUpload.Valid())
        return false;
    std::memcpy(paramUpload.Ptr, &params, sizeof(GroundFogFilterParamsGPU));

    const RenderGraph::RGPass pass = frame.AddPass(
        "GroundFogFilter",
        static_cast<int32_t>(PassPhase::kEarlySetup) + 2,
        [this, rawFogTex, depthTex, outFilteredFog](RenderGraph::RGPassBuilder& builder)
        {
            builder.UsePipeline(m_FilterPipe);
            builder.Read(rawFogTex, RenderGraph::RGTextureRead::SampledCompute);
            builder.Read(depthTex, RenderGraph::RGTextureRead::SampledCompute);
            builder.Write(outFilteredFog, RenderGraph::RGTextureWrite::Storage);
        },
        [this, rawFogTex, depthTex, outFilteredFog, paramUpload, outWidth, outHeight](RenderGraph::RGContext& ctx)
        {
            if (!ctx.Cmd)
                return;

            const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(m_FilterPipe);
            const TextureHandle rTex = ctx.GetTexture(rawFogTex);
            const TextureHandle dTex = ctx.GetTexture(depthTex);
            const TextureHandle oTex = ctx.GetTexture(outFilteredFog);
            if (!pipe.IsValid() || !rTex.IsValid() || !dTex.IsValid() || !oTex.IsValid())
                return;

            DescriptorSetDesc dsDesc{};
            dsDesc.layout = m_FilterLayout;
            dsDesc.transient = true;
            dsDesc.debugName = "GroundFogFilter.DS0";
            const DescriptorSetHandle ds = m_Device->CreateDescriptorSet(dsDesc);
            if (!ds.IsValid())
                return;

            m_Device->UpdateCombinedImageSamplerBinding(ds, 0u, rTex, m_LinearSampler);
            m_Device->UpdateCombinedImageSamplerBinding(ds, 1u, dTex, m_LinearSampler);
            m_Device->UpdateStorageBufferBinding(ds, 2u, paramUpload.Buffer, paramUpload.Offset,
                                                 sizeof(GroundFogFilterParamsGPU));
            m_Device->UpdateStorageImageBinding(ds, 3u, oTex);

            ctx.Cmd->SetPipeline(pipe);
            ctx.Cmd->BindDescriptorSet(0u, ds, pipe);
            ctx.Cmd->Dispatch((outWidth + 7u) / 8u, (outHeight + 7u) / 8u, 1u);
        });
    return pass.IsValid();
}

} // namespace GameEngine::Engine::Renderer
