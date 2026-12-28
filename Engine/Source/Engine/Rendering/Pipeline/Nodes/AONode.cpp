#include "Engine/Rendering/Pipeline/Nodes/AONode.h"

#include "Engine/Rendering/ContactShadowFeature.h"
#include "Engine/Rendering/Pipeline/Nodes/PipelineNodeUtils.h"
#include "Engine/Rendering/WorldDistanceField.h"
#include "Rendering/Camera/CameraTypes.h"
#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/MaterialSystem.h"
#include "Engine/Rendering/PostProcessSettings.h"
#include "Engine/Rendering/RenderOrigin.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/SceneAccelerationStructureService.h"
#include "Logger/Logger.h"
#include "Mathematics/MatrixOps.h"
#include "Mathematics/Vector4.h"
#include "Rendering/Common/Utils.h"
#include "Rendering/Core/NamedDescriptorWriter.h"
#include "Rendering/Core/NamedPushConstantWriter.h"
#include "Rendering/Core/Pipeline/PipelineTypes.h"
#include "Rendering/Materials/MaterialHelper.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"

#include <cstring>

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <initializer_list>
#include <iterator>
#include <nlohmann/json.hpp>
#include <string>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{
using namespace ::GameEngine::Rendering;

namespace
{
enum class Access
{
    Sampled,
    StorageRead,
    StorageWrite
};
struct Binding
{
    const char* Name;
    RenderGraph::RGTexture Texture;
    Access Usage;
    uint32_t Mip = ~0u;
};
// The temporal pass binds the most: current, raw sweep, guide, depth, history,
// history surface and the two outputs.
constexpr size_t kMaxBindings = 8;
struct PassBindings
{
    std::array<Binding, kMaxBindings> Items{};
    size_t Count = 0;
    PassBindings(std::initializer_list<Binding> bindings)
    {
        assert(bindings.size() <= Items.size());
        for (const auto& binding : bindings)
            Items.at(Count++) = binding;
    }
};
// GtaoQualitySettings::MaxDepthMip caps the chain, so mip pass names are literals.
constexpr const char* kDepthMipPassNames[] = {"GTAODepthMip1", "GTAODepthMip2", "GTAODepthMip3",
                                             "GTAODepthMip4", "GTAODepthMip5"};
constexpr char kPoolPrefix[] = "Pipeline.GTAO.View";

struct RtaoPushConstantsCPU
{
    Mathematics::Matrix4x4 InvViewProj;
    Mathematics::Vector4 CameraPosBias;
    float RadiusMeters = 1.5f;
    float Intensity = 1.0f;
    uint32_t SampleCount = 2u;
    uint32_t FrameIndex = 0u;
};
static_assert(sizeof(RtaoPushConstantsCPU) == 96, "Must match RtaoPC in rtao_trace.comp");

bool CameraContinuous(const CameraData& previous, const CameraData& current, float radius)
{
    // The exact move of the eye, rounded once. cameraPos steps by 0.5 m at an Earth radius.
    const Mathematics::Vector3 delta = current.Eye - previous.Eye;
    const float distanceSquared = delta.LengthSquared();
    const float maxTranslation = std::max(2.0f * radius, 1.0f);
    if (distanceSquared > maxTranslation * maxTranslation)
        return false;
    // Projection changes invalidate depth interpretation. Stored cameras are
    // unjittered, so the usual TAA sample sequence does not trigger this gate.
    for (int column = 0; column < 4; ++column)
        for (int row = 0; row < 4; ++row)
            if (std::abs(previous.proj[column][row] - current.proj[column][row]) > 1e-5f)
                return false;
    float rotationTrace = 0.0f;
    for (int column = 0; column < 3; ++column)
        for (int row = 0; row < 3; ++row)
            rotationTrace += previous.view[column][row] * current.view[column][row];
    return (rotationTrace - 1.0f) * 0.5f > 0.9f;
}
} // namespace

bool AONode::Initialize(std::string nodeId, std::string nodeJson, std::string* outError)
{
    m_Id = std::move(nodeId);
    try
    {
        const auto j = nlohmann::json::parse(nodeJson);
        m_OutputKey = j.value("output", std::string(Names::View::GTAO));
        m_Temporal = j.value("temporal", true);
        if (!ParseGtaoQuality(j.value("quality", std::string("medium")), m_Quality))
        {
            if (outError)
                *outError = "GTAO quality must be medium, high or ultra";
            return false;
        }
    }
    catch (const std::exception& e)
    {
        if (outError)
            *outError = std::string("Invalid GTAO settings: ") + e.what();
        return false;
    }
    return true;
}

AONode::~AONode()
{
    if (m_RtaoServices)
    {
        if (auto* sceneAS = m_RtaoServices->EnsureSceneAccelerationStructureService())
        {
            if (m_RtaoTlasSlot.IsValid())
                sceneAS->ReleaseTlasChannel(m_RtaoTlasSlot);
            sceneAS->RetireBufferDeferred(m_RtaoInstanceBuf);
            sceneAS->RetireBufferDeferred(m_RtaoMatBuf);
        }
    }
    m_RtaoInstanceCap = 0u;
    m_RtaoMatCap = 0u;
}

EffectiveAOMode AONode::SelectMode(const PostProcessSettings& settings, const IDevice* device)
{
    const bool supportsRt = device && device->GetCapabilities().supportsRayQuery;
    return Rendering::ResolveEffectiveAOMode(static_cast<uint32>(settings.AOMode), supportsRt);
}

void AONode::Declare(RenderPipelineInstance& instance, const PipelineDeclareContext&)
{
    if (auto* dev = instance.GetRenderServices().GetDevice())
        LoadShaders(dev);
}

AONode::ViewState& AONode::ViewStateFor(uint32_t viewId)
{
    auto [it, inserted] = m_Views.try_emplace(viewId);
    if (inserted)
    {
        const std::string base = kPoolPrefix + std::to_string(viewId);
        it->second.OutputPool = base;
        it->second.DepthMipsPool = base + ".DepthMips";
        it->second.HistoryPool = {base + ".History0", base + ".History1"};
        it->second.SurfacePool = {base + ".Surface0", base + ".Surface1"};
    }
    return it->second;
}

void AONode::DeclareForView(ViewDeclare& d)
{
    GtaoQuality effectiveQuality = m_Quality;
    if (const auto* budget = d.Services.GetDeviceRenderBudget())
        effectiveQuality = std::min(effectiveQuality, budget->AmbientOcclusionQuality);
    const auto quality = GetGtaoQualitySettings(effectiveQuality);
    if (!m_Sampler.IsValid())
        return;
    const auto settings = d.Services.GetEffectivePostProcessSettings(d.View.id, d.View.worldId);
    const uint32_t viewId = static_cast<uint32_t>(d.View.id);
    ViewState& view = ViewStateFor(viewId);

    auto* contactFeature = d.Services.GetFeature<ContactShadowFeature>();
    const SamplerHandle linearSampler = d.Services.Textures().GetSampler(SamplerPreset::LinearClamp);
    bool hasContactShadow = contactFeature && contactFeature->HasReceiver(d.View.worldId) &&
                            m_ContactShadowShader.Pipeline.IsValid() && linearSampler.IsValid();
    if (hasContactShadow && d.View.purpose == ViewPurpose::EditorScene)
    {
        if (auto* device = d.Services.GetDevice(); device && device->BuildsPipelineRequestsOffCallingThread())
        {
            const auto state = device->RequestComputePipeline(m_ContactShadowShader.Pipeline);
            if (state == PipelineBuildState::Pending)
                d.Services.Views().RequestViewFrame(d.View.id);
            hasContactShadow = state == PipelineBuildState::Warm;
        }
    }
    const auto& shadowSettings = d.Services.GetWorldShadowSettings(d.View.worldId);
    auto* wdfFeature = d.Services.GetFeature<WorldDistanceFieldFeature>();
    const bool hasDfao = wdfFeature && wdfFeature->HasWorldData(d.View.worldId) &&
                         shadowSettings.DistanceFieldAO && shadowSettings.DistanceFieldAOIntensity > 1e-4f;
    const bool anyWdfActive = shadowSettings.DistanceFieldShadows || shadowSettings.DistanceFieldAO ||
                              shadowSettings.DistanceFieldLocalShadows;
    bool aoActive = settings.IsAOActive();
    if (aoActive)
    {
        for (size_t i = 0; i < StageCount; ++i)
        {
            if (DispatchesStage(i, quality) && !m_Shaders[i].Pipeline.IsValid())
            {
                aoActive = false;
                break;
            }
        }
    }
    if (!aoActive && !hasContactShadow && !hasDfao)
    {
        if (wdfFeature && wdfFeature->HasWorldData(d.View.worldId) && !anyWdfActive)
        {
            const auto earlyDepth = d.ViewOccluderDepthResolved.IsValid()
                                        ? d.ViewOccluderDepthResolved
                                        : d.ResolveTexture(Names::View::DepthResolved);
            IDevice* dev = d.Services.GetDevice();
            const CameraData* camera = d.Services.Views().FindCameraData(d.View.cameraId);
            if (dev && earlyDepth.IsValid() && camera)
            {
                const auto& ed = d.Frame.Graph().ResourceDesc(earlyDepth.Id);
                if (ed.Width > 0u && ed.Height > 0u)
                {
                    Mathematics::Vector3 sunDir{0.0f, 1.0f, 0.0f};
                    if (const ExtractedLight* sun = SelectPrimaryDirectional(d.Services.GetWorldLights(d.View.worldId)))
                        sunDir = Mathematics::Vector3{-sun->directionWS[0], -sun->directionWS[1], -sun->directionWS[2]}
                                     .NormalizeOr(sunDir);
                    const Mathematics::Vector3 focus{camera->cameraPos.x, camera->cameraPos.y, camera->cameraPos.z};
                    wdfFeature->DeclareFrame(d.Frame, *dev, d.View.worldId, viewId, focus,
                                             Mathematics::Inverse(camera->viewProj), sunDir, earlyDepth, {},
                                             ed.Width, ed.Height);
                }
            }
        }
        view.Committed = {};
        return;
    }
    // The occluders' depth: grass heads neither occlude GTAO nor receive it (DepthResolveNode).
    const auto depth = d.ViewOccluderDepthResolved.IsValid() ? d.ViewOccluderDepthResolved
                                                             : d.ResolveTexture(Names::View::DepthResolved);
    if (!depth.IsValid())
        return;
    const auto& dd = d.Frame.Graph().ResourceDesc(depth.Id);
    const uint32_t w = dd.Width;
    const uint32_t h = dd.Height;
    if (w == 0 || h == 0)
        return;
    if (wdfFeature && wdfFeature->HasWorldData(d.View.worldId) && !anyWdfActive)
    {
        IDevice* dev = d.Services.GetDevice();
        const CameraData* camera = d.Services.Views().FindCameraData(d.View.cameraId);
        if (dev && camera)
        {
            Mathematics::Vector3 sunDir{0.0f, 1.0f, 0.0f};
            if (const ExtractedLight* sun = SelectPrimaryDirectional(d.Services.GetWorldLights(d.View.worldId)))
                sunDir = Mathematics::Vector3{-sun->directionWS[0], -sun->directionWS[1], -sun->directionWS[2]}
                             .NormalizeOr(sunDir);
            const Mathematics::Vector3 focus{camera->cameraPos.x, camera->cameraPos.y, camera->cameraPos.z};
            wdfFeature->DeclareFrame(d.Frame, *dev, d.View.worldId, viewId, focus,
                                     Mathematics::Inverse(camera->viewProj), sunDir, depth, {}, w, h);
        }
    }
    const auto viewParams = d.ResolveBuffer(Names::Res::ViewParams);
    if (!viewParams.IsValid())
        return;
    // Subrect depth has a different UV-to-projection mapping.
    if (d.Services.Views().GetViewLetterbox(d.View.id).active)
        return;

    auto desc = [](uint32_t width, uint32_t height, TextureFormat format)
    {
        TextureDesc result{};
        result.width = width;
        result.height = height;
        result.depth = result.mipLevels = result.arrayLayers = result.sampleCount = 1;
        result.format = static_cast<uint32_t>(format);
        result.usage = static_cast<uint32_t>(TextureUsage::UnorderedAccess | TextureUsage::ShaderResource);
        return result;
    };
    const auto fullDesc = desc(w, h, TextureFormat::R16G16B16A16_FLOAT);

    RenderGraph::RGTexture aoResult{};
    if (!aoActive)
    {
        view.Committed = {};
    }
    else
    {
    const uint32_t aoW = (w + quality.ResolutionDivisor - 1) / quality.ResolutionDivisor;
    const uint32_t aoH = (h + quality.ResolutionDivisor - 1) / quality.ResolutionDivisor;
    uint32_t levels = 1;
    for (uint32_t extent = std::max(w, h); extent > 1 && levels <= quality.MaxDepthMip; extent >>= 1)
        ++levels;
    auto mipDesc = desc(w, h, TextureFormat::R32_FLOAT);
    mipDesc.mipLevels = levels;
    // Pooled ownership also provides stable per-mip storage views.
    const auto depthMips = d.Frame.ImportPersistentTexture(view.DepthMipsPool.c_str(), mipDesc);
    const auto guide = d.Frame.CreateTexture("GTAO.Guide", desc(aoW, aoH, TextureFormat::R32G32_FLOAT));
    const auto aoDesc = desc(aoW, aoH, TextureFormat::R16G16B16A16_FLOAT);
    const auto rawAO = d.Frame.CreateTexture("GTAO.Raw", aoDesc);
    // Half-res AO keeps its temporal history half-res too; only the final
    // upsample allocates a full-res output. Full-res temporal publishes history.
    const bool needsSpatialOutput = quality.ResolutionDivisor == 2 || !m_Temporal;
    const auto spatial = needsSpatialOutput ? d.Frame.ImportPersistentTexture(view.OutputPool.c_str(), fullDesc)
                                            : RenderGraph::RGTexture{};
    const auto denoised = m_Temporal || quality.ResolutionDivisor == 2 ? d.Frame.CreateTexture("GTAO.Denoised", aoDesc) : spatial;
    if (!depthMips.IsValid() || !guide.IsValid() || !rawAO.IsValid() || !denoised.IsValid() ||
        (needsSpatialOutput && !spatial.IsValid()))
        return;

    const uint64_t frame = d.Frame.FrameIndex();
    RenderGraph::RGTexture historyRead{}, historyWrite{}, surfaceRead{}, surfaceWrite{};
    bool historyValid = false;
    if (m_Temporal)
    {
        const auto* currentCamera = d.Services.Views().FindCameraData(d.View.cameraId);
        if (!currentCamera)
            return;
        const GtaoHistoryKey historyKey{w, h, static_cast<uint32_t>(d.View.cameraId), effectiveQuality,
                                        settings.AORadius, settings.AOThickness, settings.AOIntensity, d.View.worldId};
        const uint32_t parity = view.Committed.Parity ^ 1u;
        bool freshAO = false;
        bool freshSurface = false;
        historyWrite = d.Frame.ImportPersistentTexture(view.HistoryPool[parity].c_str(), aoDesc);
        historyRead = d.Frame.ImportPersistentTexture(view.HistoryPool[parity ^ 1u].c_str(), aoDesc, &freshAO);
        const auto surfaceDesc = desc(aoW, aoH, TextureFormat::R32G32_FLOAT);
        surfaceWrite = d.Frame.ImportPersistentTexture(view.SurfacePool[parity].c_str(), surfaceDesc);
        surfaceRead = d.Frame.ImportPersistentTexture(view.SurfacePool[parity ^ 1u].c_str(), surfaceDesc, &freshSurface);
        if (!historyRead.IsValid() || !historyWrite.IsValid() || !surfaceRead.IsValid() || !surfaceWrite.IsValid())
            return;
        historyValid = CanReuseGtaoHistory(view.Committed.WrittenFrame, frame, view.Committed.Key, historyKey,
                                           freshAO || freshSurface,
                                           CameraContinuous(view.Committed.Camera, *currentCamera, settings.AORadius));
        view.Pending = {frame, parity, historyKey, *currentCamera};
    }
    else
        view.Committed = {};

    view.ChainValid = true;
    auto addPass = [&](Stage stage, const char* name, PassBindings bindings, uint32_t width, uint32_t height,
                       bool commitsHistory = false)
    {
        d.Frame.AddComputePass(d.PassName(name).c_str(), PassPhase::kDefault, [&](RenderGraph::RGPassBuilder& p)
                               {
                p.UsePipeline(m_Shaders[stage].Pipeline);
                for (size_t i = 0; i < bindings.Count; ++i)
                {
                    const auto& b = bindings.Items[i];
                    RenderGraph::RGRange range{};
                    if (b.Mip != ~0u) { range.BaseMip = b.Mip; range.MipCount = 1; }
                    if (b.Usage == Access::StorageWrite) p.Write(b.Texture, RenderGraph::RGTextureWrite::Storage, range);
                    else p.Read(b.Texture, b.Usage == Access::Sampled ? RenderGraph::RGTextureRead::Sampled : RenderGraph::RGTextureRead::Storage, range);
                } }, [this, stage, bindings, viewParams, width, height, quality, settings, frame, historyValid, commitsHistory, viewId](RenderGraph::RGContext& ctx)
                               {
                ViewState& view = ViewStateFor(viewId);
                if (!view.ChainValid) return;
                // Set true again only after a complete dispatch was submitted.
                view.ChainValid = false;
                auto* dev = ctx.GetDevice();
                auto* cl = ctx.Cmd;
                if (!dev || !cl) return;
                const auto& shader = m_Shaders[stage];
                auto pipe = ctx.GetOrCreatePipelineVariant(shader.Pipeline);
                if (!pipe.IsValid() || !shader.Meta) return;
                auto ds = dev->CreateDescriptorSet(shader.Set0);
                if (!ds.IsValid()) return;
                NamedDescriptorWriter wd(dev, ds, *shader.Meta, 0);
                if (wd.Has("ViewParams")) wd.AddUniformBuffer("ViewParams", viewParams.Buffer, viewParams.Offset, viewParams.Size);
                for (size_t i = 0; i < bindings.Count; ++i)
                {
                    const auto& b = bindings.Items[i];
                    if (b.Usage == Access::Sampled)
                    {
                        const auto texture = ctx.GetTexture(b.Texture);
                        if (!texture.IsValid()) return;
                        wd.AddCombinedImageSampler(b.Name, texture, m_Sampler);
                    }
                    else
                    {
                        uint32_t slot = 0;
                        DescriptorType type{};
                        if (!Rendering::TryGetSet0BindingByName(*shader.Meta, b.Name, slot, type)) return;
                        if (b.Mip != ~0u)
                        {
                            const auto mipView = ctx.GetOrCreatePooledMipView(b.Texture, b.Mip);
                            if (!mipView.IsValid()) return;
                            dev->UpdateStorageImageBinding(ds, slot, mipView);
                        }
                        else
                        {
                            const auto texture = ctx.GetTexture(b.Texture);
                            if (!texture.IsValid()) return;
                            dev->UpdateStorageImageBinding(ds, slot, texture);
                        }
                    }
                }
                wd.Flush();
                cl->SetPipeline(pipe);
                if (!shader.Meta->PushConstants.empty())
                {
                    NamedPushConstantWriter pcw(*shader.Meta, shader.Meta->PushConstants[0].Name);
                    if (!pcw.IsValid()) return;
                    for (const auto& member : shader.Meta->PushConstants[0].Block.Members)
                    {
                        if (member.Name == "directions") pcw.Add(member.Name, quality.Directions);
                        else if (member.Name == "steps") pcw.Add(member.Name, kGtaoSweepSteps);
                        else if (member.Name == "noiseFrame") pcw.Add(member.Name, m_Temporal ? static_cast<uint32_t>(frame & 7u) : 0u);
                        else if (member.Name == "historyValid") pcw.Add(member.Name, historyValid ? 1u : 0u);
                        else if (member.Name == "frameIndex") pcw.Add(member.Name, static_cast<uint32_t>(frame));
                        else if (!settings.TryWriteField(member.Name, pcw)) return;
                    }
                    pcw.Flush(cl);
                }
                cl->BindDescriptorSet(0, ds, pipe);
                cl->Dispatch((width + 7) / 8, (height + 7) / 8, 1);
                view.ChainValid = true;
                if (commitsHistory) view.Committed = view.Pending; });
    };
    addPass(Prepare, "GTAOPrepare", {{"uDepth", depth, Access::Sampled}, {"uGuide", guide, Access::StorageWrite}, {"uDepthOut", depthMips, Access::StorageWrite, 0}}, aoW, aoH);
    static_assert(GetGtaoQualitySettings(GtaoQuality::Medium).MaxDepthMip <= std::size(kDepthMipPassNames) &&
                      GetGtaoQualitySettings(GtaoQuality::High).MaxDepthMip <= std::size(kDepthMipPassNames) &&
                      GetGtaoQualitySettings(GtaoQuality::Ultra).MaxDepthMip <= std::size(kDepthMipPassNames),
                  "one pass name literal per producible depth mip");
    const IDevice* devPtr = d.Services.GetDevice();
    const bool wantsRtao = SelectMode(settings, devPtr) == EffectiveAOMode::RayTraced && m_RtaoPipeline.IsValid();
    bool dispatchedRtao = false;
    if (wantsRtao)
    {
        SceneAccelerationStructureService::SceneTlasBuildResult tlasRes{};
        if (auto* sceneAS = d.Services.EnsureSceneAccelerationStructureService();
            sceneAS && sceneAS->GetBackend())
        {
            if (!m_RtaoTlasSlot.IsValid())
            {
                m_RtaoTlasSlot = sceneAS->AcquireTlasChannel("RTAO");
                m_RtaoServices = &d.Services;
            }
            if (m_RtaoTlasSlot.IsValid())
            {
                tlasRes = sceneAS->DeclareSceneTlasAndMaterialsRG(
                    d.Frame, m_RtaoTlasSlot, m_RtaoInstanceBuf, m_RtaoInstanceCap, m_RtaoMatBuf, m_RtaoMatCap,
                    "RTAO.ASBuild", &d.Services.Materials());
            }
        }
        const auto* cam = d.Services.Views().FindCameraData(d.View.cameraId);
        if (m_RtaoTlasSlot.IsValid() && tlasRes.TlasBuilt && tlasRes.InstanceCount > 0u && cam)
        {
            RtaoPushConstantsCPU pc{};
            pc.InvViewProj = Mathematics::Matrix4x4(glm::inverse(cam->viewProjRel.GetGLM()));
            pc.CameraPosBias = Mathematics::Vector4{
                cam->cameraPos.x,
                cam->cameraPos.y,
                cam->cameraPos.z,
                std::max(settings.AORtRayBias, 0.0001f)};
            pc.RadiusMeters = settings.AORadius;
            pc.Intensity = settings.AOIntensity;
            pc.SampleCount = static_cast<uint32_t>(std::clamp(settings.AORtSamplesPerPixel, 1, 16));
            pc.FrameIndex = static_cast<uint32_t>(frame);

            const TlasSlotHandle tlas = m_RtaoTlasSlot;
            const RenderGraph::RGAccelerationStructure tlasRG = tlasRes.TlasRG;
            const ComputePipelineId rtaoPipeId = m_RtaoPipeline;
            const DescriptorSetDesc rtaoSet0 = m_RtaoSet0;
            const SamplerHandle sampler = m_Sampler;
            d.Frame.AddComputePass(
                d.PassName("RTAO").c_str(), PassPhase::kDefault,
                [&](RenderGraph::RGPassBuilder& p)
                {
                    p.UsePipeline(rtaoPipeId);
                    if (tlasRG.IsValid())
                        p.Read(tlasRG);
                    p.Read(depth, RenderGraph::RGTextureRead::Sampled);
                    p.Read(guide, RenderGraph::RGTextureRead::Sampled);
                    p.Write(rawAO, RenderGraph::RGTextureWrite::Storage);
                },
                [this, depth, guide, rawAO, aoW, aoH, tlas, rtaoPipeId, rtaoSet0, sampler, pc, viewId](
                    RenderGraph::RGContext& ctx)
                {
                    ViewState& vs = ViewStateFor(viewId);
                    if (!vs.ChainValid) return;
                    vs.ChainValid = false;
                    auto* dev = ctx.GetDevice();
                    auto* cl = ctx.Cmd;
                    if (!dev || !cl) return;
                    const auto pipe = ctx.GetOrCreatePipelineVariant(rtaoPipeId);
                    if (!pipe.IsValid()) return;
                    auto ds = dev->CreateDescriptorSet(rtaoSet0);
                    if (!ds.IsValid()) return;
                    const auto depthTex = ctx.GetTexture(depth);
                    const auto guideTex = ctx.GetTexture(guide);
                    const auto aoTex = ctx.GetTexture(rawAO);
                    if (!depthTex.IsValid() || !guideTex.IsValid() || !aoTex.IsValid()) return;

                    DescriptorSetUpdate tlasUpd{};
                    tlasUpd.binding = 0u;
                    tlasUpd.type = DescriptorType::AccelerationStructure;
                    tlasUpd.accelerationStructures = {tlas};
                    dev->UpdateDescriptorSet(ds, tlasUpd);
                    dev->UpdateCombinedImageSamplers(ds, 1u, std::vector<Rendering::TextureHandle>{depthTex},
                                                     std::vector<Rendering::SamplerHandle>{sampler});
                    dev->UpdateCombinedImageSamplers(ds, 2u, std::vector<Rendering::TextureHandle>{guideTex},
                                                     std::vector<Rendering::SamplerHandle>{sampler});
                    dev->UpdateStorageImageBinding(ds, 3u, aoTex);

                    cl->SetPipeline(pipe);
                    cl->SetPushConstants(pc);
                    cl->BindDescriptorSet(0, ds, pipe);
                    cl->Dispatch((aoW + 7u) / 8u, (aoH + 7u) / 8u, 1u);
                    vs.ChainValid = true;
                });
            dispatchedRtao = true;
        }
    }
    if (!dispatchedRtao)
    {
        // Only the screen-space sweep samples the filtered hierarchy. Wait for
        // the TLAS decision so the fallback still gets every level.
        for (uint32_t mip = 1; mip < levels; ++mip)
            addPass(DepthMip, kDepthMipPassNames[mip - 1],
                    {{"uDepthIn", depthMips, Access::StorageRead, mip - 1}, {"uDepthOut", depthMips, Access::StorageWrite, mip}},
                    std::max(1u, w >> mip), std::max(1u, h >> mip));
        addPass(Sweep, "GTAO", {{"uDepth", depth, Access::Sampled}, {"uGuide", guide, Access::Sampled}, {"uDepthMips", depthMips, Access::Sampled}, {"uAO", rawAO, Access::StorageWrite}}, aoW, aoH);
    }
    addPass(Blur, "GTAOBlur", {{"uAOIn", rawAO, Access::Sampled}, {"uDepth", depth, Access::Sampled}, {"uGuide", guide, Access::Sampled}, {"uAOOut", denoised, Access::StorageWrite}}, aoW, aoH);
    if (m_Temporal)
    {
        addPass(Temporal, "GTAOTemporal", {{"uCurrent", denoised, Access::Sampled}, {"uSweep", rawAO, Access::Sampled}, {"uGuide", guide, Access::Sampled}, {"uDepth", depth, Access::Sampled}, {"uHistory", historyRead, Access::Sampled}, {"uHistorySurface", surfaceRead, Access::Sampled}, {"uAOOut", historyWrite, Access::StorageWrite}, {"uSurfaceOut", surfaceWrite, Access::StorageWrite}}, aoW, aoH,
                /*commitsHistory=*/true);
        d.Frame.MarkPersistentTextureInitialized(historyWrite);
        d.Frame.MarkPersistentTextureInitialized(surfaceWrite);
    }
    const auto filtered = m_Temporal ? historyWrite : denoised;
    const bool upsample = DispatchesStage(Upsample, quality);
    if (upsample)
        addPass(Upsample, "GTAOUpsample", {{"uAOIn", filtered, Access::Sampled}, {"uDepth", depth, Access::Sampled}, {"uGuide", guide, Access::Sampled}, {"uAOOut", spatial, Access::StorageWrite}}, w, h);
    aoResult = upsample ? spatial : filtered;
    }

    if (hasContactShadow)
    {
        std::vector<ContactShadowGpuBinding> bindings;
        if (contactFeature->DeclareAllUploadsRG(d.Frame, d.View.worldId, bindings))
        {
            RenderGraph::RGTexture currentOut = aoResult;
            for (size_t idx = 0; idx < bindings.size(); ++idx)
            {
                const auto& binding = bindings[idx];
                if (!binding.Texture.IsValid())
                    continue;
                // World pass binds View.GTAO via frame.PhysicalTexture() during Declare
                // (BuildPassResourcesRG), before transients are allocated, so keep this pool-backed.
                const std::string outName = view.OutputPool + ".ContactShadow." + std::to_string(idx);
                const auto contactOut = d.Frame.ImportPersistentTexture(outName.c_str(), fullDesc);
                if (!contactOut.IsValid())
                    continue;

                const auto contactMap = binding.Texture;
                const auto boundsXZ = binding.BoundsXZ;
                const auto receiverParams = binding.ReceiverParams;
                const bool hasIn = currentOut.IsValid();
                const auto aoInTex = hasIn ? currentOut : depth;
                const std::string passTag = idx == 0 ? std::string("ContactShadowApply")
                                                     : ("ContactShadowApply" + std::to_string(idx));
                d.Frame.AddComputePass(
                    d.PassName(passTag.c_str()).c_str(), PassPhase::kDefault,
                    [this, depth, contactMap, aoInTex, contactOut, hasIn](RenderGraph::RGPassBuilder& p)
                    {
                        p.UsePipeline(m_ContactShadowShader.Pipeline);
                        p.Read(depth, RenderGraph::RGTextureRead::Sampled);
                        p.Read(contactMap, RenderGraph::RGTextureRead::Sampled);
                        if (hasIn)
                            p.Read(aoInTex, RenderGraph::RGTextureRead::Sampled);
                        p.Write(contactOut, RenderGraph::RGTextureWrite::Storage);
                    },
                    [this, depth, contactMap, aoInTex, contactOut, viewParams, boundsXZ, receiverParams, linearSampler,
                     hasIn, w, h](RenderGraph::RGContext& ctx)
                    {
                        auto* dev = ctx.GetDevice();
                        auto* cl = ctx.Cmd;
                        if (!dev || !cl || !m_ContactShadowShader.Meta)
                            return;
                        auto pipe = ctx.GetOrCreatePipelineVariant(m_ContactShadowShader.Pipeline);
                        if (!pipe.IsValid())
                            return;
                        auto ds = dev->CreateDescriptorSet(m_ContactShadowShader.Set0);
                        if (!ds.IsValid())
                            return;
                        const auto depthTex = ctx.GetTexture(depth);
                        const auto mapTex = ctx.GetTexture(contactMap);
                        const auto inTex = ctx.GetTexture(aoInTex);
                        const auto outTex = ctx.GetTexture(contactOut);
                        if (!depthTex.IsValid() || !mapTex.IsValid() || !inTex.IsValid() || !outTex.IsValid())
                            return;

                        NamedDescriptorWriter wd(dev, ds, *m_ContactShadowShader.Meta, 0);
                        if (wd.Has("ViewParams"))
                            wd.AddUniformBuffer("ViewParams", viewParams.Buffer, viewParams.Offset, viewParams.Size);
                        wd.AddCombinedImageSampler("uDepth", depthTex, m_Sampler);
                        wd.AddCombinedImageSampler("uContactShadowMap", mapTex, linearSampler);
                        wd.AddCombinedImageSampler("uAOIn", inTex, linearSampler);
                        uint32_t outSlot = 0;
                        DescriptorType outType{};
                        if (!Rendering::TryGetSet0BindingByName(*m_ContactShadowShader.Meta, "uAOOut", outSlot, outType))
                            return;
                        dev->UpdateStorageImageBinding(ds, outSlot, outTex);
                        wd.Flush();

                        cl->SetPipeline(pipe);
                        if (!m_ContactShadowShader.Meta->PushConstants.empty())
                        {
                            NamedPushConstantWriter pcw(*m_ContactShadowShader.Meta,
                                                        m_ContactShadowShader.Meta->PushConstants[0].Name);
                            if (!pcw.IsValid())
                                return;
                            pcw.Add("boundsXZ", boundsXZ);
                            pcw.Add("receiverParams", receiverParams);
                            pcw.Add("hasAOIn", hasIn ? 1u : 0u);
                            pcw.Add("pad0", 0u);
                            pcw.Add("pad1", 0u);
                            pcw.Add("pad2", 0u);
                            pcw.Flush(cl);
                        }
                        cl->BindDescriptorSet(0, ds, pipe);
                        cl->Dispatch((w + 7u) / 8u, (h + 7u) / 8u, 1u);
                    });
                currentOut = contactOut;
            }
            if (currentOut.IsValid())
            {
                aoResult = currentOut;
            }
        }
    }
    if (hasDfao)
    {
        IDevice* dev = d.Services.GetDevice();
        const CameraData* camera = d.Services.Views().FindCameraData(d.View.cameraId);
        if (dev && camera)
        {
            const Mathematics::Vector3 focus{camera->cameraPos.x, camera->cameraPos.y, camera->cameraPos.z};
            const auto dfaoOut = wdfFeature->DeclareDfaoOverlay(
                d.Frame, *dev, d.View.worldId, viewId, focus, Mathematics::Inverse(camera->viewProj),
                depth, aoResult, shadowSettings.DistanceFieldAOIntensity,
                shadowSettings.DistanceFieldShadowMaxDistance, w, h);
            if (dfaoOut.IsValid())
                aoResult = dfaoOut;
        }
    }
    if (aoResult.IsValid())
        d.PublishTexture(m_OutputKey, aoResult);
}

bool AONode::DispatchesStage(size_t stage, const GtaoQualitySettings& quality) const
{
    return (stage != Temporal || m_Temporal) && (stage != Upsample || quality.ResolutionDivisor != 1);
}

void AONode::RequestPipelinesAhead(const ViewPipelinesAhead& ahead)
{
    // The gates of DeclareForView: a loaded shader for each stage it dispatches, the view's AO settings and
    // no letterbox.
    IDevice* device = ahead.Services.GetDevice();
    if (!device)
        return;
    LoadShaders(device);
    if (!m_Sampler.IsValid() || ahead.Services.Views().GetViewLetterbox(ahead.View.id).active)
        return;
    const auto* contactFeature = ahead.Services.GetFeature<ContactShadowFeature>();
    if (contactFeature && contactFeature->HasReceiver(ahead.View.worldId) && m_ContactShadowShader.Pipeline.IsValid())
        device->RequestComputePipeline(m_ContactShadowShader.Pipeline);
    if (ahead.Services.GetWorldShadowSettings(ahead.View.worldId).DistanceFieldAO)
    {
        if (auto* wdf = ahead.Services.GetFeature<WorldDistanceFieldFeature>())
            wdf->RequestPipelines(*device);
    }
    const auto settings = ahead.Services.GetEffectivePostProcessSettings(ahead.View.id, ahead.View.worldId);
    if (!settings.IsAOActive())
        return;
    GtaoQuality effectiveQuality = m_Quality;
    if (const auto* budget = ahead.Services.GetDeviceRenderBudget())
        effectiveQuality = std::min(effectiveQuality, budget->AmbientOcclusionQuality);
    const auto quality = GetGtaoQualitySettings(effectiveQuality);
    for (size_t i = 0; i < StageCount; ++i)
        if (DispatchesStage(i, quality) && !m_Shaders[i].Pipeline.IsValid())
            return;
    for (size_t i = 0; i < StageCount; ++i)
        if (DispatchesStage(i, quality))
            device->RequestComputePipeline(m_Shaders[i].Pipeline);
    if (SelectMode(settings, device) == EffectiveAOMode::RayTraced && m_RtaoPipeline.IsValid())
        device->RequestComputePipeline(m_RtaoPipeline);
}

void AONode::LoadShaders(IDevice* device)
{
    if (m_LoadAttempted)
        return;
    m_LoadAttempted = true;
    if (!device->GetCapabilities().supportsFilterableFloat32)
    {
        // Reflected float depth samplers require float32-filterable on WebGPU.
        // Keep the effect inactive instead of invalidating the shared encoder.
        LOG_INFO("AONode: GTAO needs float32-filterable; the effect stays inactive.");
        return;
    }
    static constexpr const char* paths[StageCount] = {
        "Shaders/gtao_prepare.shaderpkg", "Shaders/gtao_depth_mip.shaderpkg", "Shaders/gtao.shaderpkg",
        "Shaders/gtao_blur.shaderpkg", "Shaders/gtao_upsample.shaderpkg", "Shaders/gtao_temporal.shaderpkg"};
    for (size_t i = 0; i < StageCount; ++i)
    {
        auto& shader = m_Shaders[i];
        ShaderPackage pkg{};
        std::string err;
        if (!LoadShaderPkg(paths[i], device->PreferredShaderSource(), pkg, &err))
        {
            LOG_WARNING("AONode: failed to load {}: {}", paths[i], err);
            continue;
        }
        const auto it = pkg.stageBytes.find("cs");
        if (it == pkg.stageBytes.end() || it->second.empty())
        {
            LOG_WARNING("AONode: {} missing cs stage", paths[i]);
            continue;
        }
        shader.Meta = std::make_unique<ShaderMeta>(std::move(pkg.meta));
        ComputePipelineDesc cd{};
        cd.ComputeShader = std::make_shared<const std::vector<uint8_t>>(std::move(it->second));
        cd.DebugName = paths[i];
        auto patchLayout = [&](uint32_t set, DescriptorSetLayoutDesc& layout)
        { if (set == 0) shader.Set0.layout = layout; };
        if (!MaterialHelper::ApplyShaderMetaToComputeDesc(*device, *shader.Meta, cd, MaterialBuilder::MergeMode::Auto,
                                                          {true, 128}, patchLayout, &err))
        {
            LOG_WARNING("AONode: failed to reflect {}: {}", paths[i], err);
            continue;
        }
        shader.Pipeline = device->InternComputePipeline(std::move(cd));
    }
    if (!m_Sampler.IsValid())
        m_Sampler = device->CreateSampler(SamplerDesc::PointClamp("GTAO.Sampler"));

    if (!m_ContactShadowShader.Pipeline.IsValid())
    {
        ShaderPackage pkg{};
        std::string err;
        if (LoadShaderPkg("Shaders/contact_shadow_apply.shaderpkg", device->PreferredShaderSource(), pkg, &err))
        {
            const auto it = pkg.stageBytes.find("cs");
            if (it != pkg.stageBytes.end() && !it->second.empty())
            {
                m_ContactShadowShader.Meta = std::make_unique<ShaderMeta>(std::move(pkg.meta));
                ComputePipelineDesc cd{};
                cd.ComputeShader = std::make_shared<const std::vector<uint8_t>>(std::move(it->second));
                cd.DebugName = "Shaders/contact_shadow_apply.shaderpkg";
                auto patchLayout = [&](uint32_t set, DescriptorSetLayoutDesc& layout)
                {
                    if (set == 0)
                        m_ContactShadowShader.Set0.layout = layout;
                };
                if (MaterialHelper::ApplyShaderMetaToComputeDesc(*device, *m_ContactShadowShader.Meta, cd,
                                                                 MaterialBuilder::MergeMode::Auto, {true, 128},
                                                                 patchLayout, &err))
                {
                    m_ContactShadowShader.Pipeline = device->InternComputePipeline(std::move(cd));
                }
            }
        }
    }

    if (device->GetCapabilities().supportsRayQuery && !m_RtaoPipeline.IsValid())
    {
        std::vector<uint8_t> rtaoSpv = Utils::TryLoadShaderFile("Shaders/rtao_trace.comp.spv");
        if (!rtaoSpv.empty())
        {
            DescriptorSetLayoutDesc set0{};
            set0.debugName = "RTAO.Set0";
            auto mk = [](uint32_t slot, DescriptorType t, const char* name)
            {
                DescriptorBinding b{};
                b.binding = slot;
                b.type = t;
                b.count = 1u;
                b.shaderStages = kShaderStageCompute;
                b.debugName = name;
                return b;
            };
            set0.bindings = {
                mk(0u, DescriptorType::AccelerationStructure, "uTlas"),
                mk(1u, DescriptorType::CombinedImageSampler, "uDepth"),
                mk(2u, DescriptorType::CombinedImageSampler, "uNormalGuide"),
                mk(3u, DescriptorType::StorageImage, "uAOOut"),
            };
            m_RtaoSet0.layout = set0;
            ComputePipelineDesc rtaoDesc{};
            rtaoDesc.ComputeShader = std::make_shared<const std::vector<uint8_t>>(std::move(rtaoSpv));
            rtaoDesc.DescriptorSetLayouts.push_back(device->InternDescriptorSetLayout(set0));
            rtaoDesc.PushConstants.Size = sizeof(RtaoPushConstantsCPU);
            rtaoDesc.PushConstants.StageMask = kShaderStageCompute;
            rtaoDesc.DebugName = "RTAO.Trace";
            m_RtaoPipeline = device->InternComputePipeline(std::move(rtaoDesc));
        }
    }
}
} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
