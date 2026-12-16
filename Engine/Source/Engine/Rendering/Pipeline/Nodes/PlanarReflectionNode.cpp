#include "Engine/Rendering/Pipeline/Nodes/PlanarReflectionNode.h"
#include "Engine/Rendering/PlanarReflectionFeature.h"
#include "Engine/Rendering/ViewReadbackUtils.h"
#include "Engine/Rendering/CameraAspectRatio.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/Pipeline/Nodes/PipelineNodeUtils.h"
#include "Engine/Rendering/Pipeline/PipelineResourceNames.h"
#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Logger/Logger.h"
#include "Rendering/Core/NamedDescriptorWriter.h"
#include "Rendering/Core/GPUCulling.h"
#include "Rendering/Core/GPUScene.h"
#include "Rendering/Materials/MaterialHelper.h"
#include <nlohmann/json.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <cstring>
#include <array>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{
using namespace ::GameEngine::Rendering;
namespace RG = ::GameEngine::Rendering::RenderGraph;
namespace
{
constexpr uint64_t kProbeIntervalFrames = 120;
void LoadPlanarShader(IDevice* device, const char* path, ComputePipelineId& pipeline,
                      std::unique_ptr<ShaderMeta>& meta, DescriptorSetLayoutDesc& layout)
{
    if (pipeline.IsValid()) return;
    ShaderPackage package;
    std::string error;
    if (!LoadShaderPkg(path, device->PreferredShaderSource(), package, &error))
    {
        LOG_WARNING("PlanarReflection: shader unavailable: {}", error);
        return;
    }
    const auto cs = package.stageBytes.find("cs");
    if (cs == package.stageBytes.end() || cs->second.empty()) return;
    meta = std::make_unique<ShaderMeta>(std::move(package.meta));
    ComputePipelineDesc desc{};
    desc.ComputeShader = std::make_shared<const std::vector<uint8_t>>(std::move(cs->second));
    desc.DebugName = path;
    MaterialHelper::ApplyShaderMetaToComputeDesc(*device, *meta, desc,
        MaterialBuilder::MergeMode::Auto, {true, 128},
        [&](uint32_t set, DescriptorSetLayoutDesc& value) { if (set == 0) layout = value; }, &error);
    pipeline = device->InternComputePipeline(std::move(desc));
}
// Bound the work that culling could possibly remove before paying for the
// full-screen receiver pass. Use the most expensive available mesh LOD and
// the live batch population. This is only a profitability decision.
bool HasMirrorGeometryWork(const GPUScene& scene, uint32_t width, uint32_t height)
{
    const uint64_t pixelQuads = ((uint64_t(width) + 1) / 2) * ((uint64_t(height) + 1) / 2);
    const auto& meshes = scene.GetMeshes();
    uint64_t triangles = 0;
    for (const auto& [key, counts] : scene.GetBatchRegistry().Counts())
    {
        const auto meshIndex = BatchRegistry::MeshIndexFromKey(key);
        if (meshIndex >= meshes.size()) continue;
        const auto& mesh = meshes[meshIndex];
        if (mesh.impostorCard != 0) continue;
        uint32_t indices = mesh.indexCount;
        for (auto count : mesh.lodIndexCount) indices = std::max(indices, count);
        triangles += uint64_t(indices / 3) * counts.Total();
        if (triangles >= pixelQuads) return true;
    }
    return false;
}
} // namespace

PlanarReflectionNode::~PlanarReflectionNode()
{
    if (m_Device && m_Sampler.IsValid()) m_Device->DestroySampler(m_Sampler);
}
bool PlanarReflectionNode::Initialize(std::string, std::string nodeJson, std::string* outError)
{
    try
    {
        const auto j = nlohmann::json::parse(nodeJson);
        m_Input = j.value("input", m_Input);
        m_Output = j.value("output", m_Output);
        return true;
    }
    catch (const std::exception& e)
    {
        if (outError) *outError = e.what();
        return false;
    }
}
void PlanarReflectionNode::Declare(RenderPipelineInstance& instance, const PipelineDeclareContext&)
{
    LoadShader(instance.GetRenderServices().GetDevice());
}
void PlanarReflectionNode::LoadShader(IDevice* device)
{
    if (!device) return;
    m_Device = device;

    LoadPlanarShader(device, "Shaders/planar_reflection_composite.shaderpkg", m_Pipeline, m_Meta, m_Layout);
    LoadPlanarShader(device, "Shaders/planar_reflection_blur.shaderpkg", m_BlurPipeline, m_BlurMeta, m_BlurLayout);
    LoadPlanarShader(device, "Shaders/planar_reflection_visibility.shaderpkg", m_VisibilityPipeline, m_VisibilityMeta, m_VisibilityLayout);
    LoadPlanarShader(device, "Shaders/planar_reflection_demand.shaderpkg", m_DemandPipeline, m_DemandMeta, m_DemandLayout);
    if (!m_Sampler.IsValid())
        m_Sampler = device->CreateSampler(SamplerDesc::MaterialLinearClamp("PlanarReflection.Clamp"));
}
RG::RGTexture PlanarReflectionNode::BlurCapture(ViewDeclare& d, RG::RGTexture source,
                                               float sigma, uint32_t index)
{
    if (sigma <= 0.0f || !m_BlurPipeline.IsValid()) return source;
    const auto resource = d.Frame.Graph().ResourceDesc(source.Id);
    TextureDesc desc{};
    desc.width = resource.Width; desc.height = resource.Height;
    desc.depth = 1; desc.arrayLayers = 1; desc.mipLevels = 1; desc.sampleCount = 1;
    desc.format = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
    desc.usage = static_cast<uint32_t>(TextureUsage::ShaderResource | TextureUsage::UnorderedAccess);
    const auto kernel = MakePlanarReflectionBlurKernel(sigma);
    struct Params { float AxisAndCount[4]; glm::vec4 Taps[7]; };
    auto paramsX = d.Frame.AllocUpload<Params>();
    auto paramsY = d.Frame.AllocUpload<Params>();
    if (!paramsX.Valid() || !paramsY.Valid()) return source;
    const auto params = std::array{paramsX, paramsY};
    RG::RGTexture outputs[2];
    const auto prefix = "Blur" + std::to_string(index);
    for (uint32_t axis = 0; axis < 2; ++axis)
    {
        const auto name = d.PassName((prefix + (axis == 0 ? ".Horizontal" : ".Vertical")).c_str());
        outputs[axis] = d.Frame.CreateTexture(name.c_str(), desc);
        if (!outputs[axis].IsValid()) return source;
        params[axis].Ptr->AxisAndCount[0] = axis == 0 ? 1.0f / desc.width : 0.0f;
        params[axis].Ptr->AxisAndCount[1] = axis == 1 ? 1.0f / desc.height : 0.0f;
        params[axis].Ptr->AxisAndCount[2] = static_cast<float>(kernel.Count);
        params[axis].Ptr->AxisAndCount[3] = 0;
        std::memcpy(params[axis].Ptr->Taps, kernel.Taps, sizeof(kernel.Taps));
    }
    for (uint32_t axis = 0; axis < 2; ++axis)
    {
        const auto input = axis == 0 ? source : outputs[0];
        const auto output = outputs[axis];
        const auto name = d.PassName((prefix + (axis == 0 ? ".Horizontal" : ".Vertical")).c_str());
        d.Frame.AddPass(name.c_str(), PassPhase::kDefault,
            [&](RG::RGPassBuilder& p)
            {
                p.UsePipeline(m_BlurPipeline);
                p.Read(input, RG::RGTextureRead::SampledCompute);
                p.Write(output, RG::RGTextureWrite::Storage);
            },
            [=, this](RG::RGContext& ctx)
            {
                auto* device = ctx.GetDevice();
                if (!device || !ctx.Cmd) return;
                const auto pipeline = ctx.GetOrCreatePipelineVariant(m_BlurPipeline);
                if (!pipeline.IsValid()) return;
                DescriptorSetDesc sd{};
                sd.layout = m_BlurLayout; sd.transient = true; sd.debugName = "PlanarReflection.Blur.Set0";
                const auto set = device->CreateDescriptorSet(sd);
                NamedDescriptorWriter writer(device, set, *m_BlurMeta, 0);
                writer.AddCombinedImageSampler("uSource", ctx.GetTexture(input), m_Sampler);
                writer.AddUniformBuffer("BlurParams", params[axis].Buffer,
                    params[axis].Offset, sizeof(Params));
                writer.Flush();
                Detail::BindStorageImageByName(device, set, *m_BlurMeta, "uOutput", ctx.GetTexture(output));
                ctx.Cmd->SetPipeline(pipeline);
                ctx.Cmd->BindDescriptorSet(0, set, pipeline);
                ctx.Cmd->Dispatch((desc.width + 7u) / 8u, (desc.height + 7u) / 8u, 1);
            });
    }
    return outputs[1];
}
TextureDesc PlanarReflectionNode::CompositeTargetDesc(uint32_t width, uint32_t height)
{
    TextureDesc desc{};
    desc.width = width; desc.height = height;
    desc.depth = 1; desc.arrayLayers = 1; desc.mipLevels = 1; desc.sampleCount = 1;
    desc.format = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
    desc.usage = static_cast<uint32_t>(TextureUsage::ShaderResource |
        TextureUsage::UnorderedAccess | TextureUsage::RenderTarget);
    return desc;
}
void PlanarReflectionNode::ResolveFeedback(DemandFeedback& feedback, uint64_t frame)
{
    feedback.LastUsed = frame;
    if (feedback.Ticket)
    {
        BufferReadbackResult sample;
        if (feedback.Ticket->TryGet(sample))
        {
            uint32_t rejected = 0;
            if (sample.bytes.size() == sizeof(rejected))
            {
                std::memcpy(&rejected, sample.bytes.data(), sizeof(rejected));
                feedback.Bypass = (rejected == 0);
            }
            feedback.NextProbe = frame + kProbeIntervalFrames;
            feedback.Ticket.reset();
        }
        else if (feedback.Ticket->IsConsumed())
            feedback.Ticket.reset();
    }
}

PlanarReflectionNode::DemandMap PlanarReflectionNode::DeclareDemand(ViewDeclare& d, uint32_t index,
    float scale, float blurSigma, RG::RGTexture depth, RG::RGTexture normal, PipelineBufferBindingRG viewParams,
    PipelineBufferBindingRG planeParams)
{
    RG::RGBuffer demand{};
    const int32_t captureWidth = std::max(1, static_cast<int32_t>(std::ceil(d.RenderWidth * scale)));
    const int32_t captureHeight = std::max(1, static_cast<int32_t>(std::ceil(d.RenderHeight * scale)));
    const int32_t rowWords = (captureWidth + 511) / 512;
    const uint32_t demandBytes = (rowWords * ((captureHeight + 15) / 16) + 1) * sizeof(uint32_t);
    const uint32_t groupsX = (d.RenderWidth + 7) / 8;
    const uint32_t groupsY = (d.RenderHeight + 7) / 8;
    const auto* gpuScene = d.Services.GetGPUScene();
    if (gpuScene && !d.Services.GetProfile().IsCompat() && m_DemandPipeline.IsValid() &&
        m_VisibilityPipeline.IsValid() &&
        HasMirrorGeometryWork(*gpuScene, d.RenderWidth, d.RenderHeight))
    {
        BufferDesc tileDesc{};
        tileDesc.size = demandBytes;
        tileDesc.stride = sizeof(uint32_t);
        tileDesc.usage = static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::TransferDst);
        tileDesc.memoryUsage = BufferMemoryUsage::DeviceLocal;
        demand = d.Frame.CreateBuffer(d.PassName(("DemandTiles" + std::to_string(index)).c_str()).c_str(), tileDesc);
    }
    if (demand.IsValid())
    {
        d.Frame.AddPass(d.PassName(("ClearDemand" + std::to_string(index)).c_str()).c_str(), PassPhase::kDefault,
            [&](RG::RGPassBuilder& p) { p.Write(demand, RG::RGBufferWrite::CopyDst); },
            [=](RG::RGContext& ctx) { ctx.Cmd->FillBuffer(ctx.GetBuffer(demand), 0, demandBytes, 0); });
        const int32_t padding = static_cast<int32_t>(std::ceil(3.0f * blurSigma)) + 3;
        const std::array<int32_t, 4> tileParams{captureWidth, captureHeight, padding, rowWords};
        d.Frame.AddPass(d.PassName(("MarkDemand" + std::to_string(index)).c_str()).c_str(), PassPhase::kDefault,
            [&](RG::RGPassBuilder& p)
            {
                p.UsePipeline(m_DemandPipeline);
                p.Read(depth, RG::RGTextureRead::SampledCompute);
                p.Read(normal, RG::RGTextureRead::SampledCompute);
                p.Write(demand, RG::RGBufferWrite::Storage);
            },
            [=, this](RG::RGContext& ctx)
            {
                auto* device = ctx.GetDevice();
                auto pipeline = ctx.GetOrCreatePipelineVariant(m_DemandPipeline);
                if (!device || !ctx.Cmd || !pipeline.IsValid()) return;
                DescriptorSetDesc sd{};
                sd.layout = m_DemandLayout; sd.transient = true;
                sd.debugName = "PlanarReflection.Demand.Set0";
                const auto set = device->CreateDescriptorSet(sd);
                if (!set.IsValid() || !ctx.GetTexture(depth).IsValid() || !ctx.GetTexture(normal).IsValid() ||
                    !ctx.GetBuffer(demand).IsValid()) return;
                NamedDescriptorWriter writer(device, set, *m_DemandMeta, 0);
                writer.AddCombinedImageSampler("uDepth", ctx.GetTexture(depth), m_Sampler);
                writer.AddCombinedImageSampler("uNormalRoughness", ctx.GetTexture(normal), m_Sampler);
                writer.AddUniformBuffer("ViewParams", viewParams.Buffer, viewParams.Offset, viewParams.Size);
                writer.AddUniformBuffer("PlanarParams", planeParams.Buffer, planeParams.Offset, planeParams.Size);
                writer.AddStorageBuffer("CaptureTiles", ctx.GetBuffer(demand), 0, demandBytes);
                writer.Flush();
                ctx.Cmd->SetPipeline(pipeline);
                ctx.Cmd->BindDescriptorSet(0, set, pipeline);
                ctx.Cmd->SetPushConstants(tileParams);
                ctx.Cmd->Dispatch(groupsX, groupsY, 1);
            });
    }
    return {demand, captureWidth, captureHeight, rowWords, demandBytes};
}

RG::RGBuffer PlanarReflectionNode::DeclareVisibility(ViewDeclare& d, uint32_t index, ViewId view,
    const CameraData& reflected, DemandMap map, DemandFeedback& feedback, bool probe)
{
    auto* scene = d.Services.GetGPUScene();
    auto* culling = d.Services.GetGPUCullingPipeline();
    if (!map.Tiles.IsValid() || !m_VisibilityPipeline.IsValid() || !scene || !culling ||
        scene->IsDirty() || d.Services.GetProfile().IsCompat() || reflected.renderOriginSector[0] ||
        reflected.renderOriginSector[1] || reflected.renderOriginSector[2]) return {};
    const uint32_t count = scene->GetInstanceCount();
    const uint64_t meshBytes = scene->GetMeshes().size() * sizeof(GPUMesh);
    if (!count || !meshBytes) return {};
    const auto objects = scene->ImportFrameResources(d.Frame);
    const auto margins = culling->FrameDeformationMargins(d.Frame);
    if (!objects.Instances.IsValid() || !objects.Meshes.IsValid() || !margins.Valid()) return {};
    auto original = objects.Instances;
    uint64_t offset = 0;
    uint32_t hasOriginal = 0;
    const uint32_t bytes = count * sizeof(uint32_t);
    for (const auto& range : culling->GetViewVisibilityRanges())
    {
        if (range.viewId != view || range.cascadeIndex != kCullingCascadeIndexNone || range.slicePhase != 0) continue;
        original = d.Services.FrameRG().Visibility;
        if (!original.IsValid() || range.visibilityCount < count) return {};
        offset = sizeof(uint32_t) * static_cast<uint64_t>(range.visibilityOffset);
        hasOriginal = 1;
        break;
    }
    BufferDesc visibilityDesc{};
    const size_t visibilityBytes = size_t(bytes) + (probe ? sizeof(uint32_t) : 0);
    visibilityDesc.size = visibilityBytes; visibilityDesc.stride = sizeof(uint32_t);
    visibilityDesc.usage = static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::TransferSrc | BufferUsage::TransferDst);
    visibilityDesc.memoryUsage = BufferMemoryUsage::DeviceLocal;
    const auto result = d.Frame.CreateBuffer(d.PassName(("DemandVisibility" + std::to_string(index)).c_str()).c_str(), visibilityDesc);
    if (!result.IsValid()) return {};
    // The unfiltered view remains drawable if the visibility dispatch cannot run.
    d.Frame.AddPass(d.PassName(("InitializeVisibility" + std::to_string(index)).c_str()).c_str(), PassPhase::kDefault,
        [&](RG::RGPassBuilder& p)
        {
            if (hasOriginal) p.Read(original, RG::RGBufferRead::CopySrc);
            p.Write(result, RG::RGBufferWrite::CopyDst);
        },
        [=](RG::RGContext& ctx)
        {
            const auto destination = ctx.GetBuffer(result);
            if (hasOriginal) ctx.Cmd->CopyBuffer(ctx.GetBuffer(original), destination, bytes, offset);
            else ctx.Cmd->FillBuffer(destination, 0, bytes, 1);
            if (probe) ctx.Cmd->FillBuffer(destination, bytes, sizeof(uint32_t), 0);
        });
    struct CullParams { glm::mat4 Matrix; int32_t Width, Height, RowWords; uint32_t HasOriginal; };
    const CullParams pc{glm::make_mat4(reflected.viewProj.Data()), map.Width, map.Height, map.RowWords, hasOriginal};
    d.Frame.AddPass(d.PassName(("CullDemand" + std::to_string(index)).c_str()).c_str(), PassPhase::kDefault,
        [&](RG::RGPassBuilder& p)
        {
            p.UsePipeline(m_VisibilityPipeline);
            for (auto buffer : {map.Tiles, objects.Instances, objects.Meshes}) p.Read(buffer, RG::RGBufferRead::Storage);
            if (hasOriginal) p.Read(original, RG::RGBufferRead::Storage);
            p.Write(result, RG::RGBufferWrite::Storage);
        },
        [=, this](RG::RGContext& ctx)
        {
            auto* device = ctx.GetDevice();
            auto pipeline = ctx.GetOrCreatePipelineVariant(m_VisibilityPipeline);
            if (!device || !ctx.Cmd || !pipeline.IsValid()) return;
            DescriptorSetDesc sd{}; sd.layout = m_VisibilityLayout; sd.transient = true;
            sd.debugName = "PlanarReflection.Visibility.Set0";
            const auto set = device->CreateDescriptorSet(sd);
            if (!set.IsValid() || !ctx.GetBuffer(map.Tiles).IsValid() || !ctx.GetBuffer(result).IsValid() ||
                !ctx.GetBuffer(objects.Instances).IsValid() || !ctx.GetBuffer(objects.Meshes).IsValid() ||
                !ctx.GetBuffer(original).IsValid()) return;
            NamedDescriptorWriter writer(device, set, *m_VisibilityMeta, 0);
            writer.AddStorageBuffer("CaptureTiles", ctx.GetBuffer(map.Tiles), 0, map.Bytes);
            writer.AddStorageBuffer("InstanceBuffer", ctx.GetBuffer(objects.Instances), 0, sizeof(GPUInstance) * count);
            writer.AddStorageBuffer("MeshBuffer", ctx.GetBuffer(objects.Meshes), 0, meshBytes);
            writer.AddStorageBuffer("OriginalVisibility", ctx.GetBuffer(original), offset, hasOriginal ? bytes : sizeof(uint32_t));
            writer.AddStorageBuffer("FilteredVisibility", ctx.GetBuffer(result), 0, visibilityBytes);
            writer.AddStorageBuffer("DeformationMarginBuffer", margins.Buffer, margins.Offset, margins.Bytes);
            writer.Flush();
            ctx.Cmd->SetPipeline(pipeline); ctx.Cmd->BindDescriptorSet(0, set, pipeline);
            ctx.Cmd->SetPushConstants(pc); ctx.Cmd->Dispatch((count + 63) / 64, 1, 1);
        });
    if (probe)
        feedback.Ticket = RequestBufferReadbackRG(m_Device, d.Frame, result, bytes, sizeof(uint32_t), "Mirror.DemandProbe");
    return result;
}

void PlanarReflectionNode::DeclareForView(ViewDeclare& d)
{
    auto input = d.ResolveTexture(m_Input);
    if (input.IsValid()) d.PublishTexture(m_Output, input);
    auto* feature = d.Services.GetFeature<PlanarReflectionFeature>();
    if (!input.IsValid() || !feature || !m_Pipeline.IsValid() || !m_Sampler.IsValid()) return;
    const uint64_t frame = d.Frame.FrameIndex();
    if (frame % kProbeIntervalFrames == 0)
        m_DemandFeedback.EraseIf([frame](uint64_t, const DemandFeedback& feedback)
        {
            return frame > feedback.LastUsed && frame - feedback.LastUsed > 2 * kProbeIntervalFrames;
        });
    auto planes = feature->GetPlanes(d.View);
    if (planes.empty()) return;
    const auto normal = d.ResolveTexture(Names::View::NormalRoughnessWritten);
    const auto weight = d.ResolveTexture(Names::View::SSRSpecularWeightWritten);
    const auto radiance = d.ResolveTexture(Names::View::SSRSpecularRadianceWritten);
    const auto depth = d.ViewDepthResolved;
    const auto viewParams = d.ResolveBuffer(Names::Res::ViewParams);
    if (!normal.IsValid() || !weight.IsValid() || !radiance.IsValid() || !depth.IsValid() ||
        !viewParams.IsValid() || !d.RenderWidth || !d.RenderHeight) return;
    RG::RGTexture mask{};
    const auto desc = CompositeTargetDesc(d.RenderWidth, d.RenderHeight);
    struct Params
    {
        float ReflectionViewProj[16];
        float WorldToLocal[16];
        float Plane[4];
        float Settings[4];
        float Flags[4];
        float Viewport[4];
    };
    const auto viewport = ComputeViewportRect(
        d.Services.Views().GetViewLetterbox(d.View.id), d.RenderWidth, d.RenderHeight);
    uint32_t index = 0;
    for (const auto& plane : planes)
    {
        const auto* camera = d.Services.Views().FindCameraData(d.View.cameraId);
        CameraData reflected{};
        if (!camera || !MakePlanarReflectionCamera(*camera, plane, reflected)) continue;
        const float blurSigma = PlanarReflectionBlurSigma(plane.Settings.MaxRoughness,
                                                         plane.Settings.ResolutionScale);
        auto params = d.Frame.AllocUpload<Params>();
        if (!params.Valid()) continue;
        std::memcpy(params.Ptr->ReflectionViewProj, reflected.viewProj.Data(), sizeof(float) * 16);
        std::memcpy(params.Ptr->WorldToLocal, glm::value_ptr(plane.WorldToLocal), sizeof(float) * 16);
        std::memcpy(params.Ptr->Plane, glm::value_ptr(plane.Equation), sizeof(float) * 4);
        params.Ptr->Settings[0] = 1.0f;
        params.Ptr->Settings[1] = plane.Settings.MaxRoughness;
        params.Ptr->Settings[2] = kPlanarSurfaceTolerance;
        params.Ptr->Settings[3] = kPlanarEdgeFade;
        params.Ptr->Flags[0] = mask.IsValid() ? 1.0f : 0.0f;
        params.Ptr->Flags[1] = 0.0f;
        params.Ptr->Flags[2] = params.Ptr->Flags[3] = 0.0f;
        params.Ptr->Viewport[0] = viewport.X;
        params.Ptr->Viewport[1] = viewport.Y;
        params.Ptr->Viewport[2] = viewport.Width;
        params.Ptr->Viewport[3] = viewport.Height;
        const uint64_t key = (uint64_t(static_cast<uint32_t>(d.View.id)) << 32) | plane.EntityId;
        auto& feedback = m_DemandFeedback.GetOrInsert(key);
        ResolveFeedback(feedback, frame);
        // A previous result selects between full rendering and a fresh filter.
        // Object visibility always comes from the current frame.
        const bool probe = !feedback.Ticket && frame >= feedback.NextProbe;
        DemandMap map{};
        if (!feedback.Bypass || probe)
            map = DeclareDemand(d, index, plane.Settings.ResolutionScale, blurSigma, depth, normal,
                                viewParams, {params.Buffer, params.Offset, sizeof(Params), {}});
        const auto filter = [this, &d, &reflected, &feedback, index, map, probe](ViewId mirror)
        {
            return DeclareVisibility(d, index, mirror, reflected, map, feedback, probe);
        };
        const auto capture = feature->DeclareCapture(d, plane, reflected, filter);
        if (!capture.Color.IsValid()) continue;
        const auto captureColor = BlurCapture(d, capture.Color, blurSigma, index);
        params.Ptr->Flags[1] = captureColor.Id != capture.Color.Id ? blurSigma : 0.0f;
        const std::string suffix = "Composite" + std::to_string(index++);
        // Fullscreen consumers resolve their source physical during declaration.
        // Keep the composited HDR pool-backed, like the pipeline's other HDR outputs.
        const auto output = d.Frame.ImportPersistentTexture(d.PassName(suffix.c_str()).c_str(), desc);
        auto maskDesc = desc;
        maskDesc.usage = static_cast<uint32_t>(TextureUsage::ShaderResource | TextureUsage::UnorderedAccess);
        maskDesc.format = static_cast<uint32_t>(TextureFormat::R16_FLOAT);
        const auto nextMask = d.Frame.CreateTexture(d.PassName((suffix + ".Mask").c_str()).c_str(), maskDesc);
        if (!output.IsValid() || !nextMask.IsValid()) continue;
        // A first-pass fallback descriptor is bound but never read (Flags.x=0).
        const auto previousMask = mask.IsValid() ? mask : depth;
        const auto source = input;
        const uint32_t gx = (d.RenderWidth + 7u) / 8u, gy = (d.RenderHeight + 7u) / 8u;
        d.Frame.AddPass(d.PassName(suffix.c_str()).c_str(), PassPhase::kDefault,
            [&](RG::RGPassBuilder& p)
            {
                p.UsePipeline(m_Pipeline);
                for (auto texture : {source, capture.Color, captureColor, depth, normal, weight, radiance, previousMask})
                    p.Read(texture, RG::RGTextureRead::SampledCompute);
                p.Write(output, RG::RGTextureWrite::Storage);
                p.Write(nextMask, RG::RGTextureWrite::Storage);
            },
            [=, this](RG::RGContext& ctx)
            {
                auto* device = ctx.GetDevice();
                if (!device || !ctx.Cmd) return;
                const auto pipeline = ctx.GetOrCreatePipelineVariant(m_Pipeline);
                if (!pipeline.IsValid()) return;
                DescriptorSetDesc setDesc{};
                setDesc.layout = m_Layout; setDesc.transient = true;
                setDesc.debugName = "PlanarReflection.Composite.Set0";
                const auto set = device->CreateDescriptorSet(setDesc);
                NamedDescriptorWriter writer(device, set, *m_Meta, 0);
                writer.AddCombinedImageSampler("uScene", ctx.GetTexture(source), m_Sampler);
                writer.AddCombinedImageSampler("uCapture", ctx.GetTexture(captureColor), m_Sampler);
                writer.AddCombinedImageSampler("uSharpCapture", ctx.GetTexture(capture.Color), m_Sampler);
                writer.AddCombinedImageSampler("uDepth", ctx.GetTexture(depth), m_Sampler);
                writer.AddCombinedImageSampler("uNormalRoughness", ctx.GetTexture(normal), m_Sampler);
                writer.AddCombinedImageSampler("uSpecularWeight", ctx.GetTexture(weight), m_Sampler);
                writer.AddCombinedImageSampler("uSpecularRadiance", ctx.GetTexture(radiance), m_Sampler);
                writer.AddCombinedImageSampler("uPreviousMask", ctx.GetTexture(previousMask), m_Sampler);
                writer.AddUniformBuffer("ViewParams", viewParams.Buffer, viewParams.Offset, viewParams.Size);
                writer.AddUniformBuffer("PlanarParams", params.Buffer, params.Offset, sizeof(Params));
                writer.Flush();
                Detail::BindStorageImageByName(device, set, *m_Meta, "uOutput", ctx.GetTexture(output));
                Detail::BindStorageImageByName(device, set, *m_Meta, "uMask", ctx.GetTexture(nextMask));
                ctx.Cmd->SetPipeline(pipeline);
                ctx.Cmd->BindDescriptorSet(0, set, pipeline);
                ctx.Cmd->Dispatch(gx, gy, 1);
            });
        input = output; mask = nextMask;
    }
    d.PublishTexture(m_Output, input);
    if (mask.IsValid()) d.PublishTexture(Names::View::PlanarReflectionMask, mask);
}

void PlanarReflectionNode::RequestPipelinesAhead(const ViewPipelinesAhead& ahead)
{
    IDevice* device = ahead.Services.GetDevice();
    if (!device || ahead.View.worldPaused)
        return;
    LoadShader(device);
    const auto* feature = ahead.Services.GetFeature<PlanarReflectionFeature>();
    if (!feature || !m_Pipeline.IsValid() || !m_Sampler.IsValid())
        return;
    const auto planes = feature->GetPlanes(ahead.View);
    if (planes.empty())
        return;
    device->RequestComputePipeline(m_Pipeline);
    if (m_VisibilityPipeline.IsValid())
        device->RequestComputePipeline(m_VisibilityPipeline);
    if (m_DemandPipeline.IsValid())
        device->RequestComputePipeline(m_DemandPipeline);
    if (m_BlurPipeline.IsValid())
    {
        for (const auto& plane : planes)
        {
            if (PlanarReflectionBlurSigma(plane.Settings.MaxRoughness, plane.Settings.ResolutionScale) > 0.0f)
            {
                device->RequestComputePipeline(m_BlurPipeline);
                break;
            }
        }
    }
}
}
