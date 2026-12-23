#include "Engine/Rendering/GroundFogSimulation.h"
#include "Engine/Rendering/WorldDistanceField.h"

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
        {4u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
        {5u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
    };
    m_SimLayout.bindings[0].storageReadOnly = true;
    m_SimLayout.bindings[2].storageReadOnly = true;
    m_SimLayout.bindings[3].storageReadOnly = true;
    m_SimLayout.bindings[4].storageReadOnly = true;
    m_SimLayout.bindings[5].storageReadOnly = true;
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
                                          const GroundFogSimParamsGPU& params,
                                          const WdfViewClipmapRG* wdfClipmap)
{
    if (!m_Initialized || !m_Device || !prevGrid.IsValid() || !nextGrid.IsValid())
        return false;

    const uint32 res = static_cast<uint32>(params.gridOriginCellRes.w);
    if (res == 0u)
        return false;

    const bool hasWdf = wdfClipmap && wdfClipmap->IsValid();
    GroundFogSimParamsGPU finalParams = params;
    finalParams.scrollAndCounts.z = static_cast<float>(forces.size());
    if (hasWdf)
    {
        finalParams.extra.y = static_cast<float>(wdfClipmap->Resolution);
        finalParams.extra.z = static_cast<float>(wdfClipmap->CascadeCount);
    }
    else
    {
        finalParams.extra.y = 0.0f;
        finalParams.extra.z = 0.0f;
    }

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
    const RenderGraph::RGBuffer wdfCasRG = hasWdf ? wdfClipmap->CascadesBuf : RenderGraph::RGBuffer{};
    const RenderGraph::RGBuffer wdfDfRG = hasWdf ? wdfClipmap->DistanceFieldBuf : RenderGraph::RGBuffer{};

    const RenderGraph::RGPass pass = frame.AddPass(
        "GroundFogSim",
        static_cast<int32_t>(PassPhase::kEarlySetup),
        [this, prevGrid, nextGrid, hasWdf, wdfCasRG, wdfDfRG](RenderGraph::RGPassBuilder& builder)
        {
            builder.UsePipeline(m_SimPipe);
            builder.Read(prevGrid, RenderGraph::RGBufferRead::Storage);
            builder.Write(nextGrid, RenderGraph::RGBufferWrite::Storage);
            if (hasWdf)
            {
                builder.Read(wdfCasRG, RenderGraph::RGBufferRead::Storage);
                builder.Read(wdfDfRG, RenderGraph::RGBufferRead::Storage);
            }
        },
        [this, prevGrid, nextGrid, hasWdf, wdfCasRG, wdfDfRG, forceUpload, paramUpload, forceCount, res](RenderGraph::RGContext& ctx)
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

            const BufferHandle casBuf = hasWdf ? ctx.GetBuffer(wdfCasRG) : forceUpload.Buffer;
            const BufferHandle dfBuf = hasWdf ? ctx.GetBuffer(wdfDfRG) : forceUpload.Buffer;
            const uint64 casOff = hasWdf ? 0u : forceUpload.Offset;
            const uint64 dfOff = hasWdf ? 0u : forceUpload.Offset;
            const uint64 fallbackBytes = std::max<uint64>(forceCount, 1u) * sizeof(GroundFogForceGPU);

            m_Device->UpdateStorageBufferBinding(ds, 0u, pBuf, 0u, 0u);
            m_Device->UpdateStorageBufferBinding(ds, 1u, nBuf, 0u, 0u);
            m_Device->UpdateStorageBufferBinding(ds, 2u, forceUpload.Buffer, forceUpload.Offset, fallbackBytes);
            m_Device->UpdateStorageBufferBinding(ds, 3u, paramUpload.Buffer, paramUpload.Offset,
                                                 sizeof(GroundFogSimParamsGPU));
            m_Device->UpdateStorageBufferBinding(ds, 4u, casBuf, casOff, hasWdf ? 0u : fallbackBytes);
            m_Device->UpdateStorageBufferBinding(ds, 5u, dfBuf, dfOff, hasWdf ? 0u : fallbackBytes);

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

namespace
{
bool SeedGroundFogBuffer(RenderGraph::RGFrame& frame,
                         const RenderGraph::RGBuffer dstRG,
                         const size_t cellCount,
                         const float baseHeight,
                         const char* passName)
{
    constexpr size_t kChunkCells = 512u;
    const size_t chunkCells = std::min(cellCount, kChunkCells);
    const size_t chunkBytes = chunkCells * sizeof(Mathematics::Vector4);
    const auto upload = frame.AllocUpload(chunkBytes, 16u);
    if (!upload.Valid())
        return false;
    auto* ptr = static_cast<Mathematics::Vector4*>(upload.Ptr);
    for (size_t i = 0u; i < chunkCells; ++i)
        ptr[i] = Mathematics::Vector4(baseHeight, 0.0f, 0.0f, 1.0f);

    frame.AddPass(
        passName, PassPhase::kEarlySetup,
        [dstRG](RenderGraph::RGPassBuilder& p) { p.Write(dstRG, RenderGraph::RGBufferWrite::CopyDst); },
        [dstRG, upload, cellCount, chunkCells](RenderGraph::RGContext& ctx)
        {
            if (!ctx.Cmd)
                return;
            const BufferHandle dstBuf = ctx.GetBuffer(dstRG);
            if (!dstBuf.IsValid())
                return;
            for (size_t offsetCells = 0u; offsetCells < cellCount; offsetCells += chunkCells)
            {
                const size_t copyCells = std::min(chunkCells, cellCount - offsetCells);
                const size_t copyBytes = copyCells * sizeof(Mathematics::Vector4);
                const size_t dstOffset = offsetCells * sizeof(Mathematics::Vector4);
                ctx.Cmd->CopyBuffer(upload.Buffer, dstBuf, copyBytes, upload.Offset, dstOffset);
            }
        });
    return true;
}
} // namespace

GroundFogFeature::~GroundFogFeature()
{
    Shutdown();
}

void GroundFogFeature::Shutdown()
{
    m_Pass.Shutdown();
    m_Runtime.Clear();
    m_Device = nullptr;
}

void GroundFogFeature::OnDeviceRebuilt(IDevice* device)
{
    m_Pass.Shutdown();
    m_Runtime.Clear();
    m_Device = device;
}

void GroundFogFeature::SetWorldConfig(const uint64_t worldId, const GroundFogWorldConfig& config)
{
    WorldEntry& entry = m_Worlds.GetOrInsert(worldId);
    entry.config = config;
    entry.config.gridRes = std::clamp(config.gridRes, 8u, 256u);
    entry.config.cellSize = std::max(config.cellSize, 0.05f);
    entry.hasConfig = true;
}

void GroundFogFeature::SetWorldForces(const uint64_t worldId, std::vector<GroundFogForceGPU> forces)
{
    WorldEntry& entry = m_Worlds.GetOrInsert(worldId);
    entry.forces = std::move(forces);
    entry.hasConfig = true;
}

void GroundFogFeature::ClearWorld(const uint64_t worldId)
{
    m_Worlds.Erase(worldId);
    m_Runtime.Erase(worldId);
}

bool GroundFogFeature::HasWorldData(const uint64_t worldId) const
{
    const WorldEntry* entry = m_Worlds.Find(worldId);
    return entry && entry->hasConfig;
}

bool GroundFogFeature::DeclareFrame(RenderGraph::RGFrame& frame,
                                    IDevice& device,
                                    const uint64_t worldId,
                                    const uint32_t viewId,
                                    const Mathematics::Vector3& camPos,
                                    const Mathematics::Matrix4x4& invViewProj,
                                    const Mathematics::Vector3& sunDir,
                                    RenderGraph::RGTexture depthTex,
                                    const uint32_t width,
                                    const uint32_t height,
                                    const float deltaTime,
                                    RenderGraph::RGTexture* outFilteredFog,
                                    const WdfViewClipmapRG* wdfClipmap)
{
    const WorldEntry* entry = m_Worlds.Find(worldId);
    if (!entry || !entry->hasConfig || !depthTex.IsValid() || width == 0u || height == 0u)
        return false;

    if (m_Device != &device)
        OnDeviceRebuilt(&device);
    if (!m_Pass.IsInitialized() && !m_Pass.Initialize(device))
        return false;

    const GroundFogWorldConfig& cfg = entry->config;
    const size_t cellCount = static_cast<size_t>(cfg.gridRes) * cfg.gridRes;
    const size_t gridBytes = cellCount * sizeof(Mathematics::Vector4);

    BufferDesc gDesc{gridBytes,
                     static_cast<uint32>(BufferUsage::Storage | BufferUsage::TransferDst),
                     BufferMemoryUsage::DeviceLocal};
    const std::string name0 = "GroundFog.Grid0." + std::to_string(worldId);
    const std::string name1 = "GroundFog.Grid1." + std::to_string(worldId);
    bool needInit0 = false;
    bool needInit1 = false;
    const RenderGraph::RGBuffer grid0 = frame.ImportPersistentBuffer(name0.c_str(), gDesc, &needInit0);
    const RenderGraph::RGBuffer grid1 = frame.ImportPersistentBuffer(name1.c_str(), gDesc, &needInit1);
    if (!grid0.IsValid() || !grid1.IsValid())
        return false;

    if (needInit0 && !SeedGroundFogBuffer(frame, grid0, cellCount, cfg.baseHeight, "GroundFog.Seed0"))
        return false;
    if (needInit1 && !SeedGroundFogBuffer(frame, grid1, cellCount, cfg.baseHeight, "GroundFog.Seed1"))
        return false;

    WorldRuntime& rt = m_Runtime.GetOrInsert(worldId);
    const GroundFogWindow win =
        ComputeGroundFogWindow({camPos.x, camPos.z}, cfg.cellSize, cfg.gridRes, rt.prevMinXZ, rt.hasPrevWindow);
    rt.prevMinXZ = win.minXZ;
    rt.hasPrevWindow = true;

    const float clampedDt = std::clamp(deltaTime, 1.0e-4f, 0.1f);
    GroundFogSimParamsGPU simParams{};
    simParams.gridOriginCellRes =
        Mathematics::Vector4(win.minXZ.x, win.minXZ.y, cfg.cellSize, static_cast<float>(cfg.gridRes));
    simParams.simTimings = Mathematics::Vector4(clampedDt, cfg.gravity, cfg.damping, cfg.baseHeight);
    simParams.windAndRestore = Mathematics::Vector4(cfg.ambientWindXZ.x, cfg.ambientWindXZ.y,
                                                    cfg.restorationRate, 2.0f);
    simParams.scrollAndCounts = Mathematics::Vector4(win.scrollCells.x, win.scrollCells.y,
                                                     static_cast<float>(entry->forces.size()), cfg.maxSpeed);
    simParams.extra = Mathematics::Vector4(cfg.maxHeight, 0.0f, 0.0f, cfg.groundBaseY);

    GroundFogMarchParamsGPU marchParams{};
    marchParams.invViewProj = invViewProj;
    marchParams.camPosAndGroundY = Mathematics::Vector4(camPos.x, camPos.y, camPos.z, cfg.groundBaseY);
    marchParams.gridOriginCellRes = simParams.gridOriginCellRes;
    marchParams.sunDirAndPhaseG = Mathematics::Vector4(sunDir.x, sunDir.y, sunDir.z, cfg.phaseG);
    marchParams.fogColorAndExt = Mathematics::Vector4(cfg.fogColor.x, cfg.fogColor.y, cfg.fogColor.z, cfg.extinction);
    marchParams.sunColorAndMaxDist = Mathematics::Vector4(cfg.sunColor.x, cfg.sunColor.y, cfg.sunColor.z, cfg.maxDist);

    GroundFogFilterParamsGPU filterParams{};
    filterParams.params = Mathematics::Vector4(0.02f, 1.0f, 0.0f, 0.0f);

    const RenderGraph::RGBuffer prevRG = (rt.pingPong == 0u) ? grid0 : grid1;
    const RenderGraph::RGBuffer nextRG = (rt.pingPong == 0u) ? grid1 : grid0;

    TextureDesc fogOutDesc{};
    fogOutDesc.width = width;
    fogOutDesc.height = height;
    fogOutDesc.format = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
    fogOutDesc.usage =
        static_cast<uint32>(TextureUsage::UnorderedAccess | TextureUsage::ShaderResource | TextureUsage::TransferSrc);
    const std::string rawName = "GroundFog.Raw." + std::to_string(viewId);
    const std::string filtName = "GroundFog.Filtered." + std::to_string(viewId);
    const RenderGraph::RGTexture rawFogRG = frame.CreateTexture(rawName.c_str(), fogOutDesc);
    const RenderGraph::RGTexture filteredFogRG = frame.CreateTexture(filtName.c_str(), fogOutDesc);
    if (!rawFogRG.IsValid() || !filteredFogRG.IsValid())
        return false;
    frame.RequireTransferUsage(filteredFogRG, TextureUsage::TransferSrc);

    if (!m_Pass.DeclareStep(frame, prevRG, nextRG, entry->forces, simParams, wdfClipmap) ||
        !m_Pass.DeclareMarch(frame, nextRG, depthTex, marchParams, width, height, rawFogRG) ||
        !m_Pass.DeclareFilter(frame, rawFogRG, depthTex, filterParams, width, height, filteredFogRG))
    {
        return false;
    }

    frame.MarkOutput(filteredFogRG);
    if (outFilteredFog)
        *outFilteredFog = filteredFogRG;

    rt.pingPong = 1u - rt.pingPong;
    ++m_DispatchedFrameCount;
    return true;
}

} // namespace GameEngine::Engine::Renderer
