#include "Rendering/Passes/ViewCompositePass.h"

#include "Logger/Logger.h"
#include "Mathematics/Vector2.h"
#include "Mathematics/Vector4.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/NamedDescriptorWriter.h"
#include "Rendering/Core/NamedPushConstantWriter.h"
#include "Rendering/Core/Pipeline/PipelineTypes.h"
#include "Rendering/Materials/MaterialHelper.h"
#include "Rendering/Materials/Shader/ShaderMeta.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"
#include "Types/FlatMap.h"

#include <memory>
#include <string>
#include <vector>

namespace GameEngine::Rendering::Passes
{
namespace
{
constexpr const char* kPackage = "Shaders/view_composite.shaderpkg";

struct CompositeShaders
{
    std::shared_ptr<const std::vector<uint8_t>> Vertex;
    std::shared_ptr<const std::vector<uint8_t>> Fragment;
    ShaderMeta Meta;
    bool Loaded = false;
    bool Warned = false;
};

// The shaders load once; a failed load retries on the next declaration and warns once.
CompositeShaders& LoadCompositeShaders(const IDevice& device)
{
    static CompositeShaders shaders;
    if (shaders.Loaded)
        return shaders;
    ShaderPackage package{};
    std::string error;
    if (LoadShaderPkg(kPackage, device.PreferredShaderSource(), package, &error))
    {
        if (auto vertex = package.stageBytes.find("vs"); vertex != package.stageBytes.end())
            shaders.Vertex = std::make_shared<const std::vector<uint8_t>>(std::move(vertex->second));
        if (auto fragment = package.stageBytes.find("fs"); fragment != package.stageBytes.end())
            shaders.Fragment = std::make_shared<const std::vector<uint8_t>>(std::move(fragment->second));
        shaders.Meta = std::move(package.meta);
    }
    shaders.Loaded = shaders.Vertex && !shaders.Vertex->empty() && shaders.Fragment && !shaders.Fragment->empty();
    if (!shaders.Loaded && !shaders.Warned)
    {
        shaders.Warned = true;
        Logger::Log::Warning("ViewComposite: {} did not load ({}); no view composites until it does", kPackage,
                             error);
    }
    return shaders;
}

struct CompositePipeline
{
    GraphicsPipelineId Id{};
    DescriptorSetLayoutDesc Set0{};
};

// What a device keeps between declarations: the sampler and the pipeline of each blend.
struct CompositeDeviceState
{
    SamplerHandle Sampler{};
    CompositePipeline Replace{};
    CompositePipeline Over{};
};

FlatMap<IDevice*, CompositeDeviceState> g_States;

CompositeDeviceState& DeviceState(IDevice& device)
{
    if (CompositeDeviceState* state = g_States.Find(&device))
        return *state;
    device.RegisterPerDeviceCacheCleanup("Passes.ViewComposite",
                                         [](IDevice* d) { CleanupViewCompositePassForDevice(d); });
    return g_States.GetOrInsert(&device);
}

SamplerHandle LinearClampSampler(IDevice& device)
{
    CompositeDeviceState& state = DeviceState(device);
    if (state.Sampler.IsValid())
        return state.Sampler;
    SamplerDesc desc{};
    desc.minFilter = 1; // linear
    desc.magFilter = 1;
    desc.mipFilter = 0;
    desc.addressModeU = 2; // clamp to edge
    desc.addressModeV = 2;
    desc.addressModeW = 2;
    desc.debugName = "ViewComposite.LinearClamp";
    state.Sampler = device.CreateSampler(desc);
    return state.Sampler;
}

bool InternCompositePipeline(IDevice& device, const CompositeShaders& shaders, ViewCompositeBlend blend,
                             CompositePipeline& out)
{
    GraphicsPipelineDesc desc{};
    desc.Kind = GraphicsPipelineKind::VertexFragment;
    desc.VertexShader = shaders.Vertex;
    desc.PixelShader = shaders.Fragment;
    desc.Topology = PrimitiveTopology::TriangleList;
    desc.Rasterization.cullMode = CullModeFlagBits::None;
    desc.Rasterization.frontFace = FrontFace::CounterClockwise;
    desc.DepthStencil.depthTestEnable = false;
    desc.DepthStencil.depthWriteEnable = false;
    DynamicStateInfo dynamicState{};
    dynamicState.states.push_back(DynamicState::Viewport);
    dynamicState.states.push_back(DynamicState::Scissor);
    desc.DynamicState = std::move(dynamicState);
    ColorBlendAttachmentState attachment{};
    if (blend == ViewCompositeBlend::PremultipliedOver)
    {
        attachment.blendEnable = true;
        attachment.srcColorBlendFactor = BlendFactor::One;
        attachment.dstColorBlendFactor = BlendFactor::OneMinusSrcAlpha;
        attachment.srcAlphaBlendFactor = BlendFactor::One;
        attachment.dstAlphaBlendFactor = BlendFactor::OneMinusSrcAlpha;
    }
    desc.ColorBlend.attachments.push_back(attachment);
    desc.DebugName = blend == ViewCompositeBlend::PremultipliedOver ? "ViewComposite.Over" : "ViewComposite.Replace";
    std::string error;
    const bool applied = MaterialHelper::ApplyShaderMetaToGraphicsDesc(
        device, shaders.Meta, desc, MaterialBuilder::MergeMode::Auto, {true, 128},
        [&out](uint32_t setIndex, DescriptorSetLayoutDesc& layout)
        {
            if (setIndex == 0)
                out.Set0 = layout;
        },
        &error);
    if (!applied)
    {
        Logger::Log::Error("ViewComposite: the shader meta of {} was refused ({})", kPackage, error);
        return false;
    }
    out.Id = device.InternGraphicsPipeline(std::move(desc));
    return out.Id.IsValid();
}

// The pipeline of one blend, interned once per device.
const CompositePipeline* CompositePipelineFor(IDevice& device, const CompositeShaders& shaders,
                                              ViewCompositeBlend blend)
{
    CompositeDeviceState& state = DeviceState(device);
    CompositePipeline& pipeline = blend == ViewCompositeBlend::PremultipliedOver ? state.Over : state.Replace;
    if (!pipeline.Id.IsValid() && !InternCompositePipeline(device, shaders, blend, pipeline))
        return nullptr;
    return &pipeline;
}

// One draw of the pass: a rect, the program's values, and the pipeline it runs.
struct CompositeDraw
{
    GraphicsPipelineId Pipeline{};
    Mathematics::RectInt Rect{};
    NamedPushConstantWriter Values;
};

struct CompositePassData
{
    DescriptorSetLayoutDesc Set0{};
    DescriptorSetHandle Descriptors{};
    std::optional<CompositeDraw> Fill;
    std::optional<CompositeDraw> Image;
};

NamedPushConstantWriter MakeValues(const ShaderMeta& meta, Mathematics::Vector2 uvScale, Mathematics::Vector2 uvBias,
                                   const ColorLinear& fillColor, bool fill)
{
    NamedPushConstantWriter values(meta, meta.PushConstants.empty() ? std::string{} : meta.PushConstants[0].Name);
    values.Add("uvScale", uvScale);
    values.Add("uvBias", uvBias);
    values.Add("fillColor", Mathematics::Vector4{fillColor.r, fillColor.g, fillColor.b, fillColor.a});
    values.Add("fill", static_cast<int32_t>(fill ? 1 : 0));
    return values;
}

bool PrepareCompositeDescriptors(RenderGraph::RGPrepareContext& context, RenderGraph::RGTexture source,
                                 const ShaderMeta& meta, CompositePassData& data)
{
    IDevice* device = context.GetDevice();
    if (!device)
        return false;
    const TextureHandle texture = context.GetTexture(source);
    const SamplerHandle sampler = LinearClampSampler(*device);
    if (!texture.IsValid() || !sampler.IsValid())
        return false;
    DescriptorSetDesc desc{};
    desc.layout = data.Set0;
    desc.transient = true;
    desc.debugName = "ViewComposite.DS0";
    data.Descriptors = device->CreateDescriptorSet(desc);
    if (!data.Descriptors.IsValid())
        return false;
    NamedDescriptorWriter writer(device, data.Descriptors, meta, 0);
    writer.AddCombinedImageSampler("uSource", texture, sampler);
    writer.Flush();
    return true;
}

void RecordCompositeDraw(RenderGraph::RGContext& context, const CompositeDraw& draw, DescriptorSetHandle descriptors)
{
    const PipelineHandle pipeline =
        context.GetDevice()->TryGetWarmGraphicsPipeline(draw.Pipeline, context.BuildCurrentFormatKey());
    if (!pipeline.IsValid())
        return;
    context.Cmd->SetPipeline(pipeline);
    draw.Values.Flush(context.Cmd);
    context.Cmd->SetViewport(static_cast<float>(draw.Rect.X), static_cast<float>(draw.Rect.Y),
                             static_cast<float>(draw.Rect.Width), static_cast<float>(draw.Rect.Height));
    context.Cmd->SetScissor(static_cast<uint32_t>(draw.Rect.X), static_cast<uint32_t>(draw.Rect.Y),
                            static_cast<uint32_t>(draw.Rect.Width), static_cast<uint32_t>(draw.Rect.Height));
    context.Cmd->BindDescriptorSet(0, descriptors, pipeline);
    context.Cmd->Draw(3, 1);
}

void RecordComposite(RenderGraph::RGContext& context, const CompositePassData& data)
{
    if (!context.Cmd || !context.GetDevice())
        return;
    if (data.Fill)
        RecordCompositeDraw(context, *data.Fill, data.Descriptors);
    if (data.Image)
        RecordCompositeDraw(context, *data.Image, data.Descriptors);
}

bool RefuseComposite(const char* passName, const char* reason)
{
    Logger::Log::Error("ViewComposite '{}': {}; the pass is not declared", passName, reason);
    return false;
}

bool AcceptsCompositeParams(const RenderGraph::RGFrame& frame, const ViewCompositeParamsRG& params,
                            const char* passName)
{
    if (!params.Source.IsValid() || !params.Destination.IsValid())
        return RefuseComposite(passName, "the source or the destination is not a texture of the frame");
    if (params.Source.Id == params.Destination.Id)
        return RefuseComposite(passName, "the source is the destination");
    const RenderGraph::RGResourceDesc& source = frame.Graph().ResourceDesc(params.Source.Id);
    const RenderGraph::RGResourceDesc& destination = frame.Graph().ResourceDesc(params.Destination.Id);
    if (source.SampleCount > 1 || destination.SampleCount > 1)
        return RefuseComposite(passName, "the source and the destination must have one sample; resolve first");
    return true;
}
} // namespace

void RequestViewCompositePipelines(IDevice& device, const PipelineFormatKey& formats, ViewCompositeBlend blend,
                                   bool includeReplace)
{
    const CompositeShaders& shaders = LoadCompositeShaders(device);
    if (!shaders.Loaded)
        return;
    if (includeReplace || blend == ViewCompositeBlend::Replace)
    {
        if (const CompositePipeline* p = CompositePipelineFor(device, shaders, ViewCompositeBlend::Replace);
            p && p->Id.IsValid())
            device.RequestGraphicsPipeline(p->Id, formats);
    }
    if (blend != ViewCompositeBlend::Replace)
    {
        if (const CompositePipeline* p = CompositePipelineFor(device, shaders, blend); p && p->Id.IsValid())
            device.RequestGraphicsPipeline(p->Id, formats);
    }
}

void CleanupViewCompositePassForDevice(IDevice* device)
{
    if (!device)
        return;
    const CompositeDeviceState* state = g_States.Find(device);
    if (!state)
        return;
    if (state->Sampler.IsValid())
        device->DestroySampler(state->Sampler);
    g_States.Erase(device);
}

RenderGraph::RGPass AddViewCompositePassRG(RenderGraph::RGFrame& frame, const ViewCompositeParamsRG& params,
                                           const char* passName)
{
    IDevice* device = frame.Device();
    if (!device || !AcceptsCompositeParams(frame, params, passName))
        return {};
    const CompositeShaders& shaders = LoadCompositeShaders(*device);
    if (!shaders.Loaded)
        return {};

    const RenderGraph::RGResourceDesc& destinationDesc = frame.Graph().ResourceDesc(params.Destination.Id);
    const Mathematics::RectInt whole{0, 0, static_cast<int32_t>(destinationDesc.Width),
                                     static_cast<int32_t>(destinationDesc.Height)};
    const bool scissored = !params.Scissor.IsEmpty();
    const Mathematics::RectInt writable = scissored ? params.Scissor.Intersection(whole) : whole;
    const Mathematics::RectInt imageRect = params.Viewport.Intersection(writable);
    const bool clearsWhole = params.Clear.has_value() && !scissored;
    const bool fillsRect = params.Clear.has_value() && scissored && !writable.IsEmpty();
    if (imageRect.IsEmpty() && !clearsWhole && !fillsRect)
    {
        RefuseComposite(passName, "the viewport and the scissor leave nothing of the destination to write");
        return {};
    }

    const CompositePipeline* replacePipeline = CompositePipelineFor(*device, shaders, ViewCompositeBlend::Replace);
    const CompositePipeline* imagePipelineEntry =
        params.Blend == ViewCompositeBlend::Replace ? replacePipeline
                                                    : CompositePipelineFor(*device, shaders, params.Blend);
    if (!replacePipeline || !imagePipelineEntry)
        return {};
    const CompositePipeline replace = *replacePipeline;
    const GraphicsPipelineId imagePipeline = imagePipelineEntry->Id;

    auto* data = frame.AllocatePassData<CompositePassData>();
    data->Set0 = replace.Set0;
    if (fillsRect)
        data->Fill = CompositeDraw{replace.Id, writable,
                                   MakeValues(shaders.Meta, {1.0f, 1.0f}, {0.0f, 0.0f}, *params.Clear, true)};
    if (!imageRect.IsEmpty())
    {
        // vUV spans the drawn rect; the source spans the whole viewport, so a clipped rect takes its share.
        const float viewportWidth = static_cast<float>(params.Viewport.Width);
        const float viewportHeight = static_cast<float>(params.Viewport.Height);
        Mathematics::Vector2 scale{static_cast<float>(imageRect.Width) / viewportWidth,
                                   static_cast<float>(imageRect.Height) / viewportHeight};
        Mathematics::Vector2 bias{static_cast<float>(imageRect.X - params.Viewport.X) / viewportWidth,
                                  static_cast<float>(imageRect.Y - params.Viewport.Y) / viewportHeight};
        if (params.FlipRows)
        {
            scale.y = -scale.y;
            bias.y = 1.0f - bias.y;
        }
        data->Image = CompositeDraw{imagePipeline, imageRect,
                                    MakeValues(shaders.Meta, scale, bias, ColorLinear(0.0f, 0.0f, 0.0f, 0.0f), false)};
    }

    RenderGraph::RGAttachmentOps ops{};
    ops.Store = RenderGraph::RGStoreOp::Store;
    if (clearsWhole)
    {
        ops.Load = RenderGraph::RGLoadOp::Clear;
        ops.Clear.Color = *params.Clear;
    }
    else if (params.Blend == ViewCompositeBlend::Replace && imageRect == whole)
    {
        ops.Load = RenderGraph::RGLoadOp::DontCare;
        ops.WritesEveryPixel = destinationDesc.MipLevels <= 1;
    }
    else
    {
        ops.Load = RenderGraph::RGLoadOp::Load;
    }

    const RenderGraph::RGTexture source = params.Source;
    const RenderGraph::RGTexture destination = params.Destination;
    const bool drawsImage = data->Image.has_value();
    const GraphicsPipelineId fillPipeline = data->Fill ? replace.Id : GraphicsPipelineId{};
    return frame.AddPass(
        passName, PassPhase::kFinalize,
        [data, source, destination, ops, drawsImage, imagePipeline, fillPipeline,
         meta = &shaders.Meta](RenderGraph::RGPassBuilder& pass)
        {
            if (drawsImage)
                pass.UsePipeline(imagePipeline);
            if (fillPipeline.IsValid())
                pass.UsePipeline(fillPipeline);
            pass.Read(source, RenderGraph::RGTextureRead::Sampled);
            // Mip 0 only: an attachment view has one mip on WebGPU and Vulkan.
            pass.AttachColor(0, destination, ops, RenderGraph::RGRange{0, 1, 0, 1});
            pass.Prepare([data, source, meta](RenderGraph::RGPrepareContext& context)
                         { return PrepareCompositeDescriptors(context, source, *meta, *data); });
        },
        [data](RenderGraph::RGContext& context) { RecordComposite(context, *data); });
}

} // namespace GameEngine::Rendering::Passes
