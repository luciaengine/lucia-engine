#include "Engine/Rendering/Pipeline/DeviceTemporalUpscale.h"

#include "Engine/Rendering/ExposureReadbackFeature.h"
#include "Engine/Rendering/PostProcessSettings.h"
#include "Engine/Rendering/RenderServices.h"

#include "Logger/Logger.h"
#include "Mathematics/Vector2.h"
#include "Mathematics/Vector4.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/NamedDescriptorWriter.h"
#include "Rendering/Materials/MaterialHelper.h"
#include "Rendering/Passes/NextGenRenderOptions.h"

#include <string>

namespace GameEngine::Engine::Renderer::Pipeline
{
using namespace ::GameEngine::Rendering;

namespace
{

// std140 mirror of temporal_upscale_prepare.comp TemporalUpscalePrepareParams.
struct PrepareParamsCPU
{
    Mathematics::Matrix4x4 InvViewProj;
    Mathematics::Matrix4x4 PrevViewProj;
    Mathematics::Vector4 Extent; // xy = internal size, zw = 1 / internal size
    // x = reference pre-exposure, y = stationary scene (0/1), z = static exposure, w = auto exposure (0/1)
    Mathematics::Vector4 Params;
};
static_assert(sizeof(PrepareParamsCPU) == 160, "must match temporal_upscale_prepare.comp TemporalUpscalePrepareParams");

// Mirror of temporal_upscale_restore.comp's push constants.
struct RestorePushConstants
{
    Mathematics::Vector2 Extent;
    float ReferencePreExposure = 1.0f;
    uint32_t SpatialFallback = 0;
};
static_assert(sizeof(RestorePushConstants) == 16, "must match temporal_upscale_restore.comp PC");

constexpr uint32_t kGroupSize = 8;

uint32_t GroupCount(uint32_t extent)
{
    return (extent + kGroupSize - 1) / kGroupSize;
}

TextureDesc StorageTextureDesc(uint32_t width, uint32_t height, TextureFormat format, const char* debugName)
{
    TextureDesc desc{};
    desc.width = width;
    desc.height = height;
    desc.mipLevels = 1;
    desc.arrayLayers = 1;
    desc.sampleCount = 1;
    desc.format = static_cast<uint32_t>(format);
    desc.usage = static_cast<uint32_t>(TextureUsage::UnorderedAccess | TextureUsage::ShaderResource);
    desc.debugName = debugName;
    return desc;
}

// The newest pre-exposure the CPU read back for the view, 1 before the first copy lands.
float ReadReferencePreExposure(ViewDeclare& d)
{
    auto* readback = d.Services.GetFeature<ExposureReadbackFeature>();
    if (readback == nullptr)
        return 1.0f;
    readback->SetReadbackEnabled(d.View.id, true);
    float preExposure = 1.0f;
    return readback->TryResolvePreExposure(d.View.id, preExposure) ? preExposure : 1.0f;
}

} // namespace

DeviceTemporalUpscale::~DeviceTemporalUpscale()
{
    if (m_Device != nullptr && m_LinearSampler.IsValid())
        m_Device->DestroySampler(m_LinearSampler);
    if (m_Device != nullptr && m_Sampler.IsValid())
        m_Device->DestroySampler(m_Sampler);
}

void DeviceTemporalUpscale::SetEngineConventions(TemporalUpscalerFrame& frame, float jitterX, float jitterY,
                                                 uint32_t renderWidth, uint32_t renderHeight)
{
    // ApplyNdcJitter adds +JitterX texels to the image in X and +JitterY texels in Y-up NDC, which is
    // -JitterY in the upscaler's Y-down pixels.
    frame.JitterX = jitterX;
    frame.JitterY = -jitterY;
    // Viewport UV, current minus previous, to pixels, previous minus current.
    frame.MotionScaleX = -static_cast<float>(renderWidth);
    frame.MotionScaleY = -static_cast<float>(renderHeight);
}

void DeviceTemporalUpscale::Forget(uint32_t viewId)
{
    m_Upscalers.Erase(viewId);
    m_DenoisedUpscalers.Erase(viewId);
}

bool DeviceTemporalUpscale::EnsureLoaded(IDevice* device)
{
    if (m_PreparePipelineId.IsValid() && m_RestorePipelineId.IsValid() && m_Sampler.IsValid() && m_LinearSampler.IsValid())
        return true;
    std::string error;
    if (!m_PreparePipelineId.IsValid())
        m_PreparePipelineId = MaterialHelper::InternComputePackage(*device, "Shaders/temporal_upscale_prepare.shaderpkg",
                                                                   "TemporalUpscalePrepare", m_PrepareMeta,
                                                                   m_PrepareSet0Layout, &error);
    if (m_PreparePipelineId.IsValid() && !m_RestorePipelineId.IsValid())
        m_RestorePipelineId = MaterialHelper::InternComputePackage(*device, "Shaders/temporal_upscale_restore.shaderpkg",
                                                                   "TemporalUpscaleRestore", m_RestoreMeta,
                                                                   m_RestoreSet0Layout, &error);
    if (!m_Sampler.IsValid())
    {
        m_Sampler = device->CreateSampler(SamplerDesc::PointClamp("TemporalUpscale.PointClamp"));
        m_Device = device;
    }
    if (!m_LinearSampler.IsValid())
        m_LinearSampler = device->CreateSampler(SamplerDesc::MaterialLinearClamp("TemporalUpscale.LinearClamp"));
    return m_LinearSampler.IsValid() && m_PreparePipelineId.IsValid() && m_RestorePipelineId.IsValid() && m_Sampler.IsValid();
}

bool DeviceTemporalUpscale::EnsurePrepareDepthLoaded(IDevice* device)
{
    if (!device)
        return false;
    if (!m_PrepareDepthPipelineId.IsValid())
        m_PrepareDepthPipelineId = MaterialHelper::InternComputePackage(
            *device, "Shaders/temporal_upscale_prepare_depth.shaderpkg", "TemporalUpscalePrepareDepth",
            m_PrepareDepthMeta, m_PrepareDepthSet0Layout);
    return m_PrepareDepthPipelineId.IsValid();
}

bool DeviceTemporalUpscale::EnsureUnpackGbufferLoaded(IDevice* device)
{
    if (!device)
        return false;
    if (!m_UnpackGbufferPipelineId.IsValid())
        m_UnpackGbufferPipelineId = MaterialHelper::InternComputePackage(
            *device, "Shaders/temporal_denoised_gbuffer_unpack.shaderpkg", "TemporalDenoisedGbufferUnpack",
            m_UnpackGbufferMeta, m_UnpackGbufferSet0Layout);
    return m_UnpackGbufferPipelineId.IsValid() && m_UnpackGbufferMeta != nullptr;
}

void DeviceTemporalUpscale::RequestPipelinesAhead(IDevice& device, uint32_t viewId, bool includePreparedDepth,
                                                  bool includeDenoisedUnpack)
{
    if (!EnsureLoaded(&device))
        return;
    if (m_PreparePipelineId.IsValid())
        device.RequestComputePipeline(m_PreparePipelineId);
    if (m_RestorePipelineId.IsValid())
        device.RequestComputePipeline(m_RestorePipelineId);

    const auto* existing = m_Upscalers.Find(viewId);
    const bool needsPreparedDepth =
        includePreparedDepth ||
        (existing != nullptr && *existing && (*existing)->Upscaler && (*existing)->Upscaler->RequiresPreparedDepth());
    if (needsPreparedDepth && EnsurePrepareDepthLoaded(&device))
        device.RequestComputePipeline(m_PrepareDepthPipelineId);

    const bool needsDenoisedUnpack =
        includeDenoisedUnpack ||
        ::GameEngine::Rendering::Passes::GetDenoisedUpscaleMode() != ::GameEngine::Rendering::Passes::DenoisedUpscaleMode::Off;
    if (needsDenoisedUnpack && EnsureUnpackGbufferLoaded(&device))
        device.RequestComputePipeline(m_UnpackGbufferPipelineId);
}

std::shared_ptr<DeviceTemporalUpscale::ViewUpscaler> DeviceTemporalUpscale::AcquireUpscaler(IDevice& device, uint32_t viewId,
                                                                         const TemporalUpscalerDesc& desc,
                                                                         bool& outCreated)
{
    outCreated = false;
    if (const auto* existing = m_Upscalers.Find(viewId); existing != nullptr && (*existing)->Desc == desc)
    {
        if (!(*existing)->Failed)
            return *existing;
        m_RefusedDesc = desc;
        m_HasRefusedDesc = true;
        return nullptr;
    }
    if (m_HasRefusedDesc && m_RefusedDesc == desc)
        return nullptr;
    auto upscaler = device.CreateTemporalUpscaler(desc);
    if (!upscaler)
    {
        m_RefusedDesc = desc;
        m_HasRefusedDesc = true;
        m_Upscalers.Erase(viewId);
        return nullptr;
    }
    auto entry = std::make_shared<ViewUpscaler>();
    entry->Desc = desc;
    entry->Upscaler = std::move(upscaler);
    m_Upscalers.GetOrInsert(viewId) = entry;
    outCreated = true;
    return entry;
}

std::shared_ptr<DeviceTemporalUpscale::ViewDenoisedUpscaler> DeviceTemporalUpscale::AcquireDenoisedUpscaler(
    IDevice& device, uint32_t viewId, const TemporalDenoisedUpscalerDesc& desc, bool& outCreated)
{
    outCreated = false;
    if (const auto* existing = m_DenoisedUpscalers.Find(viewId); existing != nullptr && (*existing)->Desc == desc)
    {
        if (!(*existing)->Failed)
            return *existing;
        m_RefusedDenoisedDesc = desc;
        m_HasRefusedDenoisedDesc = true;
        return nullptr;
    }
    if (m_HasRefusedDenoisedDesc && m_RefusedDenoisedDesc == desc)
        return nullptr;
    auto upscaler = device.CreateTemporalDenoisedUpscaler(desc);
    if (!upscaler)
    {
        m_RefusedDenoisedDesc = desc;
        m_HasRefusedDenoisedDesc = true;
        m_DenoisedUpscalers.Erase(viewId);
        return nullptr;
    }
    auto entry = std::make_shared<ViewDenoisedUpscaler>();
    entry->Desc = desc;
    entry->Upscaler = std::move(upscaler);
    m_DenoisedUpscalers.GetOrInsert(viewId) = entry;
    outCreated = true;
    return entry;
}

bool DeviceTemporalUpscale::TryDeclareDenoised(ViewDeclare& d, const Inputs& inputs)
{
    const auto mode = ::GameEngine::Rendering::Passes::GetDenoisedUpscaleMode();
    if (mode == ::GameEngine::Rendering::Passes::DenoisedUpscaleMode::Off)
        return false;
    if (!inputs.AlbedoMetallic.IsValid() || !inputs.NormalRoughness.IsValid())
        return false;

    IDevice* device = d.Services.GetDevice();
    if (!EnsureUnpackGbufferLoaded(device))
        return false;

    TemporalDenoisedUpscalerDesc desc{};
    desc.InputWidth = inputs.RenderWidth;
    desc.InputHeight = inputs.RenderHeight;
    desc.OutputWidth = inputs.OutputWidth;
    desc.OutputHeight = inputs.OutputHeight;
    desc.DepthFormat = static_cast<TextureFormat>(d.Frame.Graph().ResourceDesc(inputs.Depth.Id).Format);
    desc.DiffuseAlbedoFormat = TextureFormat::R16G16B16A16_FLOAT;
    desc.SpecularAlbedoFormat = TextureFormat::R16G16B16A16_FLOAT;
    desc.NormalFormat = TextureFormat::R16G16B16A16_FLOAT;
    desc.RoughnessFormat = TextureFormat::R16_FLOAT;
    if (inputs.ReactiveMask.IsValid())
        desc.ReactiveMaskFormat = static_cast<TextureFormat>(d.Frame.Graph().ResourceDesc(inputs.ReactiveMask.Id).Format);

    bool created = false;
    const auto upscaler = AcquireDenoisedUpscaler(*device, static_cast<uint32_t>(d.View.id), desc, created);
    if (!upscaler)
        return false;

    const float referencePreExposure = ReadReferencePreExposure(d);
    const RenderGraph::RGTexture color = d.Frame.CreateTexture(
        "TemporalDenoised.Color",
        StorageTextureDesc(inputs.RenderWidth, inputs.RenderHeight, desc.ColorFormat, "TemporalDenoised.Color"));
    const RenderGraph::RGTexture motion = d.Frame.CreateTexture(
        "TemporalDenoised.Motion",
        StorageTextureDesc(inputs.RenderWidth, inputs.RenderHeight, desc.MotionFormat, "TemporalDenoised.Motion"));
    const RenderGraph::RGTexture exposure = d.Frame.CreateTexture(
        "TemporalDenoised.Exposure",
        StorageTextureDesc(1, 1, TextureFormat::R16_FLOAT, "TemporalDenoised.Exposure"));
    const RenderGraph::RGTexture diffuseAlbedo = d.Frame.CreateTexture(
        "TemporalDenoised.DiffuseAlbedo",
        StorageTextureDesc(inputs.RenderWidth, inputs.RenderHeight, desc.DiffuseAlbedoFormat,
                           "TemporalDenoised.DiffuseAlbedo"));
    const RenderGraph::RGTexture specularAlbedo = d.Frame.CreateTexture(
        "TemporalDenoised.SpecularAlbedo",
        StorageTextureDesc(inputs.RenderWidth, inputs.RenderHeight, desc.SpecularAlbedoFormat,
                           "TemporalDenoised.SpecularAlbedo"));
    const RenderGraph::RGTexture normal = d.Frame.CreateTexture(
        "TemporalDenoised.Normal",
        StorageTextureDesc(inputs.RenderWidth, inputs.RenderHeight, desc.NormalFormat, "TemporalDenoised.Normal"));
    const RenderGraph::RGTexture roughness = d.Frame.CreateTexture(
        "TemporalDenoised.Roughness",
        StorageTextureDesc(inputs.RenderWidth, inputs.RenderHeight, desc.RoughnessFormat, "TemporalDenoised.Roughness"));
    TextureDesc upscaledDesc =
        StorageTextureDesc(inputs.OutputWidth, inputs.OutputHeight, desc.OutputFormat, "TemporalDenoised.Output");
    upscaledDesc.usage |= static_cast<uint32_t>(TextureUsage::RenderTarget);
    const RenderGraph::RGTexture upscaled = d.Frame.CreateTexture("TemporalDenoised.Output", upscaledDesc);
    if (!color.IsValid() || !motion.IsValid() || !exposure.IsValid() || !diffuseAlbedo.IsValid() ||
        !specularAlbedo.IsValid() || !normal.IsValid() || !roughness.IsValid() || !upscaled.IsValid())
    {
        return false;
    }

    auto* status = d.Frame.AllocatePassData<FrameStatus>();
    if (!DeclarePrepare(d, inputs, {color, motion, exposure, {}}, referencePreExposure, status))
        return false;

    const RenderGraph::RGTexture albedoMetallic = inputs.AlbedoMetallic;
    const RenderGraph::RGTexture normalRoughness = inputs.NormalRoughness;
    const uint32_t width = inputs.RenderWidth;
    const uint32_t height = inputs.RenderHeight;
    d.Frame.AddComputePass(
        d.PassName("TemporalDenoisedUnpack").c_str(), Rendering::PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& p)
        {
            p.UsePipeline(m_UnpackGbufferPipelineId);
            p.Read(albedoMetallic, RenderGraph::RGTextureRead::Sampled);
            p.Read(normalRoughness, RenderGraph::RGTextureRead::Sampled);
            p.Write(diffuseAlbedo, RenderGraph::RGTextureWrite::Storage);
            p.Write(specularAlbedo, RenderGraph::RGTextureWrite::Storage);
            p.Write(normal, RenderGraph::RGTextureWrite::Storage);
            p.Write(roughness, RenderGraph::RGTextureWrite::Storage);
        },
        [this, albedoMetallic, normalRoughness, diffuseAlbedo, specularAlbedo, normal, roughness, width,
         height](RenderGraph::RGContext& ctx)
        {
            IDevice* dev = ctx.GetDevice();
            if (dev == nullptr || ctx.Cmd == nullptr || !m_UnpackGbufferMeta)
                return;
            DescriptorSetDesc setDesc{};
            setDesc.layout = m_UnpackGbufferSet0Layout;
            setDesc.transient = true;
            setDesc.debugName = "TemporalDenoisedUnpack.Set0";
            const DescriptorSetHandle set = dev->CreateDescriptorSet(setDesc);
            if (!set.IsValid())
                return;
            dev->UpdateStorageImageBinding(set, 0, ctx.GetTexture(diffuseAlbedo));
            dev->UpdateStorageImageBinding(set, 1, ctx.GetTexture(specularAlbedo));
            dev->UpdateStorageImageBinding(set, 2, ctx.GetTexture(normal));
            dev->UpdateStorageImageBinding(set, 3, ctx.GetTexture(roughness));
            NamedDescriptorWriter writer(dev, set, *m_UnpackGbufferMeta, 0);
            writer.AddCombinedImageSampler("uAlbedoMetallic", ctx.GetTexture(albedoMetallic), m_Sampler);
            writer.AddCombinedImageSampler("uNormalRoughness", ctx.GetTexture(normalRoughness), m_Sampler);
            writer.Flush();
            const PipelineHandle pipeline = ctx.GetOrCreatePipelineVariant(m_UnpackGbufferPipelineId);
            if (!pipeline.IsValid())
                return;
            struct PushConstants
            {
                uint32_t Width;
                uint32_t Height;
                uint32_t Pad0;
                uint32_t Pad1;
            } pc{width, height, 0u, 0u};
            ctx.Cmd->SetPipeline(pipeline);
            ctx.Cmd->BindDescriptorSet(0, set, pipeline);
            ctx.Cmd->SetPushConstants(pc);
            ctx.Cmd->Dispatch(GroupCount(width), GroupCount(height), 1);
        });

    TemporalDenoisedUpscalerFrame frame{};
    frame.WorldToView = inputs.ViewMatrix;
    frame.ViewToClip = inputs.ProjMatrix;
    frame.JitterX = inputs.JitterX;
    frame.JitterY = -inputs.JitterY;
    frame.MotionScaleX = -static_cast<float>(inputs.RenderWidth);
    frame.MotionScaleY = -static_cast<float>(inputs.RenderHeight);
    frame.PreExposure = referencePreExposure;
    frame.Reset = created || !inputs.HistoryValid;
    frame.DepthReversed = true;

    const RenderGraph::RGTexture depth = inputs.Depth;
    const RenderGraph::RGTexture reactiveMask = inputs.ReactiveMask;
    d.Frame.AddComputePass(
        d.PassName("TemporalDenoisedUpscale").c_str(), Rendering::PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& p)
        {
            p.Read(color, RenderGraph::RGTextureRead::Sampled);
            p.Read(depth, RenderGraph::RGTextureRead::Sampled);
            p.Read(motion, RenderGraph::RGTextureRead::Sampled);
            p.Read(diffuseAlbedo, RenderGraph::RGTextureRead::Sampled);
            p.Read(specularAlbedo, RenderGraph::RGTextureRead::Sampled);
            p.Read(normal, RenderGraph::RGTextureRead::Sampled);
            p.Read(roughness, RenderGraph::RGTextureRead::Sampled);
            p.Read(exposure, RenderGraph::RGTextureRead::Sampled);
            if (reactiveMask.IsValid())
                p.Read(reactiveMask, RenderGraph::RGTextureRead::Sampled);
            p.Write(upscaled, RenderGraph::RGTextureWrite::Storage);
            p.OnSubmitted([upscaler, status] { upscaler->HasSubmittedHistory = status->Encoded; });
        },
        [upscaler, status, frame, color, depth, motion, diffuseAlbedo, specularAlbedo, normal, roughness,
         reactiveMask, exposure, upscaled](RenderGraph::RGContext& ctx)
        {
            if (ctx.Cmd == nullptr || !status->Prepared || upscaler->Failed)
            {
                upscaler->Failed = true;
                return;
            }
            TemporalDenoisedUpscalerFrame encoded = frame;
            encoded.Reset |= !upscaler->HasSubmittedHistory;
            upscaler->HasSubmittedHistory = false;
            encoded.Color = ctx.GetTexture(color);
            encoded.Depth = ctx.GetTexture(depth);
            encoded.Motion = ctx.GetTexture(motion);
            encoded.DiffuseAlbedo = ctx.GetTexture(diffuseAlbedo);
            encoded.SpecularAlbedo = ctx.GetTexture(specularAlbedo);
            encoded.Normal = ctx.GetTexture(normal);
            encoded.Roughness = ctx.GetTexture(roughness);
            if (reactiveMask.IsValid())
                encoded.ReactiveMask = ctx.GetTexture(reactiveMask);
            encoded.Exposure = ctx.GetTexture(exposure);
            encoded.Output = ctx.GetTexture(upscaled);
            status->Encoded = upscaler->Upscaler->Encode(*ctx.Cmd, encoded);
            upscaler->Failed = !status->Encoded;
        });

    DeclareRestore(d, inputs, upscaled, referencePreExposure, status);
    return true;
}

bool DeviceTemporalUpscale::Declare(ViewDeclare& d, const Inputs& inputs)
{
    IDevice* device = d.Services.GetDevice();
    if (device == nullptr || !inputs.Color.IsValid() || !inputs.Depth.IsValid() || !inputs.Motion.IsValid() ||
        !inputs.Output.IsValid() || !inputs.Exposure.IsValid() || !EnsureLoaded(device))
        return false;

    if (TryDeclareDenoised(d, inputs))
        return true;

    TemporalUpscalerDesc desc{};
    desc.InputWidth = inputs.RenderWidth;
    desc.InputHeight = inputs.RenderHeight;
    desc.OutputWidth = inputs.OutputWidth;
    desc.OutputHeight = inputs.OutputHeight;
    desc.DepthFormat = static_cast<TextureFormat>(d.Frame.Graph().ResourceDesc(inputs.Depth.Id).Format);
    if (inputs.ReactiveMask.IsValid())
        desc.ReactiveMaskFormat = static_cast<TextureFormat>(d.Frame.Graph().ResourceDesc(inputs.ReactiveMask.Id).Format);
    bool created = false;
    const auto upscaler =
        AcquireUpscaler(*device, static_cast<uint32_t>(d.View.id), desc, created);
    if (!upscaler)
        return false;

    RenderGraph::RGTexture preparedDepth{};
    if (upscaler->Upscaler->RequiresPreparedDepth())
    {
        if (!EnsurePrepareDepthLoaded(device))
            return false;
        preparedDepth = d.Frame.CreateTexture("TemporalUpscale.Depth", StorageTextureDesc(
            inputs.RenderWidth, inputs.RenderHeight, TextureFormat::R32_FLOAT, "TemporalUpscale.Depth"));
        if (!preparedDepth.IsValid())
            return false;
    }

    const float referencePreExposure = ReadReferencePreExposure(d);
    const RenderGraph::RGTexture color = d.Frame.CreateTexture(
        "TemporalUpscale.Color",
        StorageTextureDesc(inputs.RenderWidth, inputs.RenderHeight, desc.ColorFormat, "TemporalUpscale.Color"));
    const RenderGraph::RGTexture motion = d.Frame.CreateTexture(
        "TemporalUpscale.Motion",
        StorageTextureDesc(inputs.RenderWidth, inputs.RenderHeight, desc.MotionFormat, "TemporalUpscale.Motion"));
    TextureDesc upscaledDesc =
        StorageTextureDesc(inputs.OutputWidth, inputs.OutputHeight, desc.OutputFormat, "TemporalUpscale.Output");
    upscaledDesc.usage |= static_cast<uint32_t>(TextureUsage::RenderTarget);
    const RenderGraph::RGTexture upscaled = d.Frame.CreateTexture("TemporalUpscale.Output", upscaledDesc);
    const RenderGraph::RGTexture exposure = d.Frame.CreateTexture(
        "TemporalUpscale.Exposure", StorageTextureDesc(1, 1, TextureFormat::R16_FLOAT, "TemporalUpscale.Exposure"));
    if (!color.IsValid() || !motion.IsValid() || !upscaled.IsValid() || !exposure.IsValid())
        return false;

    auto* status = d.Frame.AllocatePassData<FrameStatus>();
    if (!DeclarePrepare(d, inputs, {color, motion, exposure, preparedDepth}, referencePreExposure, status))
        return false;

    TemporalUpscalerFrame frame{};
    SetEngineConventions(frame, inputs.JitterX, inputs.JitterY, inputs.RenderWidth, inputs.RenderHeight);
    frame.FrameTimeMilliseconds = inputs.FrameTimeMilliseconds;
    frame.CameraNearMeters = inputs.CameraNearMeters;
    frame.CameraFarMeters = inputs.CameraFarMeters;
    frame.VerticalFovRadians = inputs.VerticalFovRadians;
    frame.PreExposure = referencePreExposure;
    frame.Reset = created || !inputs.HistoryValid;
    const RenderGraph::RGTexture depth = preparedDepth.IsValid() ? preparedDepth : inputs.Depth;
    const RenderGraph::RGTexture reactiveMask = inputs.ReactiveMask;
    d.Frame.AddComputePass(
        d.PassName("TemporalUpscale").c_str(), Rendering::PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& p)
        {
            p.Read(color, RenderGraph::RGTextureRead::Sampled);
            p.Read(depth, RenderGraph::RGTextureRead::Sampled);
            p.Read(motion, RenderGraph::RGTextureRead::Sampled);
            p.Read(exposure, RenderGraph::RGTextureRead::Sampled);
            if (reactiveMask.IsValid())
                p.Read(reactiveMask, RenderGraph::RGTextureRead::Sampled);
            p.Write(upscaled, RenderGraph::RGTextureWrite::Storage);
            p.OnSubmitted([upscaler, status] { upscaler->HasSubmittedHistory = status->Encoded; });
        },
        [upscaler, status, frame, color, depth, motion, reactiveMask, exposure, upscaled](RenderGraph::RGContext& ctx)
        {
            if (ctx.Cmd == nullptr || !status->Prepared || upscaler->Failed)
            {
                upscaler->Failed = true;
                return;
            }
            TemporalUpscalerFrame encoded = frame;
            encoded.Reset |= !upscaler->HasSubmittedHistory;
            upscaler->HasSubmittedHistory = false;
            encoded.Color = ctx.GetTexture(color);
            encoded.Depth = ctx.GetTexture(depth);
            encoded.Motion = ctx.GetTexture(motion);
            if (reactiveMask.IsValid())
                encoded.ReactiveMask = ctx.GetTexture(reactiveMask);
            encoded.Exposure = ctx.GetTexture(exposure);
            encoded.Output = ctx.GetTexture(upscaled);
            status->Encoded = upscaler->Upscaler->Encode(*ctx.Cmd, encoded);
            upscaler->Failed = !status->Encoded;
        });

    DeclareRestore(d, inputs, upscaled, referencePreExposure, status);
    return true;
}

bool DeviceTemporalUpscale::DeclarePrepare(ViewDeclare& d, const Inputs& inputs, const PreparedTextures& prepared,
                                           float referencePreExposure, FrameStatus* status)
{
    auto params = d.Frame.AllocUpload<PrepareParamsCPU>();
    if (!params.Valid())
        return false;
    PrepareParamsCPU values{};
    values.InvViewProj = inputs.InvViewProj;
    values.PrevViewProj = inputs.PrevViewProj;
    const float width = static_cast<float>(inputs.RenderWidth);
    const float height = static_cast<float>(inputs.RenderHeight);
    values.Extent = Mathematics::Vector4(width, height, 1.0f / width, 1.0f / height);
    // The exposure the tonemap applies, as ViewParamsUploadNode gives it to shaders.
    const PostProcessSettings& post = d.Services.GetEffectivePostProcessSettings(d.View.id, d.View.worldId);
    values.Params = Mathematics::Vector4(referencePreExposure, inputs.StationaryScene ? 1.0f : 0.0f, post.Exposure,
                                         post.IsAutoExposureActive() ? 1.0f : 0.0f);
    *params.Ptr = values;

    const auto pipelineId = prepared.Depth.IsValid() ? m_PrepareDepthPipelineId : m_PreparePipelineId;
    const auto* meta = prepared.Depth.IsValid() ? m_PrepareDepthMeta.get() : m_PrepareMeta.get();
    const Inputs passInputs = inputs;
    d.Frame.AddComputePass(
        d.PassName("TemporalUpscalePrepare").c_str(), Rendering::PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& p)
        {
            p.UsePipeline(pipelineId);
            p.Read(passInputs.Color, RenderGraph::RGTextureRead::Sampled);
            p.Read(passInputs.Depth, RenderGraph::RGTextureRead::Sampled);
            p.Read(passInputs.Motion, RenderGraph::RGTextureRead::Sampled);
            p.Read(passInputs.Exposure.Graph, RenderGraph::RGBufferRead::Storage);
            if (prepared.Depth.IsValid())
                p.Write(prepared.Depth, RenderGraph::RGTextureWrite::Storage);
            p.Write(prepared.Color, RenderGraph::RGTextureWrite::Storage);
            p.Write(prepared.Motion, RenderGraph::RGTextureWrite::Storage);
            p.Write(prepared.Exposure, RenderGraph::RGTextureWrite::Storage);
        },
        [this, pipelineId, meta, passInputs, prepared, status, buffer = params.Buffer, offset = params.Offset](RenderGraph::RGContext& ctx)
        {
            IDevice* device = ctx.GetDevice();
            if (device == nullptr || ctx.Cmd == nullptr || !meta)
                return;
            DescriptorSetDesc setDesc{};
            setDesc.layout = prepared.Depth.IsValid() ? m_PrepareDepthSet0Layout : m_PrepareSet0Layout;
            setDesc.transient = true;
            setDesc.debugName = "TemporalUpscalePrepare.Set0";
            const DescriptorSetHandle set = device->CreateDescriptorSet(setDesc);
            if (!set.IsValid())
                return;
            device->UpdateStorageImageBinding(set, 0, ctx.GetTexture(prepared.Color));
            device->UpdateStorageImageBinding(set, 1, ctx.GetTexture(prepared.Motion));
            device->UpdateStorageImageBinding(set, 7, ctx.GetTexture(prepared.Exposure));
            if (prepared.Depth.IsValid())
                device->UpdateStorageImageBinding(set, 8, ctx.GetTexture(prepared.Depth));
            NamedDescriptorWriter writer(device, set, *meta, 0);
            bool bound = writer.TryAddCombinedImageSampler("uSceneColor", ctx.GetTexture(passInputs.Color), m_Sampler);
            bound &= writer.TryAddCombinedImageSampler("uDepth", ctx.GetTexture(passInputs.Depth), m_Sampler);
            bound &= writer.TryAddCombinedImageSampler("uMV", ctx.GetTexture(passInputs.Motion), m_Sampler);
            bound &= writer.TryAddStorageBuffer("uExposure", passInputs.Exposure.Buffer, passInputs.Exposure.Offset,
                                                passInputs.Exposure.Size);
            bound &= writer.TryAddUniformBuffer("Prepare", buffer, offset, sizeof(PrepareParamsCPU));
            if (!bound)
            {
                if (!m_WarnedBindingMismatch)
                {
                    m_WarnedBindingMismatch = true;
                    Logger::Log::Error("DeviceTemporalUpscale: a descriptor name does not match "
                                       "temporal_upscale_prepare reflection; the pass does not run");
                }
                return;
            }
            writer.Flush();
            const PipelineHandle pipeline = ctx.GetOrCreatePipelineVariant(pipelineId);
            if (!pipeline.IsValid())
                return;
            ctx.Cmd->SetPipeline(pipeline);
            ctx.Cmd->BindDescriptorSet(0, set, pipeline);
            ctx.Cmd->Dispatch(GroupCount(passInputs.RenderWidth), GroupCount(passInputs.RenderHeight), 1);
            status->Prepared = true;
        });
    return true;
}

void DeviceTemporalUpscale::DeclareRestore(ViewDeclare& d, const Inputs& inputs, RenderGraph::RGTexture upscaled,
                                           float referencePreExposure, FrameStatus* status)
{
    RestorePushConstants constants{};
    constants.Extent = Mathematics::Vector2(static_cast<float>(inputs.OutputWidth), static_cast<float>(inputs.OutputHeight));
    constants.ReferencePreExposure = referencePreExposure;
    const RenderGraph::RGTexture scene = inputs.Color;
    const RenderGraph::RGTexture output = inputs.Output;
    const PipelineBufferBindingRG exposure = inputs.Exposure;
    d.Frame.AddComputePass(
        d.PassName("TemporalUpscaleRestore").c_str(), Rendering::PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& p)
        {
            p.UsePipeline(m_RestorePipelineId);
            p.Read(scene, RenderGraph::RGTextureRead::Sampled);
            p.Read(upscaled, RenderGraph::RGTextureRead::Sampled);
            p.Read(exposure.Graph, RenderGraph::RGBufferRead::Storage);
            p.Write(output, RenderGraph::RGTextureWrite::Storage);
        },
        [this, status, scene, upscaled, output, exposure, constants](RenderGraph::RGContext& ctx)
        {
            IDevice* device = ctx.GetDevice();
            if (device == nullptr || ctx.Cmd == nullptr || !m_RestoreMeta)
                return;
            DescriptorSetDesc setDesc{};
            setDesc.layout = m_RestoreSet0Layout;
            setDesc.transient = true;
            setDesc.debugName = "TemporalUpscaleRestore.Set0";
            const DescriptorSetHandle set = device->CreateDescriptorSet(setDesc);
            if (!set.IsValid())
                return;
            device->UpdateStorageImageBinding(set, 0, ctx.GetTexture(output));
            NamedDescriptorWriter writer(device, set, *m_RestoreMeta, 0);
            bool bound = writer.TryAddCombinedImageSampler("uUpscaled", ctx.GetTexture(status->Encoded ? upscaled : scene), m_LinearSampler);
            bound &= writer.TryAddStorageBuffer("uExposure", exposure.Buffer, exposure.Offset, exposure.Size);
            if (!bound)
            {
                if (!m_WarnedBindingMismatch)
                {
                    m_WarnedBindingMismatch = true;
                    Logger::Log::Error("DeviceTemporalUpscale: a descriptor name does not match "
                                       "temporal_upscale_restore reflection; the pass does not run");
                }
                return;
            }
            writer.Flush();
            const PipelineHandle pipeline = ctx.GetOrCreatePipelineVariant(m_RestorePipelineId);
            if (!pipeline.IsValid())
                return;
            ctx.Cmd->SetPipeline(pipeline);
            ctx.Cmd->BindDescriptorSet(0, set, pipeline);
            auto push = constants;
            push.SpatialFallback = status->Encoded ? 0u : 1u;
            ctx.Cmd->SetPushConstants(push);
            const uint32_t width = static_cast<uint32_t>(constants.Extent.x);
            const uint32_t height = static_cast<uint32_t>(constants.Extent.y);
            ctx.Cmd->Dispatch(GroupCount(width), GroupCount(height), 1);
        });
}

} // namespace GameEngine::Engine::Renderer::Pipeline
