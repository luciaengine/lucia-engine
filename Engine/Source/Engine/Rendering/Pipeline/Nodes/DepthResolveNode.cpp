#include "Engine/Rendering/Pipeline/Nodes/DepthResolveNode.h"

#include "Engine/Rendering/DDGIProbeFeature.h"
#include "Engine/Rendering/Material.h"
#include "Engine/Rendering/Pipeline/Nodes/PipelineNodeUtils.h"
#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/RenderServices.h"
#include "../../Forest/ForestPlacementFeature.h"

#include "TerrainECS/TerrainRenderFeature.h"
#include "Logger/Logger.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Pipeline/PipelineTypes.h"
#include "Rendering/Materials/MaterialHelper.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"

#include <algorithm>
#include <optional>

#include <nlohmann/json.hpp>

namespace GameEngine::Engine::Renderer { using namespace ::GameEngine::Rendering; }

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{
using namespace ::GameEngine::Rendering;

namespace
{
constexpr int32 kOcclusionDepthTileSize = 4;

// The copy of `depth` published this frame (the post-world copy, else View.DepthResolved) when the pass that
// wrote it read `depth` and no pass declared after it writes `depth`. Invalid when there is none.
RenderGraph::RGTexture CurrentCopyOfViewDepth(ViewDeclare& d, RenderGraph::RGTexture depth)
{
    const auto& accesses = d.Frame.Graph().Accesses();
    // The field, not ResolveTexture: this node makes View.DepthResolved, so a probe for it is no reader's read.
    for (const RenderGraph::RGTexture copy : {d.ResolveTexture(Names::View::DepthResolvedPostOcean), d.ViewDepthResolved})
    {
        if (!copy.IsValid() || copy.Id == depth.Id)
            continue;
        RenderGraph::RGPassId writer = RenderGraph::kInvalidId;
        for (const RenderGraph::RGAccessRecord& a : accesses)
            if (a.Resource == copy.Id && RenderGraph::IsWrite(a.Access))
                writer = a.Pass;
        if (writer == RenderGraph::kInvalidId)
            continue;
        bool writerReadsDepth = false;
        bool depthWrittenSince = false;
        for (const RenderGraph::RGAccessRecord& a : accesses)
        {
            if (a.Resource != depth.Id)
                continue;
            writerReadsDepth = writerReadsDepth || (a.Pass == writer && !RenderGraph::IsWrite(a.Access));
            depthWrittenSince = depthWrittenSince || (a.Pass > writer && RenderGraph::IsWrite(a.Access));
        }
        if (writerReadsDepth && !depthWrittenSince)
            return copy;
    }
    return {};
}

bool PassTypeReadsDepthResolved(std::string_view type, std::string_view passJson)
{
    if (type == "ViewParamsUpload" || type == "DepthPrepass" || type == "DepthResolve" ||
        type == "LightUpload" || type == "IBLGen" || type == "WorldRender" ||
        type == "SortedTransparent" || type == "Lighting2D" ||
        type == "ColorGradeParamsUpload" || type == "UIOverlay" ||
        type == "Tonemap" || type == "SRGBEncode" || type == "PixelPerfectUpscale" ||
        type == "GaussianSplatting" || type == "LensDistortion")
        return false;
    if (type == "FullscreenShader")
        return passJson.find("DepthResolved") != std::string_view::npos ||
               passJson.find("OccluderDepthResolved") != std::string_view::npos;
    return true;
}

bool ShaderMetaBindsSceneDepth(const ShaderMeta* meta)
{
    if (!meta)
        return false;
    static const ::GameEngine::StringId kSceneDepthTexId = ::GameEngine::HashStringId("ge_sceneDepthTex");
    static const ::GameEngine::StringId kSceneDepthId = ::GameEngine::HashStringId("ge_sceneDepth");
    for (const auto& set : meta->Sets)
    {
        for (const auto& binding : set.Bindings)
        {
            const ::GameEngine::StringId id = binding.ResolvedNameId();
            if (id == kSceneDepthTexId || id == kSceneDepthId)
                return true;
        }
    }
    return false;
}

bool MaterialBindsSceneDepth(const ::GameEngine::Engine::Renderer::Material* material)
{
    return material && ShaderMetaBindsSceneDepth(material->GetShaderMeta().get());
}

bool CommandBindsSceneDepth(const DrawCommand& cmd)
{
    return ShaderMetaBindsSceneDepth(cmd.PipelineMeta) || MaterialBindsSceneDepth(cmd.Material);
}

bool ViewNeedsDepthResolved(ViewDeclare& d)
{
    const auto* pipeline = d.PipelineInstance();
    if (!pipeline)
        pipeline = d.Services.Spine().PipelineInstanceForFrame(d.Frame);
    if (!pipeline || pipeline->HasBeforePostProcessCallbacks())
        return true;
    for (const auto& pass : pipeline->GetBlueprint().passes)
    {
        if (pass.enabled && PassTypeReadsDepthResolved(pass.type, pass.passJson))
            return true;
    }
    if (const auto* ddgi = d.Services.GetFeature<DDGIProbeFeature>();
        ddgi && ddgi->HasConvergedVolume() && ddgi->GetActiveVolume().WorldId == d.View.worldId)
        return true;
    if (d.Services.HasRTShadowMask())
        return true;
    const auto& ws = d.Services.GetWorldShadowSettings(d.View.worldId);
    if (ws.ScreenSpaceShadows || ws.DistanceFieldShadows || ws.DistanceFieldAO || ws.DistanceFieldLocalShadows)
        return true;
    if (d.Services.HasVirtualShadowInputs(d.Frame, d.View.id))
        return true;

    const auto batches = d.Services.GetWorldDrawBuilder().GetBatchKeys(d.View.id);
    if (std::ranges::any_of(batches, [](const WorldDrawBuilder::BatchKey& key)
                            { return MaterialBindsSceneDepth(key.material); }))
        return true;
    if (std::ranges::any_of(d.Services.GetForwardCommands(d.View.id), CommandBindsSceneDepth))
        return true;
    if (std::ranges::any_of(d.Services.GetLateForwardCommands(d.View.id), CommandBindsSceneDepth))
        return true;
    if (std::ranges::any_of(d.Services.GetSortedTransparentCommands(d.View.id),
                            [](const SortedTransparentCommand& c) { return CommandBindsSceneDepth(c.Command); }))
        return true;
    return false;
}
} // namespace

DepthResolveNode::~DepthResolveNode()
{
    if (m_Device && m_Sampler.IsValid())
        m_Device->DestroySampler(m_Sampler);
}

bool DepthResolveNode::Initialize(std::string nodeId, std::string nodeJson, std::string* /*outError*/)
{
    m_Id = std::move(nodeId);
    m_TransientOutput = false;
    try
    {
        auto j = nlohmann::json::parse(nodeJson);
        if (j.is_object())
        {
            if (j.contains("output") && j["output"].is_string())
                m_OutputKey = j["output"].get<std::string>();
            if (j.contains("poolName") && j["poolName"].is_string())
                m_PoolPrefix = j["poolName"].get<std::string>();
            m_Farthest = j.value("resolve", std::string{}) == "farthest";
            if (const auto value = j.find("transientOutput"); value != j.end() && value->is_boolean())
                m_TransientOutput = value->get<bool>();
        }
    }
    catch (const std::exception&)
    {
        // Keep defaults on malformed config.
    }
    // The world and forest paths can consume resolve handles during declaration.
    // Let custom outputs opt into ordinary frame-graph lifetime and culling.
    if (m_OutputKey == Names::View::DepthResolved || m_OutputKey == Names::View::ForestOcclusionDepth)
        m_TransientOutput = false;
    if (m_OutputKey == Names::View::MeshletOcclusionDepth)
    {
        m_Farthest = true;
        m_PoolPrefix = "Pipeline.MeshletOcclusionDepth.View";
    }
    if (m_OutputKey == Names::View::ForestOcclusionDepth)
    {
        m_Farthest = true;
        m_PoolPrefix = "Pipeline.ForestOcclusionDepth.View";
    }
    return true;
}

void DepthResolveNode::Declare(RenderPipelineInstance& instance,
                               const PipelineDeclareContext& /*ctx*/)
{
    if (auto* dev = instance.GetRenderServices().GetDevice(); dev &&
        (m_OutputKey != Names::View::MeshletOcclusionDepth || dev->GetCapabilities().supportsTemporalMeshlets))
        LoadShaders(dev);
}

void DepthResolveNode::RequestPipeline(IDevice& device, uint32_t depthSampleCount)
{
    LoadShaders(&device);
    const ComputePipelineId id = depthSampleCount > 1 ? m_ResolvePipelineId : m_CopyPipelineId;
    if (id.IsValid())
        device.RequestComputePipeline(id);
}

void DepthResolveNode::RequestPipelinesAhead(const ViewPipelinesAhead& ahead)
{
    // The live declare copies the view depth when the view has one, as the world pass draws into it.
    IDevice* device = ahead.Services.GetDevice();
    const std::optional<PipelineFormatKey> formats = ahead.WorldColorTargetsKey();
    if (!device || (m_OutputKey == Names::View::MeshletOcclusionDepth && !device->GetCapabilities().supportsTemporalMeshlets) || !formats || formats->DepthFormat == TextureFormat{})
        return;
    RequestPipeline(*device, formats->RasterizationSamples);
}

void DepthResolveNode::DeclareForView(ViewDeclare& d)
{
    if (m_OutputKey == Names::View::MeshletOcclusionDepth)
    {
        const auto* device = d.Frame.Device();
        const auto prepass = d.ResolveTexture(Names::View::CameraPrepassDepth);
        if (!device || !device->GetCapabilities().supportsTemporalMeshlets ||
            !prepass.IsValid() || prepass.Id != d.ViewDepth.Id)
            return;
        const auto& meshes = d.Services.GetMeshGPURegistry();
        const auto batches = d.Services.GetWorldDrawBuilder().GetBatchKeys(d.View.id);
        if (std::ranges::none_of(batches, [&meshes](const WorldDrawBuilder::BatchKey& key)
            {
                const auto* entry = meshes.Find(key.mesh);
                return entry && entry->HasMeshlets && key.material && key.material->GetAlphaMode() == MaterialAlphaMode::Opaque;
            }))
            return;
    }
    if (m_OutputKey == Names::View::ForestOcclusionDepth)
    {
        const auto* forest = d.Services.GetFeature<ForestPlacementFeature>();
        const auto prepassDepth = d.ResolveTexture(Names::View::CameraPrepassDepth);
        const auto* terrain = d.Services.GetFeature<TerrainECS::TerrainRenderFeature>();
        const bool grass = terrain && terrain->IsInitialized() && !d.Services.GetProfile().IsCompat() &&
            terrain->GetTerrainGrassActiveCount(terrain->GetLastTerrainParamsSlot()) > 0;
        if ((!grass && (!forest || !forest->WantsPageOcclusion(d.View.worldId, d.View.purpose))) ||
            !prepassDepth.IsValid() || prepassDepth.Id != d.ViewDepth.Id ||
            d.Services.Views().GetViewLetterbox(d.View.id).active ||
            d.Services.Views().GetViewWorldPassFlipY(d.View.id))
            return;
    }
    const RenderGraph::RGTexture depth = d.ViewDepth; // prepass override already published
    if (!depth.IsValid())
        return;
    if (PublishesSceneDepth() && !ViewNeedsDepthResolved(d))
    {
        // Even without a depth-resolved reader, non-occluding prepass heads still
        // enter View.Depth before the colour pass when this pipeline owns them.
        d.Services.AddWorldNonOccludingDepthPrepassForView(d.Frame, d.View.id, depth);
        return;
    }
    // A later instance publishes a copy taken earlier this frame while the view depth is still the same.
    if (!PublishesSceneDepth())
        if (const RenderGraph::RGTexture current = CurrentCopyOfViewDepth(d, depth); current.IsValid())
        {
            d.PublishTexture(m_OutputKey, current);
            return;
        }
    const auto& dd = d.Frame.Graph().ResourceDesc(depth.Id);
    const uint32_t tileSize = m_Farthest ? kOcclusionDepthTileSize : 1u;
    const uint32_t w = (dd.Width + tileSize - 1u) / tileSize;
    const uint32_t h = (dd.Height + tileSize - 1u) / tileSize;
    if (w == 0 || h == 0)
        return;
    const auto pipeline = dd.SampleCount > 1 ? m_ResolvePipelineId : m_CopyPipelineId;
    if (!pipeline.IsValid())
        return;
    if (m_Farthest)
    {
        auto* device = d.Frame.Device();
        if (!device || device->RequestComputePipeline(pipeline) != PipelineBuildState::Warm)
            return;
    }

    const RenderGraph::RGTexture resolved = CreateResolveTarget(d, d.ViewName(m_PoolPrefix), w, h);
    if (!resolved.IsValid())
        return;
    const RenderGraph::RGPass resolvePass =
        DeclareResolvePass(d, d.PassName(m_Farthest ? m_Id.c_str() : "DepthResolve").c_str(), depth, resolved, w, h);
    if (m_Farthest && !resolvePass.IsValid())
        return;
    // View.DepthResolved holds the view depth the colour pass depth-tests against, and every depth reader
    // takes it except the occlusion passes below. Until the non-occluding heads draw, this copy is that depth.
    d.PublishTexture(m_OutputKey, resolved);
    if (!resolvePass.IsValid() || m_OutputKey != Names::View::DepthResolved)
        return;

    // View.OccluderDepthResolved holds the occluding geometry alone, without the non-occluding heads (grass).
    // Only GTAO and the contact shadows read it: the blades receive neither, so they occlude neither. The heads
    // join the view depth only after this copy, and only the instance that publishes View.DepthResolved draws
    // them (not the post-ocean one); a pipeline without it draws them in the camera prepass.
    d.PublishTexture(Names::View::OccluderDepthResolved, resolved);
    const RenderGraph::RGPass nonOccludingPrepass =
        d.Services.AddWorldNonOccludingDepthPrepassForView(d.Frame, d.View.id, depth);
    if (!nonOccludingPrepass.IsValid())
        return;

    // The heads are now in the view depth, so View.DepthResolved is a second copy taken after them. A reader
    // that measured distance or decided visibility from a depth without the blades would treat them as absent.
    const RenderGraph::RGTexture withHeads = CreateResolveTarget(d, d.ViewName(m_PoolPrefix, ".NonOccludingHeads"), w, h);
    if (!withHeads.IsValid())
        return;
    if (DeclareResolvePass(d, d.PassName("DepthResolveNonOccludingHeads").c_str(), depth, withHeads, w, h)
            .IsValid())
        d.PublishTexture(m_OutputKey, withHeads);
}

void DepthResolveNode::RetakeAfterColourPass(ViewDeclare& d)
{
    if (!PublishesSceneDepth() || !ViewNeedsDepthResolved(d))
        return;
    const RenderGraph::RGTexture depth = d.ViewDepth;
    if (!depth.IsValid())
        return;
    // Retake when a colour-pass forward draw wrote depth OR when a post-DepthResolve pass (such as
    // ScatterB phase-B depth recovery or late non-occluding depth prepass) wrote into View.Depth,
    // invalidating the earlier View.DepthResolved copy.
    const auto* perView = d.Services.Views().FindPerView(d.View.id);
    const bool forwardWroteDepth = perView && perView->ForwardDrawsWritingDepth != 0u;
    const bool staleDepthCopy =
        d.ViewDepthResolved.IsValid() && !CurrentCopyOfViewDepth(d, depth).IsValid();
    if (!forwardWroteDepth && !staleDepthCopy)
        return;
    const auto& dd = d.Frame.Graph().ResourceDesc(depth.Id);
    if (dd.Width == 0 || dd.Height == 0 ||
        !(dd.SampleCount > 1 ? m_ResolvePipelineId.IsValid() : m_CopyPipelineId.IsValid()))
        return;
    const RenderGraph::RGTexture copy =
        CreateResolveTarget(d, d.ViewName(m_PoolPrefix, ".AfterColourPass"), dd.Width, dd.Height);
    if (copy.IsValid() && DeclareResolvePass(d, d.PassName("DepthResolveAfterColourPass").c_str(), depth, copy,
                                             dd.Width, dd.Height)
                              .IsValid())
        d.PublishTexture(m_OutputKey, copy);
}

RenderGraph::RGTexture DepthResolveNode::CreateResolveTarget(ViewDeclare& d, const std::string& poolName,
                                                             uint32_t width, uint32_t height) const
{
    Rendering::TextureDesc td{};
    td.width = width;
    td.height = height;
    td.depth = 1;
    td.mipLevels = 1;
    td.arrayLayers = 1;
    td.sampleCount = 1;
    td.format = static_cast<uint32_t>(TextureFormat::R32_FLOAT);
    td.usage = static_cast<uint32_t>(TextureUsage::UnorderedAccess | TextureUsage::ShaderResource);
    // GENERAL-resident: the HZB compute pass storage-reads this while AO / world /
    // fog / etc sample it. The GENERAL sampled-descriptor claim (mirrored into
    // the RG as RGResourceDesc::SampledInGeneralLayout) keeps every sampled read
    // in GENERAL, stopping the cross-queue layout ping-pong that trips
    // VUID-09600 / VUID-09675 with async compute — sampling from GENERAL is legal.
    td.sampledInGeneralLayout = true;
    if (m_TransientOutput)
        return d.Frame.CreateTexture(poolName.c_str(), td);
    td.debugName = poolName.c_str();
    return d.Frame.ImportPersistentTexture(poolName.c_str(), td);
}

RenderGraph::RGPass DepthResolveNode::DeclareResolvePass(ViewDeclare& d, const char* passName,
                                                         RenderGraph::RGTexture depth, RenderGraph::RGTexture target,
                                                         uint32_t width, uint32_t height)
{
    return d.Frame.AddComputePass(
        passName, Rendering::PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& p)
        {
            p.Prepare([this, depth](RenderGraph::RGPrepareContext& context)
                      {
                          IDevice* device = context.GetDevice();
                          const TextureHandle source = context.GetTexture(depth);
                          if (!device || !source.IsValid())
                              return false;
                          const bool multisampled = device->GetTextureSampleCount(source) > 1u;
                          return context.PreparePipeline(multisampled ? m_ResolvePipelineId : m_CopyPipelineId).IsValid();
                      });
            p.Read(depth, RenderGraph::RGTextureRead::Sampled);
            p.Write(target, RenderGraph::RGTextureWrite::Storage);
        },
        [this, depth, target, width, height](RenderGraph::RGContext& ctx)
        { RecordResolve(ctx, depth, target, width, height); });
}

void DepthResolveNode::RecordResolve(RenderGraph::RGContext& ctx, RenderGraph::RGTexture depth,
                                     RenderGraph::RGTexture target, uint32_t width, uint32_t height) const
{
    auto* dev = ctx.GetDevice();
    auto* cl = ctx.Cmd;
    if (!dev || !cl)
        return;
    const auto depthTex = ctx.GetTexture(depth);
    const auto resolvedTex = ctx.GetTexture(target);
    if (!depthTex.IsValid() || !resolvedTex.IsValid())
        return;

    // Variant from the BOUND image's actual sample count — a runtime
    // MSAA change re-specs the depth in place, and the dispatched
    // pipeline must match the physical image (same guard as the old
    // path).
    const bool isMS = dev->GetTextureSampleCount(depthTex) > 1u;
    const ComputePipelineId pipelineId = isMS ? m_ResolvePipelineId : m_CopyPipelineId;
    const ShaderMeta* meta = isMS ? m_ResolveMeta.get() : m_CopyMeta.get();
    const DescriptorSetLayoutDesc& set0Layout = isMS ? m_ResolveSet0Layout : m_CopySet0Layout;
    const char* depthBindingName = isMS ? "uDepthMS" : "uDepth";
    if (!pipelineId.IsValid())
        return;

    // A binding name the reflected shader does not have is not written.
    DescriptorWrite writes[2];
    uint32_t writeCount = 0;
    uint32_t binding = 0;
    DescriptorType reflectedType{};
    if (meta && m_Sampler.IsValid() && Rendering::TryGetSet0BindingByName(*meta, depthBindingName, binding, reflectedType))
        writes[writeCount++] = {
            .Binding = binding, .Type = DescriptorType::CombinedImageSampler, .Texture = depthTex, .Sampler = m_Sampler};
    if (meta && Rendering::TryGetSet0BindingByName(*meta, "uDepthResolved", binding, reflectedType))
        writes[writeCount++] = {.Binding = binding, .Type = DescriptorType::StorageImage, .Texture = resolvedTex};
    const DescriptorSetHandle ds =
        dev->GetOrCreateDescriptorSet(set0Layout, std::span(writes, writeCount), "DepthResolve.Set0");
    if (!ds.IsValid())
        return;

    PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(pipelineId);
    if (!pipe.IsValid())
        return;
    cl->SetPipeline(pipe);
    cl->BindDescriptorSet(0, ds, pipe);
    cl->Dispatch((width + 7) / 8, (height + 7) / 8, 1);
}

void DepthResolveNode::LoadShaders(IDevice* device)
{
    if (m_LoadAttempted)
        return;
    m_LoadAttempted = true;

    auto loadCompute = [&](const char* path,
                           ComputePipelineId& outPipeline,
                           std::unique_ptr<ShaderMeta>& outMeta,
                           DescriptorSetLayoutDesc& outLayout,
                           const char* debugName, bool farthest) -> bool
    {
        ShaderPackage pkg{};
        std::string loadErr;
        if (!LoadShaderPkg(path, device->PreferredShaderSource(), pkg, &loadErr))
        {
            LOG_WARNING("DepthResolveNode: failed to load {}: {}", path, loadErr);
            return false;
        }
        auto itCs = pkg.stageBytes.find("cs");
        if (itCs == pkg.stageBytes.end() || itCs->second.empty())
        {
            LOG_WARNING("DepthResolveNode: {} missing cs stage", path);
            return false;
        }

        outMeta = std::make_unique<ShaderMeta>(std::move(pkg.meta));

        ComputePipelineDesc cd{};
        cd.ComputeShader = std::make_shared<const std::vector<uint8_t>>(std::move(itCs->second));
        cd.DebugName = debugName;
        if (farthest)
            cd.Specialization.emplace().AddConstant(0u, kOcclusionDepthTileSize);

        outLayout = DescriptorSetLayoutDesc{};
        if (outMeta)
        {
            auto patchLayout = [&](uint32_t setIndex, DescriptorSetLayoutDesc& dsl) {
                if (setIndex == 0)
                    outLayout = dsl;
            };
            std::string err;
            MaterialHelper::ApplyShaderMetaToComputeDesc(
                *device, *outMeta, cd,
                MaterialBuilder::MergeMode::Auto,
                {true, 128}, patchLayout, &err);
        }

        outPipeline = device->InternComputePipeline(std::move(cd));
        return true;
    };

    loadCompute("Shaders/depth_resolve.shaderpkg",
                m_ResolvePipelineId, m_ResolveMeta, m_ResolveSet0Layout, "DepthResolve_MSAA", m_Farthest);
    loadCompute("Shaders/depth_copy.shaderpkg",
                m_CopyPipelineId, m_CopyMeta, m_CopySet0Layout, "DepthResolve_Copy", m_Farthest);

    if (!m_Sampler.IsValid())
    {
        m_Device = device;
        m_Sampler = device->CreateSampler(
            SamplerDesc::MaterialLinearClamp("DepthResolve.Sampler"));
    }
}

void InitializePostWorldDepthResolve(DepthResolveNode& resolve, std::string nodeId)
{
    resolve.Initialize(std::move(nodeId),
                       std::string(R"({"output":")") + Names::View::DepthResolvedPostOcean +
                           R"(","poolName":"Pipeline.DepthResolvedPostOcean.View"})",
                       nullptr);
}

RenderGraph::RGTexture DeclarePostWorldDepth(ViewDeclare& d, DepthResolveNode& resolve)
{
    RenderGraph::RGTexture depth = d.ResolveTexture(Names::View::DepthResolvedPostOcean);
    if (depth.IsValid())
        return depth;
    resolve.DeclareForView(d);
    return d.ResolveTexture(Names::View::DepthResolvedPostOcean);
}

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
