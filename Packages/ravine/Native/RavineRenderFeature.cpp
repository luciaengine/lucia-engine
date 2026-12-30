#include "RavineRenderFeature.h"

#include "RavineCamera.h"

#include "Engine/Rendering/DrawCommand.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/ViewExposureScale.h"
#include "Logger/Logger.h"
#include "Mathematics/Matrix4x4.h"
#include "Mathematics/Vector4.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Pipeline/PipelineDescTranslator.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Types/StringId.h"

#if defined(GE_RAVINE_HAS_SCENE_SHADERS) && GE_RAVINE_HAS_SCENE_SHADERS
#include "RavineSceneShaders.inl"
#endif

#include <algorithm>
#include <cmath>
#include <cstring>

namespace GameEngine::Ravine
{
namespace
{

struct RavineSceneUBO
{
    Mathematics::Matrix4x4 ViewProjRel;
    Mathematics::Vector4 EyeRelScale;
    Mathematics::Vector4 CamForwardTanX;
    Mathematics::Vector4 CamRightTanY;
    Mathematics::Vector4 CamUpExposure;
    Mathematics::Vector4 JitterParams;
};
static_assert(sizeof(RavineSceneUBO) == 144u,
              "RavineSceneUBO must match ravine_scene_composite.frag (144 bytes)");

bool UploadTextureBytes(Rendering::RenderGraph::RGFrame& frame,
                        const char* passName,
                        Rendering::TextureHandle handle,
                        const char* importName,
                        const std::uint8_t* data,
                        std::uint32_t width,
                        std::uint32_t height,
                        std::uint32_t bytesPerPixel,
                        bool initialized,
                        Rendering::RenderGraph::RGTexture& outRgTex)
{
    if (!handle.IsValid() || !data || width == 0u || height == 0u || bytesPerPixel == 0u)
        return false;

    const std::uint32_t srcPitch = width * bytesPerPixel;
    const std::uint32_t rowPitch = (srcPitch + 255u) & ~255u;
    const std::size_t totalBytes = static_cast<std::size_t>(rowPitch) * height;
    const auto upload = frame.AllocUpload(totalBytes, 256u);
    if (!upload.Valid())
        return false;

    auto* dst = static_cast<std::uint8_t*>(upload.Ptr);
    if (rowPitch == srcPitch)
    {
        std::memcpy(dst, data, totalBytes);
    }
    else
    {
        for (std::uint32_t y = 0; y < height; ++y)
        {
            std::memcpy(dst + static_cast<std::size_t>(y) * rowPitch,
                        data + static_cast<std::size_t>(y) * srcPitch,
                        srcPitch);
        }
    }

    outRgTex = frame.ImportExternalTexture(
        importName, handle,
        initialized ? Rendering::ResourceState::ShaderResource : Rendering::ResourceState::Undefined);
    if (!outRgTex.IsValid())
        return false;

    frame.AddPass(
        passName,
        Rendering::PassPhase::kEarlySetup,
        [outRgTex](Rendering::RenderGraph::RGPassBuilder& p) {
            p.Write(outRgTex, Rendering::RenderGraph::RGTextureWrite::CopyDst);
        },
        [outRgTex, upload, width, height, rowPitch](Rendering::RenderGraph::RGContext& ctx) {
            if (!ctx.Cmd)
                return;
            ctx.Cmd->CopyBufferToTextureSubresource(
                upload.Buffer, ctx.GetTexture(outRgTex), 0u, 0u, width, height,
                upload.Offset, rowPitch, 1u, 0u, 0u, 0u, Rendering::ResourceState::CopyDest);
        });
    return true;
}

} // namespace

RavineRenderFeature::RavineRenderFeature(Engine::Renderer::RenderServices& services)
    : m_ForwardSubscription(services.RegisterForwardEmit(
          [this](Engine::Renderer::ForwardEmitContext& ctx) { EmitDraws(ctx); },
          {.WritesDepth = false, .RequiresFrame = true}))
{
}

RavineRenderFeature::~RavineRenderFeature()
{
    ReleaseGpuState();
}

void RavineRenderFeature::SetActiveEntities(std::uint64_t worldId,
                                            std::vector<RavineSceneEntity> entities)
{
    std::lock_guard<std::mutex> lock(m_EntitiesMutex);
    if (entities.empty())
        m_EntitiesByWorld.erase(worldId);
    else
        m_EntitiesByWorld[worldId] = std::move(entities);
    m_HasActiveEntities.store(!m_EntitiesByWorld.empty(), std::memory_order_relaxed);
}

void RavineRenderFeature::ClearEntities(std::uint64_t worldId)
{
    std::lock_guard<std::mutex> lock(m_EntitiesMutex);
    m_EntitiesByWorld.erase(worldId);
    m_HasActiveEntities.store(!m_EntitiesByWorld.empty(), std::memory_order_relaxed);
}

void RavineRenderFeature::ClearAllEntities()
{
    std::lock_guard<std::mutex> lock(m_EntitiesMutex);
    m_EntitiesByWorld.clear();
    m_HasActiveEntities.store(false, std::memory_order_relaxed);
}

void RavineRenderFeature::DestroyEntityViewTextures(EntityViewTextures& slot)
{
    if (!m_Device)
    {
        slot = {};
        return;
    }
    if (slot.HdrTex.IsValid())
        m_Device->DestroyTexture(slot.HdrTex);
    if (slot.DepthTex.IsValid())
        m_Device->DestroyTexture(slot.DepthTex);
    for (auto& imported : slot.ImportedSlots)
    {
        if (imported.HdrTex.IsValid())
            m_Device->DestroyTexture(imported.HdrTex);
        if (imported.DepthTex.IsValid())
            m_Device->DestroyTexture(imported.DepthTex);
    }
    slot = {};
}

void RavineRenderFeature::ReleaseGpuState()
{
    std::lock_guard<std::mutex> lock(m_TexturesMutex);
    for (auto& [key, slot] : m_EntityViewTextures)
        DestroyEntityViewTextures(slot);
    m_EntityViewTextures.clear();
    m_ViewCaches.clear();

    if (m_Device)
    {
        if (m_TriangleIndices.IsValid())
            m_Device->DestroyBuffer(m_TriangleIndices);
        if (m_LinearSampler.IsValid())
            m_Device->DestroySampler(m_LinearSampler);
        if (m_PointSampler.IsValid())
            m_Device->DestroySampler(m_PointSampler);
    }
    m_TriangleIndices = {};
    m_LinearSampler = {};
    m_PointSampler = {};
    m_PipelineId = {};
    m_ShaderMeta = {};
    m_Device = nullptr;
    m_Initialized = false;
    m_InitFailed = false;
}

void RavineRenderFeature::OnViewReleased(Rendering::ViewId viewId)
{
    std::lock_guard<std::mutex> lock(m_TexturesMutex);
    m_ViewCaches.erase(viewId);
}

void RavineRenderFeature::OnDeviceRebuilt(Rendering::IDevice* device)
{
    ReleaseGpuState();
    m_ZeroCopyUnsupported = false;
    m_Device = device;
}

bool RavineRenderFeature::Initialize(Rendering::IDevice* device)
{
    if (m_Initialized)
        return true;
    if (m_InitFailed || !device)
        return false;

#if !(defined(GE_RAVINE_HAS_SCENE_SHADERS) && GE_RAVINE_HAS_SCENE_SHADERS)
    m_InitFailed = true;
    Logger::Log::Warning("[Ravine] Scene composite shaders were not compiled (glslc missing).");
    return false;
#else
    if (device->PreferredShaderSource() != Rendering::ShaderSourceKind::SpirV)
    {
        m_InitFailed = true;
        return false;
    }

    m_Device = device;

    Rendering::DescriptorSetLayoutDesc set0{};
    set0.debugName = "RavineScene.Set0";
    set0.bindings = {
        {0u, Rendering::DescriptorType::UniformBuffer, 1u, Rendering::kShaderStageFragment},
        {1u, Rendering::DescriptorType::CombinedImageSampler, 1u, Rendering::kShaderStageFragment},
        {2u, Rendering::DescriptorType::CombinedImageSampler, 1u, Rendering::kShaderStageFragment},
    };
    set0.bindings[1].imageFilterableFloat = true;
    set0.bindings[2].imageFilterableFloat = true;

    std::vector<std::uint8_t> vsBytes(
        std::begin(EmbeddedShaders::kRavineSceneCompositeVertSpv),
        std::end(EmbeddedShaders::kRavineSceneCompositeVertSpv));
    std::vector<std::uint8_t> fsBytes(
        std::begin(EmbeddedShaders::kRavineSceneCompositeFragSpv),
        std::end(EmbeddedShaders::kRavineSceneCompositeFragSpv));

    Rendering::PipelineDesc pipe{};
    pipe.type = Rendering::PipelineType::Graphics;
    pipe.vertexShader = std::move(vsBytes);
    pipe.pixelShader = std::move(fsBytes);
    pipe.rasterizationSamples = 1;
    pipe.SetCullingMode(Rendering::CullModeFlagBits::None);
    pipe.EnableDepthTest(true, Rendering::CompareOp::GreaterOrEqual);
    pipe.depthStencilState.depthWriteEnable = true;
    pipe.EnableBlending(true, Rendering::BlendFactor::One, Rendering::BlendFactor::OneMinusSrcAlpha);
    pipe.AddDynamicState(Rendering::DynamicState::Viewport);
    pipe.AddDynamicState(Rendering::DynamicState::Scissor);
    pipe.descriptorSetLayouts.push_back(set0);
    pipe.debugName = "RavineSceneComposite";

    m_PipelineId = Rendering::PipelineDescTranslator::InternGraphics(*device, pipe);
    if (!m_PipelineId.IsValid())
    {
        m_InitFailed = true;
        Logger::Log::Warning("[Ravine] Failed to intern RavineSceneComposite graphics pipeline.");
        return false;
    }

    m_ShaderMeta = {};
    Rendering::DescriptorSetMeta set0Meta{};
    set0Meta.Set = 0u;
    {
        Rendering::DescriptorBindingMeta uboMeta{};
        uboMeta.Binding = 0u;
        uboMeta.Name = "RavineSceneUBO";
        uboMeta.Type = Rendering::ShaderMetaBindingType::kUniformBuffer;
        uboMeta.Count = 1u;
        uboMeta.StagesMask = Rendering::ShaderMetaStage::kFragment;
        set0Meta.Bindings.push_back(std::move(uboMeta));
    }
    {
        Rendering::DescriptorBindingMeta hdrMeta{};
        hdrMeta.Binding = 1u;
        hdrMeta.Name = "uRavineHdr";
        hdrMeta.Type = Rendering::ShaderMetaBindingType::kCombinedImageSampler;
        hdrMeta.Count = 1u;
        hdrMeta.StagesMask = Rendering::ShaderMetaStage::kFragment;
        hdrMeta.Image = Rendering::DescriptorBindingMeta::ImageInfo{.Dim = 2u, .Filtered = true};
        set0Meta.Bindings.push_back(std::move(hdrMeta));
    }
    {
        Rendering::DescriptorBindingMeta depthMeta{};
        depthMeta.Binding = 2u;
        depthMeta.Name = "uRavineDepth";
        depthMeta.Type = Rendering::ShaderMetaBindingType::kCombinedImageSampler;
        depthMeta.Count = 1u;
        depthMeta.StagesMask = Rendering::ShaderMetaStage::kFragment;
        depthMeta.Image = Rendering::DescriptorBindingMeta::ImageInfo{.Dim = 2u, .Filtered = true};
        set0Meta.Bindings.push_back(std::move(depthMeta));
    }
    Rendering::FinalizeSetLayout(set0Meta);
    m_ShaderMeta.Sets.push_back(std::move(set0Meta));

    const std::uint16_t indices[3] = {0u, 1u, 2u};
    Rendering::BufferDesc ibDesc{};
    ibDesc.size = sizeof(indices);
    ibDesc.usage = static_cast<std::uint32_t>(Rendering::BufferUsage::Index);
    ibDesc.memoryUsage = Rendering::BufferMemoryUsage::Upload;
    ibDesc.debugName = "RavineScene.TriIB";
    m_TriangleIndices = device->CreateBuffer(ibDesc);
    if (!m_TriangleIndices.IsValid())
    {
        m_InitFailed = true;
        return false;
    }
    device->UpdateBuffer(m_TriangleIndices, 0u, sizeof(indices), indices);

    m_LinearSampler = device->CreateSampler(
        Rendering::SamplerDesc::MaterialLinearClamp("RavineScene.LinearClamp"));
    m_PointSampler = device->CreateSampler(
        Rendering::SamplerDesc::PointClamp("RavineScene.PointClamp"));
    if (!m_LinearSampler.IsValid() || !m_PointSampler.IsValid())
    {
        m_InitFailed = true;
        return false;
    }

    m_Initialized = true;
    return true;
#endif
}

bool RavineRenderFeature::EnsureEntityViewTextures(std::uint64_t entityKey,
                                                   Rendering::ViewId viewId,
                                                   std::uint32_t width,
                                                   std::uint32_t height,
                                                   EntityViewTextures& outSlot)
{
    if (!m_Device || width == 0u || height == 0u)
        return false;

    const std::uint64_t texKey = MakeTextureKey(entityKey, viewId);
    auto& slot = m_EntityViewTextures[texKey];
    if (!slot.HdrTex.IsValid() || !slot.DepthTex.IsValid() || slot.Width != width || slot.Height != height)
    {
        DestroyEntityViewTextures(slot);

        Rendering::TextureDesc hdrDesc{};
        hdrDesc.width = width;
        hdrDesc.height = height;
        hdrDesc.depth = 1u;
        hdrDesc.mipLevels = 1u;
        hdrDesc.arrayLayers = 1u;
        hdrDesc.sampleCount = 1u;
        hdrDesc.format = static_cast<std::uint32_t>(Rendering::TextureFormat::R16G16B16A16_FLOAT);
        hdrDesc.usage = static_cast<std::uint32_t>(
            Rendering::TextureUsage::ShaderResource | Rendering::TextureUsage::TransferDst);
        hdrDesc.debugName = "RavineScene.Hdr";
        slot.HdrTex = m_Device->CreateTexture(hdrDesc);

        Rendering::TextureDesc depthDesc = hdrDesc;
        depthDesc.format = static_cast<std::uint32_t>(Rendering::TextureFormat::R32_FLOAT);
        depthDesc.debugName = "RavineScene.Depth";
        slot.DepthTex = m_Device->CreateTexture(depthDesc);

        if (!slot.HdrTex.IsValid() || !slot.DepthTex.IsValid())
        {
            DestroyEntityViewTextures(slot);
            return false;
        }
        slot.Width = width;
        slot.Height = height;
        slot.Initialized = false;
    }

    outSlot = slot;
    slot.Initialized = true;
    return true;
}

void RavineRenderFeature::EmitDraws(Engine::Renderer::ForwardEmitContext& context)
{
    if (!context.Services || !context.Frame ||
        context.Purpose != Engine::Renderer::ForwardEmitPurpose::World)
    {
        return;
    }

    auto& services = *context.Services;
    const auto* view = services.Views().FindViewDesc(context.ViewId);
    if (!view || (view->purpose != Rendering::ViewPurpose::EditorScene &&
                  view->purpose != Rendering::ViewPurpose::Game))
    {
        return;
    }

    const auto* camera = services.Views().FindCameraData(view->cameraId);
    if (!camera)
        return;

    std::vector<RavineSceneEntity> entities;
    {
        std::lock_guard<std::mutex> lock(m_EntitiesMutex);
        if (view->worldId == 0u)
        {
            for (const auto& [worldId, list] : m_EntitiesByWorld)
                entities.insert(entities.end(), list.begin(), list.end());
        }
        else
        {
            if (auto it = m_EntitiesByWorld.find(view->worldId); it != m_EntitiesByWorld.end())
                entities = it->second;
            if (auto it = m_EntitiesByWorld.find(0u); it != m_EntitiesByWorld.end())
                entities.insert(entities.end(), it->second.begin(), it->second.end());
        }
    }
    if (entities.empty())
        return;

    if (!m_Initialized && !Initialize(context.Device))
        return;

    const std::uint32_t vpHeight = services.Views().GetViewWorldViewportHeight(context.ViewId);
    const float baseH = static_cast<float>(vpHeight > 0u ? vpHeight : 720u);

    auto& cache = m_ViewCaches[context.ViewId];
    cache.Bindings.clear();
    cache.Bindings.reserve(entities.size());

    const float displayScale =
        Engine::Renderer::ResolveDisplayReferredScale(services, *view, context.TargetPreExposed);

    std::vector<std::uint8_t> hdrBytes;
    std::vector<std::uint8_t> depthBytes;

    for (const auto& entry : entities)
    {
        if (!entry.Session || !entry.Session->IsReady())
            continue;

        RavineCameraMapping mapping{};
        if (!MapLuciaCameraToRavine(*camera, entry.Position, entry.Rotation, entry.Scale, mapping))
            continue;

        const float scale = std::clamp(entry.ResolutionScale, 0.25f, 1.0f);
        const std::uint32_t maxDim = (scale >= 1.0f) ? 1920u : 1280u;
        float rH = std::max(64.0f, baseH * scale);
        float rW = rH * mapping.Aspect;
        if (rW > static_cast<float>(maxDim))
        {
            rW = static_cast<float>(maxDim);
            rH = std::max(64.0f, rW / mapping.Aspect);
        }
        if (rH > static_cast<float>(maxDim))
        {
            rH = static_cast<float>(maxDim);
            rW = std::max(64.0f, rH * mapping.Aspect);
        }
        const std::uint32_t renderW = std::max(64u, static_cast<std::uint32_t>(std::lround(rW)));
        const std::uint32_t renderH = std::max(64u, static_cast<std::uint32_t>(std::lround(rH)));

        RavineRenderRequest req{};
        req.ViewKey = static_cast<std::uint64_t>(context.ViewId);
        req.Eye = mapping.EyeRavine;
        req.Forward = mapping.ForwardRavine;
        req.Up = mapping.UpRavine;
        req.FovYRad = mapping.FovYRad;
        req.DtSeconds = entry.Session->ConsumeFrameDt(context.FrameIndex, entry.DtSeconds);
        req.Width = renderW;
        req.Height = renderH;
        req.IncludeSky = entry.IncludeSky;
        req.UpstreamFilmic = entry.UpstreamFilmicLook;
        req.RenderPreview = false;
        req.ExposureScale = entry.ExposureScale;

        Rendering::TextureHandle boundHdrTex{};
        Rendering::TextureHandle boundDepthTex{};
        Rendering::RenderGraph::RGTexture hdrRG{};
        Rendering::RenderGraph::RGTexture depthRG{};
        bool usedZeroCopy = false;

#if defined(__APPLE__) && defined(GE_RAVINE_HAS_RUST)
        if (m_Device && !m_ZeroCopyUnsupported)
        {
            RavineNativeTexturePair pair{};
            if (entry.Session->RenderGpuOnly(req, pair) && pair.HdrTexture && pair.DepthTexture)
            {
                std::lock_guard<std::mutex> lock(m_TexturesMutex);
                auto& texSlot = m_EntityViewTextures[MakeTextureKey(entry.EntityKey, context.ViewId)];
                if (texSlot.ImportedW != pair.Width || texSlot.ImportedH != pair.Height)
                {
                    for (auto& imported : texSlot.ImportedSlots)
                    {
                        if (imported.HdrTex.IsValid())
                            m_Device->DestroyTexture(imported.HdrTex);
                        if (imported.DepthTex.IsValid())
                            m_Device->DestroyTexture(imported.DepthTex);
                        imported = {};
                    }
                    texSlot.ImportedW = pair.Width;
                    texSlot.ImportedH = pair.Height;
                }

                ImportedRingSlot* matched = nullptr;
                ImportedRingSlot* empty = nullptr;
                for (auto& imported : texSlot.ImportedSlots)
                {
                    if (imported.HdrTex.IsValid() && imported.DepthTex.IsValid() &&
                        imported.HdrPtr == pair.HdrTexture &&
                        imported.DepthPtr == pair.DepthTexture)
                    {
                        matched = &imported;
                        break;
                    }
                    if (!empty && !imported.HdrTex.IsValid() && !imported.DepthTex.IsValid())
                        empty = &imported;
                }

                if (!matched)
                {
                    ImportedRingSlot& target = empty ? *empty : texSlot.ImportedSlots[0];
                    if (target.HdrTex.IsValid())
                        m_Device->DestroyTexture(target.HdrTex);
                    if (target.DepthTex.IsValid())
                        m_Device->DestroyTexture(target.DepthTex);
                    target = {};

                    Rendering::IDevice::ExternalNativeTextureDesc hdrDesc{};
                    hdrDesc.NativeDevice = pair.Device;
                    hdrDesc.NativeTexture = pair.HdrTexture;
                    hdrDesc.Width = pair.Width;
                    hdrDesc.Height = pair.Height;
                    hdrDesc.Format = Rendering::TextureFormat::R16G16B16A16_FLOAT;
                    hdrDesc.Usage = Rendering::TextureUsage::ShaderResource;
                    hdrDesc.DebugName = "Ravine.SceneHdr.External";

                    Rendering::IDevice::ExternalNativeTextureDesc depthDesc{};
                    depthDesc.NativeDevice = pair.Device;
                    depthDesc.NativeTexture = pair.DepthTexture;
                    depthDesc.Width = pair.Width;
                    depthDesc.Height = pair.Height;
                    depthDesc.Format = Rendering::TextureFormat::R32_FLOAT;
                    depthDesc.Usage = Rendering::TextureUsage::ShaderResource;
                    depthDesc.DebugName = "Ravine.SceneDepth.External";

                    target.HdrTex = m_Device->ImportExternalNativeTexture(hdrDesc);
                    target.DepthTex = m_Device->ImportExternalNativeTexture(depthDesc);
                    if (target.HdrTex.IsValid() && target.DepthTex.IsValid())
                    {
                        target.HdrPtr = pair.HdrTexture;
                        target.DepthPtr = pair.DepthTexture;
                        matched = &target;
                    }
                    else
                    {
                        if (target.HdrTex.IsValid())
                            m_Device->DestroyTexture(target.HdrTex);
                        if (target.DepthTex.IsValid())
                            m_Device->DestroyTexture(target.DepthTex);
                        target = {};
                        m_ZeroCopyUnsupported = true;
                    }
                }

                if (matched && matched->HdrTex.IsValid() && matched->DepthTex.IsValid())
                {
                    if (pair.Queue == nullptr || !m_Device->SynchronizeExternalNativeQueue(pair.Queue))
                        entry.Session->WaitIdle();
                    hdrRG = context.Frame->ImportExternalTexture(
                        "Ravine.SceneHdr", matched->HdrTex,
                        Rendering::ResourceState::ShaderResource);
                    depthRG = context.Frame->ImportExternalTexture(
                        "Ravine.SceneDepth", matched->DepthTex,
                        Rendering::ResourceState::ShaderResource);
                    boundHdrTex = matched->HdrTex;
                    boundDepthTex = matched->DepthTex;
                    usedZeroCopy = true;
                }
            }
        }
#endif

        if (!usedZeroCopy)
        {
            if (!entry.Session->RenderHdrAndDepth(req, hdrBytes, depthBytes) ||
                hdrBytes.empty() || depthBytes.empty())
            {
                continue;
            }

            EntityViewTextures texSlot{};
            {
                std::lock_guard<std::mutex> lock(m_TexturesMutex);
                if (!EnsureEntityViewTextures(entry.EntityKey, context.ViewId, renderW, renderH, texSlot))
                    continue;
            }

            if (!UploadTextureBytes(*context.Frame, "Ravine.SceneHdrUpload", texSlot.HdrTex,
                                    "Ravine.SceneHdr", hdrBytes.data(), renderW, renderH, 8u,
                                    texSlot.Initialized, hdrRG) ||
                !UploadTextureBytes(*context.Frame, "Ravine.SceneDepthUpload", texSlot.DepthTex,
                                    "Ravine.SceneDepth", depthBytes.data(), renderW, renderH, 4u,
                                    texSlot.Initialized, depthRG))
            {
                continue;
            }
            boundHdrTex = texSlot.HdrTex;
            boundDepthTex = texSlot.DepthTex;
        }

        entry.Session->SetZeroCopyActive(usedZeroCopy);

        const auto uboAlloc = context.Frame->AllocUpload(sizeof(RavineSceneUBO), 256u);
        if (!uboAlloc.Valid())
            continue;

        const std::uint32_t vpW = std::max(1u, static_cast<std::uint32_t>(std::lround(baseH * mapping.Aspect)));
        const std::uint32_t vpH = std::max(1u, static_cast<std::uint32_t>(std::lround(baseH)));
        const Rendering::CameraData jitteredCam = services.Views().ResolveJitteredCameraData(
            context.ViewId, context.FrameIndex, vpW, vpH);
        const auto* aa = services.Views().FindViewAntiAliasing(context.ViewId);
        const Mathematics::Vector4 jitterParams =
            (aa && aa->Enabled && aa->NdcFrozen)
                ? Mathematics::Vector4{-0.5f * aa->NdcJitterX, 0.5f * aa->NdcJitterY, 0.0f, 0.0f}
                : Mathematics::Vector4{0.0f, 0.0f, 0.0f, 0.0f};

        auto* ubo = static_cast<RavineSceneUBO*>(uboAlloc.Ptr);
        ubo->ViewProjRel = jitteredCam.viewProjRel;
        ubo->EyeRelScale = {mapping.EyeRel.x, mapping.EyeRel.y, mapping.EyeRel.z, mapping.UniformScale};
        ubo->CamForwardTanX = {mapping.CamForwardW.x, mapping.CamForwardW.y, mapping.CamForwardW.z,
                               mapping.TanHalfFovX};
        ubo->CamRightTanY = {mapping.CamRightW.x, mapping.CamRightW.y, mapping.CamRightW.z,
                             mapping.TanHalfFovY};
        ubo->CamUpExposure = {mapping.CamUpW.x, mapping.CamUpW.y, mapping.CamUpW.z, displayScale};
        ubo->JitterParams = jitterParams;

        auto& storage = cache.Bindings.emplace_back();
        storage.Buffers = {{
            {HashStringId("RavineSceneUBO"), uboAlloc.Buffer, uboAlloc.Offset, sizeof(RavineSceneUBO)},
        }};
        storage.Textures = {{
            {HashStringId("uRavineHdr"), boundHdrTex, m_LinearSampler},
            {HashStringId("uRavineDepth"), boundDepthTex, m_PointSampler},
        }};

        Engine::Renderer::DrawCommand cmd{};
        cmd.InternedPipeline = m_PipelineId;
        cmd.PipelineMeta = &m_ShaderMeta;
        cmd.Geometry.AltGeom.IB = m_TriangleIndices;
        cmd.Geometry.AltGeom.IndexType = Rendering::IndexType::Uint16;
        cmd.IndexCount = 3u;
        cmd.InstanceCount = 1u;
        cmd.Bindings.Buffers = storage.Buffers;
        cmd.Bindings.Textures = storage.Textures;

        services.EmitForwardSampledRead(*context.Frame, context.ViewId, hdrRG);
        services.EmitForwardSampledRead(*context.Frame, context.ViewId, depthRG);
        services.EmitForwardCommand(context.ViewId, cmd, Engine::Renderer::ForwardDrawDepth::ColourPass);
        services.NotifyUnversionedMotion(context.ViewId);
    }
}

} // namespace GameEngine::Ravine
