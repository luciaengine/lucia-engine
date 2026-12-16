#include "Engine/Rendering/Pipeline/Nodes/DecalProjectorNode.h"
#include "Mathematics/Interpolation.h"

#include "Components/Rendering/DecalProjector.h"
#include "Components/Rendering/RenderLayer.h"
#include "Components/SceneViewHidden.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "../../Decals/DecalProjection.h"
#include "Engine/Rendering/Pipeline/ViewExposureHistory.h"
#include "Engine/Rendering/RenderOrigin.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/TextureService.h"
#include "Logger/Logger.h"
#include "Engine/Rendering/Pipeline/PipelineResourceNames.h"
#include "Rendering/Passes/MsaaColorResolvePass.h"
#include "Rendering/Core/Pipeline/PipelineDescTranslator.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/Materials/Shader/ShaderLayoutShape.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"

#include <algorithm>
#include <cmath>
#include <tuple>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{
using namespace ::GameEngine::Rendering;
using namespace RenderGraph;

namespace
{
struct Projection
{
    Mathematics::Matrix4x4 ClipToLocal;
    Mathematics::Matrix4x4 LocalToWorld;
    ColorLinear Tint;
    glm::vec4 UvTransform;
    float32 EdgeFeather;
    float32 AngleEnabled;
    float32 StartCos;
    float32 EndCos;
    glm::vec4 MaskOptions;
};
static_assert(sizeof(Projection) == 192);

struct Draw
{
    BufferHandle Params;
    uint64 Offset;
    bool Repeat;
    TextureHandle Texture;
    int32 Order;
    uint64 Entity;
    Mathematics::Rect Bounds;
};

std::vector<Draw> CollectDraws(ViewDeclare& view, ECS::World& world, const CameraData& camera,
                               const Mathematics::Rect& viewport)
{
    std::vector<Draw> draws;
    auto& textures = view.Services.Textures();
    const auto eye = CameraEye(camera);
    world.Query<ECS::Read<Components::DecalProjector>, ECS::Read<Components::WorldTransform>>()
        .Each([&](ECS::EntityHandle entity, const Components::DecalProjector& component,
                  const Components::WorldTransform& transform)
        {
            float32 opacity = Math::Clamp01(component.Opacity) * component.Tint.a;
            if (component.DrawDistance > 0.0f)
                opacity *= DecalDistanceFade((transform.Position - eye).Length(), component.DrawDistance,
                                             component.DistanceFadeStart);
            if (!(opacity > 0.0f))
                return;
            if (view.View.DropsEditorHidden() && (world.HasComponent<Components::SceneViewHidden>(entity) ||
                                                  world.HasComponent<Components::SceneViewHiddenInHierarchy>(entity)))
                return;
            const auto* layer = world.GetComponent<Components::RenderLayer>(entity);
            if (layer && !(layer->mask & view.View.ActiveRenderLayerMask().Bits))
                return;
            const auto model = transform.ToMatrix4x4(ViewRelativePoint(camera, transform.Position));
            const auto clip = camera.viewProjRel * model;
            Draw draw{};
            Projection params{};
            if (!BuildDecalProjection(clip, viewport, params.ClipToLocal, draw.Bounds))
                return;
            draw.Texture = component.Texture.IsNull() ? textures.GetDefaultWhiteTexture()
                                                      : textures.GetOrRequestTexture(component.Texture.ToGuid());
            if (!draw.Texture.IsValid())
                return;
            params.LocalToWorld = model;
            params.Tint = component.Tint;
            const float32 intensity = std::max(component.Intensity, 0.0f);
            params.Tint.r *= intensity;
            params.Tint.g *= intensity;
            params.Tint.b *= intensity;
            params.Tint.a = opacity;
            params.MaskOptions = {component.AlphaMaskOnly ? 1.0f : 0.0f, 0, 0, 0};
            params.UvTransform = {component.Tiling.x, component.Tiling.y, component.Offset.x, component.Offset.y};
            params.EdgeFeather = Math::Clamp01(component.EdgeFeather);
            params.AngleEnabled = component.AngleFade ? 1.0f : 0.0f;
            if (component.AngleFade)
            {
                const float32 end = glm::clamp(component.EndAngle, 0.0f, 90.0f);
                params.StartCos = std::cos(glm::radians(glm::clamp(component.StartAngle, 0.0f, end)));
                params.EndCos = std::max(0.0f, std::cos(glm::radians(end)));
            }
            const auto upload = view.Frame.AllocUpload<Projection>();
            if (!upload.Valid())
                return;
            *upload.Ptr = params;
            draw.Params = upload.Buffer;
            draw.Offset = upload.Offset;
            draw.Repeat = component.Tiling != Mathematics::Vector2(1, 1) || component.Offset != Mathematics::Vector2(0, 0);
            draw.Order = component.SortOrder;
            draw.Entity = entity.Bits();
            draws.push_back(draw);
        });
    std::sort(draws.begin(), draws.end(), [](const Draw& a, const Draw& b)
    {
        return std::tie(a.Order, a.Entity) < std::tie(b.Order, b.Entity);
    });
    return draws;
}
}

bool DecalProjectorNode::PreparePipeline(IDevice& device, Program& program, bool multisampled)
{
    if (program.Pipeline.IsValid())
        return true;
    ShaderPackage pkg{};
    std::string error;
    const char* path = multisampled ? "Shaders/decal_projector_ms.shaderpkg" : "Shaders/decal_projector.shaderpkg";
    if (!LoadShaderPkg(path, device.PreferredShaderSource(), pkg, &error))
    {
        Logger::Log::Warning("Decal projector shader: {}", error);
        return false;
    }
    program.Layout.bindings = {{0, DescriptorType::CombinedImageSampler, 1, kShaderStageFragment},
                         {1, DescriptorType::CombinedImageSampler, 1, kShaderStageFragment},
                         {2, DescriptorType::StorageBuffer, 1, kShaderStageFragment},
                         {3, DescriptorType::UniformBuffer, 1, kShaderStageFragment}};
    ApplyMetaImageShapeToLayout(pkg.meta, program.Layout);
    PipelineDesc pipeline{};
    pipeline.type = PipelineType::Graphics;
    pipeline.vertexShader = pkg.stageBytes["vs"];
    pipeline.pixelShader = pkg.stageBytes["fs"];
    pipeline.EnableDepthTest(false);
    pipeline.SetCullingMode(CullModeFlagBits::None);
    pipeline.EnableBlending(true, BlendFactor::SrcAlpha, BlendFactor::OneMinusSrcAlpha);
    pipeline.colorBlendState.attachments[0].srcAlphaBlendFactor = BlendFactor::Zero;
    pipeline.colorBlendState.attachments[0].dstAlphaBlendFactor = BlendFactor::One;
    pipeline.AddDynamicState(DynamicState::Viewport);
    pipeline.AddDynamicState(DynamicState::Scissor);
    pipeline.descriptorSetLayouts.push_back(program.Layout);
    pipeline.debugName = "DecalProjector";
    program.Pipeline = PipelineDescTranslator::InternGraphics(device, pipeline);
    return program.Pipeline.IsValid();
}

void DecalProjectorNode::DeclareForView(ViewDeclare& view)
{
    const auto color = view.ViewColor;
    auto depth = view.ViewDepth;
    if (!color.IsValid() || !depth.IsValid() || view.View.worldPaused || !view.View.ActiveRenderLayerMask().Bits)
        return;
    const bool multisampled = view.Frame.Graph().ResourceDesc(depth.Id).SampleCount > 1;
    auto& program = multisampled ? m_Multisample : m_SingleSample;
    auto* world = ECS::World::FindLiveWorld(view.View.worldId);
    if (!world || !world->Query<ECS::Read<Components::DecalProjector>>().Count())
        return;
    auto camera = view.Services.Views().ResolveJitteredCameraData(view.View.id, view.Frame.FrameIndex(),
                                                                  view.RenderWidth, view.RenderHeight);
    const auto& letterbox = view.Services.Views().GetViewLetterbox(view.View.id);
    const Mathematics::Rect viewport = letterbox.active
        ? Mathematics::Rect{float(letterbox.x), float(letterbox.y), float(letterbox.width), float(letterbox.height)}
        : Mathematics::Rect{0, 0, float(view.RenderWidth), float(view.RenderHeight)};
    auto draws = CollectDraws(view, *world, camera, viewport);
    if (draws.empty() || !PreparePipeline(*view.Services.GetDevice(), program, multisampled))
        return;
    const auto exposure = ResolveViewExposureHistory(view);
    if (!exposure.IsValid())
        return;
    const auto point = view.Services.Textures().GetSampler(SamplerPreset::PointClamp);
    const auto linear = view.Services.Textures().GetSampler(SamplerPreset::LinearClampAnisotropic);
    const auto repeat = view.Services.Textures().GetSampler(SamplerPreset::LinearRepeat);
    const auto& desc = view.Frame.Graph().ResourceDesc(color.Id);
    const auto resolve = view.ViewResolve;
    const bool resolveColor = desc.SampleCount > 1 && resolve.IsValid() &&
                              view.Frame.Graph().ResourceDesc(resolve.Id).Format == desc.Format;
    const auto passHandle = view.Frame.AddPass(view.PassName().c_str(), PassPhase::kWorldRender,
        [&](RGPassBuilder& pass)
        {
            pass.UsePipeline(program.Pipeline);
            RGAttachmentOps ops{};
            ops.Load = RGLoadOp::Load;
            ops.Store = RGStoreOp::Store;
            pass.AttachColor(0, color, ops);
            pass.Read(depth, RGTextureRead::Sampled);
            pass.Read(exposure.Graph, RGBufferRead::Storage);
        },
        [pipeline = program.Pipeline, layout = program.Layout, depth, exposure, point, linear, repeat,
         viewport, draws = std::move(draws)](RGContext& ctx)
        {
            const auto variant = ctx.GetOrCreatePipelineVariant(pipeline);
            if (!variant.IsValid())
                return;
            auto& cmd = *ctx.Cmd;
            auto& device = *ctx.GetDevice();
            cmd.SetPipeline(variant);
            cmd.SetViewport(viewport.X, viewport.Y, viewport.Width, viewport.Height);
            for (const Draw& draw : draws)
            {
                const DescriptorWrite bindings[] = {
                    {.Binding = 0, .Type = DescriptorType::CombinedImageSampler,
                     .Texture = ctx.GetTexture(depth), .Sampler = point},
                    {.Binding = 1, .Type = DescriptorType::CombinedImageSampler,
                     .Texture = draw.Texture, .Sampler = draw.Repeat ? repeat : linear},
                    {.Binding = 2, .Type = DescriptorType::StorageBuffer,
                     .Buffer = exposure.Buffer, .Offset = exposure.Offset, .Range = exposure.Size},
                    {.Binding = 3, .Type = DescriptorType::UniformBuffer,
                     .Buffer = draw.Params, .Offset = draw.Offset, .Range = sizeof(Projection)}};
                const auto set = device.GetOrCreateDescriptorSet(layout, bindings, "DecalProjector.Set0");
                if (!set.IsValid())
                    continue;
                cmd.BindDescriptorSet(0, set, variant);
                cmd.SetScissor(static_cast<uint32>(draw.Bounds.X), static_cast<uint32>(draw.Bounds.Y),
                               static_cast<uint32>(draw.Bounds.Width), static_cast<uint32>(draw.Bounds.Height));
                cmd.Draw(3, 1);
            }
        });
    if (resolveColor && passHandle.IsValid())
    {
        const auto buffers = MsaaResolveViewBuffersFor(view.ResolveBuffer(Names::Res::ViewParams), exposure,
                                                       view.Services.GetDefaultPlaceholderBuffer());
        Passes::AddMsaaColorResolvePassRG(view.Frame, color, resolve, view.ViewBloomSampleDelta, buffers,
                                          view.PassName("DecalColorResolve").c_str());
    }
}

void DecalProjectorNode::RequestPipelinesAhead(const ViewPipelinesAhead& ahead)
{
    IDevice* device = ahead.Services.GetDevice();
    if (!device || ahead.View.worldPaused || ahead.View.ActiveRenderLayerMask().Bits == 0)
        return;
    auto* world = ECS::World::FindLiveWorld(ahead.View.worldId);
    if (!world || !world->Query<ECS::Read<Components::DecalProjector>>().Count())
        return;
    const bool multisampled = ahead.DepthSampleCount() > 1u;
    Program& program = multisampled ? m_Multisample : m_SingleSample;
    if (!PreparePipeline(*device, program, multisampled))
        return;
    if (const std::optional<PipelineFormatKey> key = ahead.SingleColorTargetKey(Names::View::Color))
        device->RequestGraphicsPipeline(program.Pipeline, *key);
}
}
