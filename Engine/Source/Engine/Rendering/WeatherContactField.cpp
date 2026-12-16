#include "Engine/Rendering/WeatherContactField.h"

#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Pipeline/PipelineDescTranslator.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <utility>

namespace GameEngine::Engine::Renderer
{

using namespace GameEngine::Rendering;

namespace
{

float StampTypeBits(const WeatherContactStampType t)
{
    const uint32 raw = static_cast<uint32>(t);
    float bits = 0.0f;
    std::memcpy(&bits, &raw, sizeof(bits));
    return bits;
}

} // namespace

WeatherContactWindow ComputeWeatherContactWindow(
    const Mathematics::Vector2& focusXZ,
    const float cellSize,
    const uint32 gridRes,
    const Mathematics::Vector2& prevMinXZ,
    const bool hasPrevWindow)
{
    const float cSize = std::max(cellSize, 0.05f);
    const float halfSpan = 0.5f * static_cast<float>(std::max(gridRes, 4u)) * cSize;
    const float snappedX = std::round(focusXZ.x / cSize) * cSize;
    const float snappedZ = std::round(focusXZ.y / cSize) * cSize;

    WeatherContactWindow w{};
    w.minXZ = Mathematics::Vector2(snappedX - halfSpan, snappedZ - halfSpan);
    if (hasPrevWindow)
    {
        w.scrollCells = Mathematics::Vector2(
            std::round((w.minXZ.x - prevMinXZ.x) / cSize),
            std::round((w.minXZ.y - prevMinXZ.y) / cSize));
    }
    return w;
}

WeatherContactStampGPU MakeWeatherRippleStamp(const Mathematics::Vector2& posXZ, const float radius,
                                              const float velocityImpulse, const float heightDip,
                                              const float foamAmount)
{
    WeatherContactStampGPU st{};
    st.posRadius = Mathematics::Vector4(posXZ.x, posXZ.y, std::max(radius, 0.01f), 2.0f);
    st.strengthAndTag = Mathematics::Vector4(velocityImpulse, heightDip, foamAmount,
                                             StampTypeBits(WeatherContactStampType::RippleImpulse));
    return st;
}

WeatherContactStampGPU MakeWeatherTrailStamp(const Mathematics::Vector2& posXZ, const float radius,
                                             const float trailDepth, const float rimRipple,
                                             const float foamAmount)
{
    WeatherContactStampGPU st{};
    st.posRadius = Mathematics::Vector4(posXZ.x, posXZ.y, std::max(radius, 0.01f), 2.0f);
    st.strengthAndTag = Mathematics::Vector4(trailDepth, rimRipple, foamAmount,
                                             StampTypeBits(WeatherContactStampType::FootprintTrail));
    return st;
}

WeatherContactStampGPU MakeWeatherFoamStamp(const Mathematics::Vector2& posXZ, const float radius,
                                            const float foamAmount, const float rippleImpulse)
{
    WeatherContactStampGPU st{};
    st.posRadius = Mathematics::Vector4(posXZ.x, posXZ.y, std::max(radius, 0.01f), 2.0f);
    st.strengthAndTag = Mathematics::Vector4(rippleImpulse, 0.0f, foamAmount,
                                             StampTypeBits(WeatherContactStampType::FoamSplash));
    return st;
}

WeatherContactFieldPass::~WeatherContactFieldPass()
{
    Shutdown();
}

void WeatherContactFieldPass::Shutdown()
{
    if (m_Device && m_LinearSampler.IsValid())
        m_Device->DestroySampler(m_LinearSampler);
    m_LinearSampler = {};
    m_FieldPipe = {};
    m_SplashPipe = {};
    m_DripPipe = {};
    m_FieldLayout = {};
    m_SplashLayout = {};
    m_DripLayout = {};
    m_Device = nullptr;
    m_Initialized = false;
}

bool WeatherContactFieldPass::Initialize(IDevice& device)
{
    Shutdown();
    m_Device = &device;

    SamplerDesc sd{};
    sd.minFilter = 1u;
    sd.magFilter = 1u;
    sd.addressModeU = 2u;
    sd.addressModeV = 2u;
    sd.addressModeW = 2u;
    sd.debugName = "WeatherContact.LinearClamp";
    m_LinearSampler = device.CreateSampler(sd);
    if (!m_LinearSampler.IsValid())
    {
        Shutdown();
        return false;
    }

    m_FieldLayout = {};
    m_FieldLayout.bindings = {
        {0u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
        {1u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
        {2u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
        {3u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
    };
    m_FieldLayout.bindings[0].storageReadOnly = true;
    m_FieldLayout.bindings[2].storageReadOnly = true;
    m_FieldLayout.bindings[3].storageReadOnly = true;
    m_FieldLayout.debugName = "WeatherContactField.Set0";

    m_SplashLayout = {};
    m_SplashLayout.bindings = {
        {0u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
        {1u, DescriptorType::CombinedImageSampler, 1u, kShaderStageCompute},
        {2u, DescriptorType::CombinedImageSampler, 1u, kShaderStageCompute},
        {3u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
        {4u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
    };
    m_SplashLayout.bindings[1].imageDim = 2u;
    m_SplashLayout.bindings[2].imageDim = 2u;
    m_SplashLayout.bindings[3].storageReadOnly = true;
    m_SplashLayout.debugName = "RainSplash.Set0";

    m_DripLayout = {};
    m_DripLayout.bindings = {
        {0u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
        {1u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
        {2u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
        {3u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
    };
    m_DripLayout.bindings[1].storageReadOnly = true;
    m_DripLayout.bindings[2].storageReadOnly = true;
    m_DripLayout.debugName = "RainDrip.Set0";

    std::vector<uint8_t> fieldCs;
    std::vector<uint8_t> splashCs;
    std::vector<uint8_t> dripCs;
    const std::pair<const char*, std::vector<uint8_t>*> stages[] = {
        {"Shaders/weather_contact_field.shaderpkg", &fieldCs},
        {"Shaders/rain_surface_splash.shaderpkg", &splashCs},
        {"Shaders/rain_drip.shaderpkg", &dripCs},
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

    PipelineDesc fp{};
    fp.type = PipelineType::Compute;
    fp.computeShader = std::move(fieldCs);
    fp.descriptorSetLayouts.push_back(m_FieldLayout);
    fp.debugName = "WeatherContactField";
    m_FieldPipe = PipelineDescTranslator::InternCompute(device, fp);

    PipelineDesc sp{};
    sp.type = PipelineType::Compute;
    sp.computeShader = std::move(splashCs);
    sp.descriptorSetLayouts.push_back(m_SplashLayout);
    sp.debugName = "RainSurfaceSplash";
    m_SplashPipe = PipelineDescTranslator::InternCompute(device, sp);

    PipelineDesc dp{};
    dp.type = PipelineType::Compute;
    dp.computeShader = std::move(dripCs);
    dp.descriptorSetLayouts.push_back(m_DripLayout);
    dp.debugName = "RainDrip";
    m_DripPipe = PipelineDescTranslator::InternCompute(device, dp);

    m_Initialized = m_FieldPipe.IsValid() && m_SplashPipe.IsValid() && m_DripPipe.IsValid();
    if (!m_Initialized)
        Shutdown();
    return m_Initialized;
}

bool WeatherContactFieldPass::DeclareFieldStep(RenderGraph::RGFrame& frame,
                                               const RenderGraph::RGBuffer prevField,
                                               const RenderGraph::RGBuffer nextField,
                                               const std::span<const WeatherContactStampGPU> stamps,
                                               const WeatherContactParamsGPU& params)
{
    if (!m_Initialized || !m_Device || !prevField.IsValid() || !nextField.IsValid())
        return false;

    const uint32 res = static_cast<uint32>(params.gridOriginCellRes.w);
    if (res == 0u)
        return false;

    WeatherContactParamsGPU finalParams = params;
    finalParams.scrollAndCounts.z = static_cast<float>(stamps.size());

    const size_t stampBytes = std::max<size_t>(stamps.size() * sizeof(WeatherContactStampGPU), sizeof(WeatherContactStampGPU));
    const RenderGraph::RGUploadRing::Alloc stampUpload = frame.AllocUpload(stampBytes);
    const RenderGraph::RGUploadRing::Alloc paramUpload = frame.AllocUpload(sizeof(WeatherContactParamsGPU));
    if (!stampUpload.Valid() || !paramUpload.Valid())
        return false;

    if (!stamps.empty())
        std::memcpy(stampUpload.Ptr, stamps.data(), stamps.size() * sizeof(WeatherContactStampGPU));
    else
        std::memset(stampUpload.Ptr, 0, stampBytes);
    std::memcpy(paramUpload.Ptr, &finalParams, sizeof(WeatherContactParamsGPU));

    const uint32 stampCount = static_cast<uint32>(stamps.size());

    const RenderGraph::RGPass pass = frame.AddPass(
        "WeatherContactField",
        static_cast<int32_t>(PassPhase::kEarlySetup),
        [this, prevField, nextField](RenderGraph::RGPassBuilder& builder)
        {
            builder.UsePipeline(m_FieldPipe);
            builder.Read(prevField, RenderGraph::RGBufferRead::Storage);
            builder.Write(nextField, RenderGraph::RGBufferWrite::Storage);
        },
        [this, prevField, nextField, stampUpload, paramUpload, stampCount, res](RenderGraph::RGContext& ctx)
        {
            if (!ctx.Cmd)
                return;

            const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(m_FieldPipe);
            const BufferHandle pBuf = ctx.GetBuffer(prevField);
            const BufferHandle nBuf = ctx.GetBuffer(nextField);
            if (!pipe.IsValid() || !pBuf.IsValid() || !nBuf.IsValid())
                return;

            DescriptorSetDesc dsDesc{};
            dsDesc.layout = m_FieldLayout;
            dsDesc.transient = true;
            dsDesc.debugName = "WeatherContactField.DS0";
            const DescriptorSetHandle ds = m_Device->CreateDescriptorSet(dsDesc);
            if (!ds.IsValid())
                return;

            m_Device->UpdateStorageBufferBinding(ds, 0u, pBuf, 0u, 0u);
            m_Device->UpdateStorageBufferBinding(ds, 1u, nBuf, 0u, 0u);
            m_Device->UpdateStorageBufferBinding(ds, 2u, stampUpload.Buffer, stampUpload.Offset,
                                                 std::max<uint64>(stampCount, 1u) * sizeof(WeatherContactStampGPU));
            m_Device->UpdateStorageBufferBinding(ds, 3u, paramUpload.Buffer, paramUpload.Offset,
                                                 sizeof(WeatherContactParamsGPU));

            ctx.Cmd->SetPipeline(pipe);
            ctx.Cmd->BindDescriptorSet(0u, ds, pipe);
            ctx.Cmd->Dispatch((res + 7u) / 8u, (res + 7u) / 8u, 1u);
        });
    return pass.IsValid();
}

bool WeatherContactFieldPass::DeclareSplashStep(RenderGraph::RGFrame& frame,
                                                const RenderGraph::RGBuffer splashParticles,
                                                const RenderGraph::RGTexture depthTex,
                                                const RenderGraph::RGTexture normalTex,
                                                const RainSplashParamsGPU& params,
                                                const RenderGraph::RGBuffer outCounters)
{
    if (!m_Initialized || !m_Device || !splashParticles.IsValid() || !depthTex.IsValid() ||
        !normalTex.IsValid() || !outCounters.IsValid())
        return false;

    const uint32 maxSplashes = static_cast<uint32>(params.countsAndSeed.x);
    if (maxSplashes == 0u)
        return false;

    const RenderGraph::RGUploadRing::Alloc paramUpload = frame.AllocUpload(sizeof(RainSplashParamsGPU));
    if (!paramUpload.Valid())
        return false;
    std::memcpy(paramUpload.Ptr, &params, sizeof(RainSplashParamsGPU));

    const RenderGraph::RGPass zeroPass = frame.AddPass(
        "RainSplashZeroCounters",
        static_cast<int32_t>(PassPhase::kEarlySetup) + 1,
        [outCounters](RenderGraph::RGPassBuilder& builder)
        {
            builder.Write(outCounters, RenderGraph::RGBufferWrite::CopyDst);
        },
        [outCounters](RenderGraph::RGContext& ctx)
        {
            if (!ctx.Cmd)
                return;
            const BufferHandle cBuf = ctx.GetBuffer(outCounters);
            if (cBuf.IsValid())
                ctx.Cmd->FillBuffer(cBuf, 0u, sizeof(WeatherCounterGPU), 0u);
        });

    const RenderGraph::RGPass pass = frame.AddPass(
        "RainSurfaceSplash",
        static_cast<int32_t>(PassPhase::kEarlySetup) + 1,
        [this, splashParticles, depthTex, normalTex, outCounters](RenderGraph::RGPassBuilder& builder)
        {
            builder.UsePipeline(m_SplashPipe);
            builder.Write(splashParticles, RenderGraph::RGBufferWrite::Storage);
            builder.Read(depthTex, RenderGraph::RGTextureRead::SampledCompute);
            builder.Read(normalTex, RenderGraph::RGTextureRead::SampledCompute);
            builder.Write(outCounters, RenderGraph::RGBufferWrite::Storage);
        },
        [this, splashParticles, depthTex, normalTex, outCounters, paramUpload, maxSplashes](RenderGraph::RGContext& ctx)
        {
            if (!ctx.Cmd)
                return;

            const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(m_SplashPipe);
            const BufferHandle sBuf = ctx.GetBuffer(splashParticles);
            const TextureHandle dTex = ctx.GetTexture(depthTex);
            const TextureHandle nTex = ctx.GetTexture(normalTex);
            const BufferHandle cBuf = ctx.GetBuffer(outCounters);
            if (!pipe.IsValid() || !sBuf.IsValid() || !dTex.IsValid() || !nTex.IsValid() || !cBuf.IsValid())
                return;

            DescriptorSetDesc dsDesc{};
            dsDesc.layout = m_SplashLayout;
            dsDesc.transient = true;
            dsDesc.debugName = "RainSurfaceSplash.DS0";
            const DescriptorSetHandle ds = m_Device->CreateDescriptorSet(dsDesc);
            if (!ds.IsValid())
                return;

            m_Device->UpdateStorageBufferBinding(ds, 0u, sBuf, 0u, 0u);
            m_Device->UpdateCombinedImageSamplerBinding(ds, 1u, dTex, m_LinearSampler);
            m_Device->UpdateCombinedImageSamplerBinding(ds, 2u, nTex, m_LinearSampler);
            m_Device->UpdateStorageBufferBinding(ds, 3u, paramUpload.Buffer, paramUpload.Offset,
                                                 sizeof(RainSplashParamsGPU));
            m_Device->UpdateStorageBufferBinding(ds, 4u, cBuf, 0u, sizeof(WeatherCounterGPU));

            ctx.Cmd->SetPipeline(pipe);
            ctx.Cmd->BindDescriptorSet(0u, ds, pipe);
            ctx.Cmd->Dispatch((maxSplashes + 63u) / 64u, 1u, 1u);
        });
    return zeroPass.IsValid() && pass.IsValid();
}

bool WeatherContactFieldPass::DeclareDripStep(RenderGraph::RGFrame& frame,
                                              const RenderGraph::RGBuffer dripParticles,
                                              const std::span<const WeatherDripEmitterGPU> emitters,
                                              const RainDripParamsGPU& params,
                                              const RenderGraph::RGBuffer outCounters)
{
    if (!m_Initialized || !m_Device || !dripParticles.IsValid() || emitters.empty() || !outCounters.IsValid())
        return false;

    const uint32 maxDrips = static_cast<uint32>(params.windAndCounts.w);
    if (maxDrips == 0u)
        return false;

    RainDripParamsGPU finalParams = params;
    finalParams.emitterInfo.x = static_cast<float>(emitters.size());

    const size_t emBytes = emitters.size() * sizeof(WeatherDripEmitterGPU);
    const RenderGraph::RGUploadRing::Alloc emUpload = frame.AllocUpload(emBytes);
    const RenderGraph::RGUploadRing::Alloc paramUpload = frame.AllocUpload(sizeof(RainDripParamsGPU));
    if (!emUpload.Valid() || !paramUpload.Valid())
        return false;
    std::memcpy(emUpload.Ptr, emitters.data(), emBytes);
    std::memcpy(paramUpload.Ptr, &finalParams, sizeof(RainDripParamsGPU));

    const uint32 emitterCount = static_cast<uint32>(emitters.size());

    const RenderGraph::RGPass zeroPass = frame.AddPass(
        "RainDripZeroCounters",
        static_cast<int32_t>(PassPhase::kEarlySetup) + 2,
        [outCounters](RenderGraph::RGPassBuilder& builder)
        {
            builder.Write(outCounters, RenderGraph::RGBufferWrite::CopyDst);
        },
        [outCounters](RenderGraph::RGContext& ctx)
        {
            if (!ctx.Cmd)
                return;
            const BufferHandle cBuf = ctx.GetBuffer(outCounters);
            if (cBuf.IsValid())
                ctx.Cmd->FillBuffer(cBuf, 0u, sizeof(WeatherCounterGPU), 0u);
        });

    const RenderGraph::RGPass pass = frame.AddPass(
        "RainDrip",
        static_cast<int32_t>(PassPhase::kEarlySetup) + 2,
        [this, dripParticles, outCounters](RenderGraph::RGPassBuilder& builder)
        {
            builder.UsePipeline(m_DripPipe);
            builder.Write(dripParticles, RenderGraph::RGBufferWrite::Storage);
            builder.Write(outCounters, RenderGraph::RGBufferWrite::Storage);
        },
        [this, dripParticles, outCounters, emUpload, paramUpload, emitterCount, maxDrips](RenderGraph::RGContext& ctx)
        {
            if (!ctx.Cmd)
                return;

            const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(m_DripPipe);
            const BufferHandle dBuf = ctx.GetBuffer(dripParticles);
            const BufferHandle cBuf = ctx.GetBuffer(outCounters);
            if (!pipe.IsValid() || !dBuf.IsValid() || !cBuf.IsValid())
                return;

            DescriptorSetDesc dsDesc{};
            dsDesc.layout = m_DripLayout;
            dsDesc.transient = true;
            dsDesc.debugName = "RainDrip.DS0";
            const DescriptorSetHandle ds = m_Device->CreateDescriptorSet(dsDesc);
            if (!ds.IsValid())
                return;

            m_Device->UpdateStorageBufferBinding(ds, 0u, dBuf, 0u, 0u);
            m_Device->UpdateStorageBufferBinding(ds, 1u, emUpload.Buffer, emUpload.Offset,
                                                 static_cast<uint64>(emitterCount) * sizeof(WeatherDripEmitterGPU));
            m_Device->UpdateStorageBufferBinding(ds, 2u, paramUpload.Buffer, paramUpload.Offset,
                                                 sizeof(RainDripParamsGPU));
            m_Device->UpdateStorageBufferBinding(ds, 3u, cBuf, 0u, sizeof(WeatherCounterGPU));

            ctx.Cmd->SetPipeline(pipe);
            ctx.Cmd->BindDescriptorSet(0u, ds, pipe);
            ctx.Cmd->Dispatch((maxDrips + 63u) / 64u, 1u, 1u);
        });
    return zeroPass.IsValid() && pass.IsValid();
}

namespace
{
RenderGraph::RGTexture CreateWeatherFallbackNormalTex(RenderGraph::RGFrame& frame, uint32_t viewId)
{
    const auto upload = frame.AllocUpload(sizeof(Mathematics::Vector4), 16u);
    if (!upload.Valid())
        return {};
    const Mathematics::Vector4 upNormal{0.0f, 1.0f, 0.0f, 0.0f};
    std::memcpy(upload.Ptr, &upNormal, sizeof(upNormal));

    TextureDesc td{};
    td.width = 1u;
    td.height = 1u;
    td.mipLevels = 1u;
    td.arrayLayers = 1u;
    td.format = static_cast<uint32_t>(TextureFormat::R32G32B32A32_FLOAT);
    td.usage = static_cast<uint32_t>(TextureUsage::ShaderResource | TextureUsage::TransferDst);
    td.debugName = "WeatherContact.FallbackNormal";
    const RenderGraph::RGTexture tex =
        frame.CreateTexture(("WeatherContact.FallbackNormal." + std::to_string(viewId)).c_str(), td);
    if (!tex.IsValid())
        return {};

    frame.AddPass(
        "WeatherContact.FallbackNormalUpload", PassPhase::kEarlySetup,
        [tex](RenderGraph::RGPassBuilder& p) { p.Write(tex, RenderGraph::RGTextureWrite::CopyDst); },
        [upload, tex](RenderGraph::RGContext& ctx)
        {
            if (ctx.Cmd)
                ctx.Cmd->CopyBufferToTextureSubresource(upload.Buffer, ctx.GetTexture(tex), 0u, 0u, 1u, 1u,
                                                       upload.Offset, sizeof(Mathematics::Vector4), 1u, 0u, 0u, 0u,
                                                       ResourceState::CopyDest);
        });
    return tex;
}
} // namespace

WeatherContactFeature::~WeatherContactFeature()
{
    Shutdown();
}

void WeatherContactFeature::Shutdown()
{
    m_Pass.Shutdown();
    m_Runtime.Clear();
    m_Device = nullptr;
}

void WeatherContactFeature::OnDeviceRebuilt(IDevice* device)
{
    m_Pass.Shutdown();
    m_Runtime.Clear();
    m_Device = device;
}

void WeatherContactFeature::SetWorldConfig(const uint64_t worldId, const WeatherContactWorldConfig& config)
{
    WorldEntry& entry = m_Worlds.GetOrInsert(worldId);
    entry.config = config;
    entry.config.gridRes = std::clamp(config.gridRes, 8u, 256u);
    entry.config.cellSize = std::max(config.cellSize, 0.05f);
    entry.config.maxSplashes = std::max(config.maxSplashes, 1u);
    entry.config.maxDrips = std::max(config.maxDrips, 1u);
    entry.configured = true;
}

void WeatherContactFeature::SetWorldStamps(const uint64_t worldId, std::vector<WeatherContactStampGPU> stamps)
{
    WorldEntry& entry = m_Worlds.GetOrInsert(worldId);
    entry.stamps = std::move(stamps);
    entry.configured = true;
}

void WeatherContactFeature::SetWorldDripEmitters(const uint64_t worldId, std::vector<WeatherDripEmitterGPU> emitters)
{
    WorldEntry& entry = m_Worlds.GetOrInsert(worldId);
    entry.dripEmitters = std::move(emitters);
    entry.configured = true;
}

void WeatherContactFeature::ClearWorld(const uint64_t worldId)
{
    m_Worlds.Erase(worldId);
    m_Runtime.Erase(worldId);
}

bool WeatherContactFeature::HasWorldData(const uint64_t worldId) const
{
    const WorldEntry* entry = m_Worlds.Find(worldId);
    return entry && entry->configured;
}

bool WeatherContactFeature::DeclareFrame(RenderGraph::RGFrame& frame,
                                         IDevice& device,
                                         const uint64_t worldId,
                                         const uint32_t viewId,
                                         const Mathematics::Vector3& focusPos,
                                         const Mathematics::Matrix4x4& invViewProj,
                                         RenderGraph::RGTexture depthTex,
                                         RenderGraph::RGTexture normalTex,
                                         const float rainIntensity,
                                         const float deltaTime)
{
    const WorldEntry* entry = m_Worlds.Find(worldId);
    if (!entry || !entry->configured)
        return false;

    if (m_Device != &device)
        OnDeviceRebuilt(&device);
    if (!m_Pass.IsInitialized() && !m_Pass.Initialize(device))
        return false;

    const WeatherContactWorldConfig& cfg = entry->config;
    const size_t cellCount = static_cast<size_t>(cfg.gridRes) * cfg.gridRes;
    const size_t fieldBytes = cellCount * sizeof(Mathematics::Vector4);
    const size_t splashBytes = static_cast<size_t>(cfg.maxSplashes) * sizeof(WeatherSplashParticleGPU);
    const size_t dripBytes = static_cast<size_t>(cfg.maxDrips) * sizeof(WeatherDripParticleGPU);

    BufferDesc fDesc{fieldBytes,
                     static_cast<uint32>(BufferUsage::Storage | BufferUsage::TransferDst),
                     BufferMemoryUsage::DeviceLocal};
    BufferDesc sDesc{splashBytes,
                     static_cast<uint32>(BufferUsage::Storage | BufferUsage::TransferDst),
                     BufferMemoryUsage::DeviceLocal};
    BufferDesc dDesc{dripBytes,
                     static_cast<uint32>(BufferUsage::Storage | BufferUsage::TransferDst),
                     BufferMemoryUsage::DeviceLocal};
    BufferDesc cDesc{sizeof(WeatherCounterGPU),
                     static_cast<uint32>(BufferUsage::Storage | BufferUsage::TransferDst | BufferUsage::TransferSrc),
                     BufferMemoryUsage::DeviceLocal};

    const std::string f0Name = "WeatherContact.Field0." + std::to_string(worldId);
    const std::string f1Name = "WeatherContact.Field1." + std::to_string(worldId);
    const std::string splashName = "WeatherContact.Splashes." + std::to_string(worldId);
    const std::string dripName = "WeatherContact.Drips." + std::to_string(worldId);
    const std::string cntName = "WeatherContact.Counters." + std::to_string(worldId);

    bool initF0 = false;
    bool initF1 = false;
    bool initSplash = false;
    bool initDrip = false;
    bool initCnt = false;
    const RenderGraph::RGBuffer field0 = frame.ImportPersistentBuffer(f0Name.c_str(), fDesc, &initF0);
    const RenderGraph::RGBuffer field1 = frame.ImportPersistentBuffer(f1Name.c_str(), fDesc, &initF1);
    const RenderGraph::RGBuffer splashRG = frame.ImportPersistentBuffer(splashName.c_str(), sDesc, &initSplash);
    const RenderGraph::RGBuffer dripRG = frame.ImportPersistentBuffer(dripName.c_str(), dDesc, &initDrip);
    const RenderGraph::RGBuffer cntRG = frame.ImportPersistentBuffer(cntName.c_str(), cDesc, &initCnt);
    if (!field0.IsValid() || !field1.IsValid() || !splashRG.IsValid() || !dripRG.IsValid() || !cntRG.IsValid())
        return false;

    if (initF0)
        frame.AddBufferZeroInit(field0, "WeatherContact.ZeroField0");
    if (initF1)
        frame.AddBufferZeroInit(field1, "WeatherContact.ZeroField1");
    if (initSplash)
        frame.AddBufferZeroInit(splashRG, "WeatherContact.ZeroSplashes");
    if (initDrip)
        frame.AddBufferZeroInit(dripRG, "WeatherContact.ZeroDrips");
    if (initCnt)
        frame.AddBufferZeroInit(cntRG, "WeatherContact.ZeroCounters");

    WorldRuntime& rt = m_Runtime.GetOrInsert(worldId);
    const WeatherContactWindow win =
        ComputeWeatherContactWindow({focusPos.x, focusPos.z}, cfg.cellSize, cfg.gridRes, rt.prevMinXZ, rt.hasPrevWindow);
    rt.prevMinXZ = win.minXZ;
    rt.hasPrevWindow = true;

    const float clampedDt = std::clamp(deltaTime, 1.0e-4f, 0.1f);
    WeatherContactParamsGPU fieldParams{};
    fieldParams.gridOriginCellRes =
        Mathematics::Vector4(win.minXZ.x, win.minXZ.y, cfg.cellSize, static_cast<float>(cfg.gridRes));
    fieldParams.waveParams = Mathematics::Vector4(clampedDt, cfg.waveSpeed, cfg.waveDamping, cfg.spongeCells);
    fieldParams.decayParams = Mathematics::Vector4(cfg.trailDecay, cfg.foamDecay, cfg.rainWetRate * rainIntensity, 0.0f);
    fieldParams.scrollAndCounts = Mathematics::Vector4(win.scrollCells.x, win.scrollCells.y,
                                                       static_cast<float>(entry->stamps.size()), cfg.maxHeight);

    const RenderGraph::RGBuffer prevRG = (rt.pingPong == 0u) ? field0 : field1;
    const RenderGraph::RGBuffer nextRG = (rt.pingPong == 0u) ? field1 : field0;

    if (!m_Pass.DeclareFieldStep(frame, prevRG, nextRG, entry->stamps, fieldParams))
        return false;
    frame.MarkOutput(nextRG);

    if (depthTex.IsValid() && rainIntensity > 0.0f)
    {
        RenderGraph::RGTexture effectiveNormal = normalTex;
        if (!effectiveNormal.IsValid())
            effectiveNormal = CreateWeatherFallbackNormalTex(frame, viewId);
        if (effectiveNormal.IsValid())
        {
            RainSplashParamsGPU splashParams{};
            splashParams.invViewProj = invViewProj;
            splashParams.simParams = Mathematics::Vector4(clampedDt, 9.8f, rainIntensity, 0.65f);
            splashParams.countsAndSeed =
                Mathematics::Vector4(static_cast<float>(cfg.maxSplashes), static_cast<float>(rt.frameIndex), 0.45f, 0.08f);
            if (m_Pass.DeclareSplashStep(frame, splashRG, depthTex, effectiveNormal, splashParams, cntRG))
            {
                frame.MarkOutput(splashRG);
                frame.MarkOutput(cntRG);
            }
        }
    }

    if (!entry->dripEmitters.empty())
    {
        RainDripParamsGPU dripParams{};
        dripParams.simParams = Mathematics::Vector4(clampedDt, 9.8f, cfg.groundY, std::max(rainIntensity, 0.1f));
        dripParams.windAndCounts = Mathematics::Vector4(cfg.windVel.x, cfg.windVel.y, cfg.windVel.z,
                                                        static_cast<float>(cfg.maxDrips));
        dripParams.emitterInfo =
            Mathematics::Vector4(static_cast<float>(entry->dripEmitters.size()), static_cast<float>(rt.frameIndex), 3.0f, 0.0f);
        if (m_Pass.DeclareDripStep(frame, dripRG, entry->dripEmitters, dripParams, cntRG))
        {
            frame.MarkOutput(dripRG);
            frame.MarkOutput(cntRG);
        }
    }

    rt.pingPong = 1u - rt.pingPong;
    ++rt.frameIndex;
    ++m_DispatchedFrameCount;
    return true;
}

} // namespace GameEngine::Engine::Renderer
