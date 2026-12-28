#include "Engine/Rendering/Pipeline/Nodes/DecalProjectorNode.h"
#include "Mathematics/Interpolation.h"

#include "Assets/AssetManager.h"
#include "Assets/ModelAsset.h"
#include "Components/Animation/SkeletonRef.h"
#include "Components/Rendering/DecalProjector.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Rendering/MorphTargetWeights.h"
#include "Components/Rendering/RenderLayer.h"
#include "Components/Rendering/SkinnedMeshRenderer.h"
#include "Components/SceneViewHidden.h"
#include "Components/Transform.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "../../Decals/DecalProjection.h"
#include "ECSModules/Rendering/SkeletonStore.h"
#include "Engine/Rendering/MeshGPURegistry.h"
#include "Engine/Rendering/Pipeline/ViewExposureHistory.h"
#include "Engine/Rendering/RenderOrigin.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/TextureService.h"
#include "Logger/Logger.h"
#include "Engine/Rendering/Pipeline/PipelineResourceNames.h"
#include "Rendering/Passes/MsaaColorResolvePass.h"
#include "Rendering/Core/Pipeline/PipelineDescTranslator.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/Core/ReverseZ.h"
#include "Rendering/Geometry/VertexLayoutBuilder.h"
#include "Rendering/Materials/Shader/ShaderLayoutShape.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"

#include <algorithm>
#include <cmath>
#include <memory>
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
    bool ModulateSurface;
    TextureHandle Texture;
    int32 Order;
    uint64 Entity;
    Mathematics::Rect Bounds;
};

std::vector<Draw> CollectDraws(ViewDeclare& view, ECS::World& world, const CameraData& camera,
                               const Mathematics::Rect& viewport, bool maskEnabled)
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
            params.MaskOptions = {component.AlphaMaskOnly ? 1.0f : 0.0f, maskEnabled ? 1.0f : 0.0f, component.ModulateSurface ? 1.0f : 0.0f, 0};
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
            draw.ModulateSurface = component.ModulateSurface;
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

struct MeshDecalProjection
{
    Mathematics::Matrix4x4 ViewProjection;
    Mathematics::Matrix4x4 Model;
    ColorLinear Tint;
    glm::vec4 UvTransform;
    glm::vec4 EdgeFeatherAngle;
    glm::vec4 MaskOptions;
    glm::uvec4 Palette;
    glm::vec4 DecalAxis;
};
static_assert(sizeof(MeshDecalProjection) == 224);

struct MeshDecalReceiver
{
    ECS::EntityHandle Entity{};
    Components::WorldTransform Transform{};
    Mathematics::Matrix4x4 Model;
    std::shared_ptr<const Mesh> RetainedSource;
    const Mesh* Source = nullptr;
    uint64 SourceRevision = 0;
    bool Skinned = false;
    float MorphWeights[Components::MorphTargetWeights::kMaxWeights] = {};
    uint32 MorphWeightCount = 0;
    uint32 MorphVersion = 0;
    uint32 PaletteOffset = 0;
};

struct MeshDecalDraw
{
    MeshGPUEntryBindings Bindings{};
    BufferHandle Params{};
    uint64 ParamsOffset = 0;
    uint32 PaletteOffset = 0;
    bool Skinned = false;
    TextureHandle Texture{};
    bool Repeat = false;
    bool ModulateSurface = false;
    int32 Order = 0;
    uint64 DecalEntity = 0;
    uint64 TargetEntity = 0;
    uint32 IndexCount = 0;
    uint32 FirstIndex = 0;
    uint32 VertexOffset = 0;
    uint32 IndexType = 0;
    Mathematics::Rect Bounds{};
};

bool AnyNonZeroMorphWeight(const Components::MorphTargetWeights& morph, uint32 count)
{
    const uint32 clamped = std::min(count, Components::MorphTargetWeights::kMaxWeights);
    for (uint32 index = 0; index < clamped; ++index)
    {
        if (std::abs(morph.weights[index]) > 1.0e-6f)
            return true;
    }
    return false;
}

std::shared_ptr<const Mesh> RetainedMeshSource(const MeshGPURegistry& registry, const MeshGPUKey& key)
{
    MeshGPURegistry::TableScope scope(registry);
    const MeshGPUHandle handle = registry.FindHandle(key);
    const MeshGPUEntry* entry = handle.IsValid() ? registry.Find(handle) : nullptr;
    return entry ? entry->cpuMesh : nullptr;
}

std::vector<MeshDecalReceiver> CollectMeshDecalReceivers(ViewDeclare& view, ECS::World& world,
                                                          const CameraData& camera)
{
    std::vector<MeshDecalReceiver> receivers;
    const auto& registry = view.Services.GetMeshGPURegistry();
    world.Query<ECS::Read<Components::MeshRenderer>, ECS::Read<Components::WorldTransform>,
                ECS::Optional<Components::SkinnedMeshRenderer>,
                ECS::Optional<Components::SkeletonRef>,
                ECS::Optional<Components::MorphTargetWeights>>()
        .Each([&](ECS::EntityHandle entity, const Components::MeshRenderer& renderer,
                  const Components::WorldTransform& transform, const Components::SkinnedMeshRenderer* skinnedRenderer,
                  const Components::SkeletonRef* skeleton, const Components::MorphTargetWeights* morph)
        {
            if (!renderer.RenderLayers.Intersects(view.View.ActiveRenderLayerMask()))
                return;
            if (view.View.DropsEditorHidden() &&
                (world.HasComponent<Components::SceneViewHidden>(entity) ||
                 world.HasComponent<Components::SceneViewHiddenInHierarchy>(entity)))
                return;
            if (renderer.modelAssetGuid.IsNull())
                return;
            const GUID modelGuid = renderer.modelAssetGuid.ToGuid();
            std::shared_ptr<const Mesh> retained = RetainedMeshSource(registry, {modelGuid, renderer.meshId});
            const Mesh* source = retained.get();
            if (!source)
            {
                auto asset = EngineCore::GetInstance().GetAssetManager().GetAsset(modelGuid);
                auto* model = asset ? dynamic_cast<ModelAsset*>(asset.get()) : nullptr;
                if (!model || !model->IsLoaded() || renderer.meshId >= model->GetMeshCount())
                    return;
                source = &model->GetMesh(renderer.meshId);
            }

            const bool skinned = skinnedRenderer != nullptr;
            const bool morphDeforms = morph != nullptr && source->HasMorphTargets() &&
                                      AnyNonZeroMorphWeight(*morph, morph->weightCount);
            if (!skinned && !morphDeforms)
                return;

            MeshDecalReceiver receiver{};
            receiver.Entity = entity;
            receiver.Transform = transform;
            receiver.Model = transform.ToMatrix4x4(ViewRelativePoint(camera, transform.Position));
            receiver.RetainedSource = std::move(retained);
            receiver.Source = source;
            receiver.Skinned = skinned;
            uint64 sourceRevision = 0;
            if (renderer.meshGpuHandleId != 0u)
            {
                if (const MeshGPUEntry* entry = registry.Find(MeshGPUHandle(renderer.meshGpuHandleId)))
                    sourceRevision = entry->contentHash;
            }
            if (sourceRevision == 0u)
                sourceRevision = static_cast<uint64>(reinterpret_cast<uintptr_t>(source));
            receiver.SourceRevision = sourceRevision;
            if (morph)
            {
                receiver.MorphWeightCount = std::min(morph->weightCount, Components::MorphTargetWeights::kMaxWeights);
                receiver.MorphVersion = morph->version;
                std::copy_n(morph->weights, receiver.MorphWeightCount, receiver.MorphWeights);
            }
            if (skinned && skeleton)
            {
                if (const auto* runtime = SkeletonStore::Instance().GetRuntime(skeleton->runtimeId))
                    receiver.PaletteOffset = runtime->AtlasPaletteOffsetBones;
            }
            receivers.push_back(std::move(receiver));
        });
    return receivers;
}

std::vector<MeshDecalDraw> CollectMeshDecalDraws(ViewDeclare& view, ECS::World& world, const CameraData& camera,
                                                 const Mathematics::Rect& viewport, MeshDecalRuntime& runtime)
{
    std::vector<MeshDecalDraw> draws;
    auto& registry = view.Services.GetMeshGPURegistry();
    auto& textures = view.Services.Textures();
    const auto eye = CameraEye(camera);
    const std::vector<MeshDecalReceiver> receivers = CollectMeshDecalReceivers(view, world, camera);
    if (receivers.empty())
        return draws;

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
            const TextureHandle texture = component.Texture.IsNull()
                ? textures.GetDefaultWhiteTexture()
                : textures.GetOrRequestTexture(component.Texture.ToGuid());
            if (!texture.IsValid())
                return;
            const auto projectorModel = transform.ToMatrix4x4(ViewRelativePoint(camera, transform.Position));
            const auto clip = camera.viewProjRel * projectorModel;
            Mathematics::Matrix4x4 clipToLocal{};
            Mathematics::Rect bounds{};
            if (!BuildDecalProjection(clip, viewport, clipToLocal, bounds))
                return;
            // Clip in projector-anchored coordinates so every view of the frame shares one
            // camera-independent signature and keeps double-precision relative placement.
            const auto projectorLocalOrigin = transform.ToMatrix4x4(Mathematics::Vector3(0.0f, 0.0f, 0.0f));
            const auto projectorWorldToLocal = Mathematics::Matrix4x4(glm::inverse(projectorLocalOrigin.GetGLM()));
            glm::vec3 axis = glm::vec3(projectorModel.GetGLM()[1]);
            axis = glm::length(axis) > 1.0e-8f ? glm::normalize(axis) : glm::vec3(0.0f, 1.0f, 0.0f);

            for (const MeshDecalReceiver& receiver : receivers)
            {
                const auto receiverRelativeModel =
                    receiver.Transform.ToMatrix4x4(receiver.Transform.Position - transform.Position);
                const MeshDecalGeometry geometry = runtime.Acquire(
                    registry, view.View.worldId, entity.Bits(), receiver.Entity.Bits(), projectorWorldToLocal,
                    receiverRelativeModel, *receiver.Source, receiver.SourceRevision, receiver.MorphWeights,
                    receiver.MorphWeightCount, receiver.MorphVersion, receiver.Skinned);
                if (!geometry.IsValid())
                    continue;
                const MeshGPUEntry* entry = registry.Find(geometry.Handle);
                MeshDecalDraw draw{};
                if (!entry || !registry.TryGetDrawableBindings(*entry, draw.Bindings))
                    continue;

                MeshDecalProjection params{};
                params.ViewProjection = camera.viewProjRel;
                params.Model = receiver.Model;
                params.Tint = component.Tint;
                const float32 intensity = std::max(component.Intensity, 0.0f);
                params.Tint.r *= intensity;
                params.Tint.g *= intensity;
                params.Tint.b *= intensity;
                params.Tint.a = opacity;
                params.UvTransform = {component.Tiling.x, component.Tiling.y, component.Offset.x, component.Offset.y};
                params.EdgeFeatherAngle = {Math::Clamp01(component.EdgeFeather), component.AngleFade ? 1.0f : 0.0f,
                                           0.0f, 0.0f};
                if (component.AngleFade)
                {
                    const float32 end = glm::clamp(component.EndAngle, 0.0f, 90.0f);
                    params.EdgeFeatherAngle.z =
                        std::cos(glm::radians(glm::clamp(component.StartAngle, 0.0f, end)));
                    params.EdgeFeatherAngle.w = std::max(0.0f, std::cos(glm::radians(end)));
                }
                params.MaskOptions = {component.AlphaMaskOnly ? 1.0f : 0.0f, 0.0f, component.ModulateSurface ? 1.0f : 0.0f, 0.0f};
                const uint32 paletteOffset = geometry.Skinned ? receiver.PaletteOffset : 0u;
                params.Palette = glm::uvec4(paletteOffset, 0u, 0u, 0u);
                params.DecalAxis = glm::vec4(axis.x, axis.y, axis.z, 0.0f);
                const auto upload = view.Frame.AllocUpload<MeshDecalProjection>();
                if (!upload.Valid())
                    continue;
                *upload.Ptr = params;
                draw.Params = upload.Buffer;
                draw.ParamsOffset = upload.Offset;
                draw.PaletteOffset = paletteOffset;
                draw.Skinned = geometry.Skinned;
                draw.Texture = texture;
                draw.ModulateSurface = component.ModulateSurface;
                draw.Repeat = component.Tiling != Mathematics::Vector2(1, 1) ||
                              component.Offset != Mathematics::Vector2(0, 0);
                draw.Order = component.SortOrder;
                draw.DecalEntity = entity.Bits();
                draw.TargetEntity = receiver.Entity.Bits();
                draw.IndexCount = entry->indexCount;
                draw.FirstIndex = entry->firstIndex;
                draw.VertexOffset = entry->vertexOffset;
                draw.IndexType = entry->indexType;
                draw.Bounds = bounds;
                draws.push_back(draw);
            }
        });
    std::sort(draws.begin(), draws.end(), [](const MeshDecalDraw& a, const MeshDecalDraw& b)
    {
        return std::tie(a.Order, a.DecalEntity, a.TargetEntity) <
               std::tie(b.Order, b.DecalEntity, b.TargetEntity);
    });
    return draws;
}
}

// A surface decal supplies a dimensionless color filter. Destination-color blending carries the
// receiver's existing HDR lighting and shadows through it, in the same exposure as the receiver.
static GraphicsPipelineId SurfaceDecalPipeline(IDevice& device, PipelineDesc pipeline)
{
    auto& blend = pipeline.colorBlendState.attachments[0];
    blend.srcColorBlendFactor = BlendFactor::DstColor;
    blend.dstColorBlendFactor = BlendFactor::Zero;
    return PipelineDescTranslator::InternGraphics(device, pipeline);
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
                         {3, DescriptorType::UniformBuffer, 1, kShaderStageFragment},
                         {4, DescriptorType::CombinedImageSampler, 1, kShaderStageFragment}};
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
    program.SurfacePipeline = SurfaceDecalPipeline(device, pipeline);
    return program.Pipeline.IsValid();
}

bool DecalProjectorNode::PrepareMeshDecalPipeline(IDevice& device, Program& program, const char* package,
                                                   bool skinned, bool mask)
{
    if (program.Pipeline.IsValid())
        return true;
    ShaderPackage pkg{};
    std::string error;
    if (!LoadShaderPkg(package, device.PreferredShaderSource(), pkg, &error))
    {
        Logger::Log::Warning("Mesh decal shader '{}': {}", package, error);
        return false;
    }
    if (mask)
    {
        program.Layout.bindings = {{1u, DescriptorType::UniformBuffer, 1u, kShaderStageVertex}};
        if (skinned)
            program.Layout.bindings.push_back({3u, DescriptorType::StorageBuffer, 1u, kShaderStageVertex});
    }
    else
    {
        program.Layout.bindings = {
            {0u, DescriptorType::CombinedImageSampler, 1u, kShaderStageFragment},
            {1u, DescriptorType::UniformBuffer, 1u, kShaderStageVertex | kShaderStageFragment},
            {2u, DescriptorType::StorageBuffer, 1u, kShaderStageFragment},
        };
        if (skinned)
            program.Layout.bindings.push_back({3u, DescriptorType::StorageBuffer, 1u, kShaderStageVertex});
    }
    ApplyMetaImageShapeToLayout(pkg.meta, program.Layout);

    PipelineDesc pipeline{};
    pipeline.type = PipelineType::Graphics;
    pipeline.vertexShader = pkg.stageBytes["vs"];
    pipeline.pixelShader = pkg.stageBytes["fs"];
    pipeline.topology = PrimitiveTopology::TriangleList;
    pipeline.AddDynamicState(DynamicState::Viewport);
    pipeline.AddDynamicState(DynamicState::Scissor);
    pipeline.colorAttachmentFormats.push_back(0u);
    pipeline.depthAttachmentFormat = 0u;
    pipeline.rasterizationSamples = 0u;
    pipeline.EnableDepthTest(true, ReverseZ::kNearerOrEqual);
    pipeline.depthStencilState.depthWriteEnable = false;
    pipeline.SetCullingMode(CullModeFlagBits::None);
    if (mask)
    {
        pipeline.EnableBlending(false);
    }
    else
    {
        pipeline.EnableBlending(true, BlendFactor::SrcAlpha, BlendFactor::OneMinusSrcAlpha);
        pipeline.colorBlendState.attachments[0].srcAlphaBlendFactor = BlendFactor::Zero;
        pipeline.colorBlendState.attachments[0].dstAlphaBlendFactor = BlendFactor::One;
    }

    pipeline.vertexBindings.push_back({VertexBinding::Core, 32u, 0u});
    pipeline.vertexAttributes.push_back(
        {VertexLocation::Position, VertexBinding::Core, Format::R32G32B32_FLOAT, 0u});
    pipeline.vertexAttributes.push_back(
        {VertexLocation::Normal, VertexBinding::Core, Format::R32G32B32_FLOAT, 12u});
    pipeline.vertexAttributes.push_back(
        {VertexLocation::UV0, VertexBinding::Core, Format::R32G32_FLOAT, 24u});
    if (skinned)
    {
        pipeline.vertexBindings.push_back({VertexBinding::Joints, 8u, 0u});
        pipeline.vertexAttributes.push_back(
            {VertexLocation::Joints, VertexBinding::Joints, Format::R16G16B16A16_UINT, 0u});
        pipeline.vertexBindings.push_back({VertexBinding::Weights, 16u, 0u});
        pipeline.vertexAttributes.push_back(
            {VertexLocation::Weights, VertexBinding::Weights, Format::R32G32B32A32_FLOAT, 0u});
        pipeline.vertexBindings.push_back({VertexBinding::Joints1, 8u, 0u});
        pipeline.vertexAttributes.push_back(
            {VertexLocation::Joints1, VertexBinding::Joints1, Format::R16G16B16A16_UINT, 0u});
        pipeline.vertexBindings.push_back({VertexBinding::Weights1, 16u, 0u});
        pipeline.vertexAttributes.push_back(
            {VertexLocation::Weights1, VertexBinding::Weights1, Format::R32G32B32A32_FLOAT, 0u});
    }
    pipeline.descriptorSetLayouts.push_back(program.Layout);
    pipeline.debugName = mask ? (skinned ? "MeshDecalMaskSkinned" : "MeshDecalMask")
                              : (skinned ? "MeshDecalSkinned" : "MeshDecalStatic");
    program.Pipeline = PipelineDescTranslator::InternGraphics(device, pipeline);
    if (!mask)
        program.SurfacePipeline = SurfaceDecalPipeline(device, pipeline);
    return program.Pipeline.IsValid();
}

bool DecalProjectorNode::PrepareMeshDecalPipelines(IDevice& device)
{
    if (m_MeshDecalPipelinesReady)
        return true;
    const bool colorStatic =
        PrepareMeshDecalPipeline(device, m_MeshDecalColorStatic, "Shaders/mesh_decal.shaderpkg", false, false);
    const bool colorSkinned =
        PrepareMeshDecalPipeline(device, m_MeshDecalColorSkinned, "Shaders/mesh_decal_skinned.shaderpkg", true, false);
    const bool maskStatic =
        PrepareMeshDecalPipeline(device, m_MeshDecalMaskStatic, "Shaders/mesh_decal_mask.shaderpkg", false, true);
    const bool maskSkinned = PrepareMeshDecalPipeline(device, m_MeshDecalMaskSkinned,
                                                      "Shaders/mesh_decal_mask_skinned.shaderpkg", true, true);
    m_MeshDecalPipelinesReady = colorStatic && colorSkinned && maskStatic && maskSkinned;
    return m_MeshDecalPipelinesReady;
}

void DecalProjectorNode::Declare(RenderPipelineInstance&, const PipelineDeclareContext& ctx)
{
    m_MeshDecalRuntime.EndFrame(ctx.Services.GetMeshGPURegistry());
}

void DecalProjectorNode::DeclareForView(ViewDeclare& view)
{
    const auto color = view.ViewColor;
    auto depth = view.ViewDepth;
    if (!color.IsValid() || !depth.IsValid() || view.View.worldPaused || !view.View.ActiveRenderLayerMask().Bits)
        return;
    const auto depthSamples = view.Frame.Graph().ResourceDesc(depth.Id).SampleCount;
    const bool multisampled = depthSamples > 1;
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
    IDevice& device = *view.Services.GetDevice();
    std::vector<MeshDecalDraw> meshDraws;
    if (PrepareMeshDecalPipelines(device))
        meshDraws = CollectMeshDecalDraws(view, *world, camera, viewport, m_MeshDecalRuntime);
    const bool maskEnabled = !meshDraws.empty();
    auto draws = CollectDraws(view, *world, camera, viewport, maskEnabled);
    if (draws.empty() || !PreparePipeline(device, program, multisampled))
        return;
    const auto exposure = ResolveViewExposureHistory(view);
    if (!exposure.IsValid())
        return;
    const bool surfaceDraws = std::any_of(draws.begin(), draws.end(), [](const Draw& draw) { return draw.ModulateSurface; });
    if (view.View.purpose == ViewPurpose::EditorScene && device.BuildsPipelineRequestsOffCallingThread())
    {
        // The projector samples depth. Its only attachment is the view color, even with a mesh mask.
        const auto& target = view.Frame.Graph().ResourceDesc(color.Id);
        const RGAttachmentKeyInput input{0u, false, static_cast<TextureFormat>(target.Format), target.SampleCount};
        const auto key = DeriveFormatKey(&input, 1u, device.GetSwapchainTextureFormat());
        const auto base = device.RequestGraphicsPipeline(program.Pipeline, key);
        const auto surface = surfaceDraws ? device.RequestGraphicsPipeline(program.SurfacePipeline, key)
                                          : PipelineBuildState::Warm;
        if (base == PipelineBuildState::Pending || surface == PipelineBuildState::Pending)
            view.Services.Views().RequestViewFrame(view.View.id);
        if (base != PipelineBuildState::Warm || surface != PipelineBuildState::Warm)
            return;
    }
    const auto point = view.Services.Textures().GetSampler(SamplerPreset::PointClamp);
    const auto linear = view.Services.Textures().GetSampler(SamplerPreset::LinearClampAnisotropic);
    const auto repeat = view.Services.Textures().GetSampler(SamplerPreset::LinearRepeat);
    const auto& skinPalette = view.Services.GetSkinPaletteAtlas();
    const BufferHandle paletteBuffer = skinPalette.GetBuffer();
    const bool paletteAvailable = paletteBuffer.IsValid();
    RGBuffer paletteGraph{};
    if (view.Services.FrameRG().For.Frame == &view.Frame)
        paletteGraph = view.Services.FrameRG().SkinPaletteAtlas;

    RGTexture maskTexture{};
    if (maskEnabled)
    {
        TextureDesc maskDesc{};
        maskDesc.width = view.RenderWidth;
        maskDesc.height = view.RenderHeight;
        maskDesc.mipLevels = 1u;
        maskDesc.arrayLayers = 1u;
        maskDesc.sampleCount = depthSamples;
        maskDesc.format = static_cast<uint32>(TextureFormat::R8_UNORM);
        maskDesc.usage = static_cast<uint32>(TextureUsage::RenderTarget | TextureUsage::ShaderResource);
        maskDesc.debugName = "MeshDecalMask";
        maskTexture = view.Frame.CreateTexture(view.PassName("MeshDecalMask").c_str(), maskDesc);

        const auto maskStatic = m_MeshDecalMaskStatic;
        const auto maskSkinned = m_MeshDecalMaskSkinned;
        view.Frame.AddPass(view.PassName("MeshDecalMask").c_str(), PassPhase::kWorldRender,
            [&](RGPassBuilder& pass)
            {
                if (maskStatic.Pipeline.IsValid())
                    pass.UsePipeline(maskStatic.Pipeline);
                if (paletteAvailable && maskSkinned.Pipeline.IsValid())
                    pass.UsePipeline(maskSkinned.Pipeline);
                RGAttachmentOps maskOps{};
                maskOps.Load = RGLoadOp::Clear;
                maskOps.Store = RGStoreOp::Store;
                maskOps.WritesEveryPixel = true;
                pass.AttachColor(0, maskTexture, maskOps);
                RGAttachmentOps depthOps{};
                depthOps.Load = RGLoadOp::Load;
                depthOps.Store = RGStoreOp::Store;
                pass.AttachDepth(depth, depthOps, RGDepthAccess::ReadOnly);
                if (paletteGraph.IsValid())
                    pass.Read(paletteGraph, RGBufferRead::Storage);
            },
            [maskStatic, maskSkinned, paletteAvailable, paletteBuffer, viewport, meshDraws](RGContext& ctx)
            {
                auto& cmd = *ctx.Cmd;
                auto& device = *ctx.GetDevice();
                const PipelineHandle staticVariant = maskStatic.Pipeline.IsValid()
                    ? ctx.GetOrCreatePipelineVariant(maskStatic.Pipeline) : PipelineHandle{};
                const PipelineHandle skinnedVariant = paletteAvailable && maskSkinned.Pipeline.IsValid()
                    ? ctx.GetOrCreatePipelineVariant(maskSkinned.Pipeline) : PipelineHandle{};
                cmd.SetViewport(viewport.X, viewport.Y, viewport.Width, viewport.Height);
                PipelineHandle current{};
                for (const MeshDecalDraw& draw : meshDraws)
                {
                    const bool skinned = draw.Skinned && skinnedVariant.IsValid();
                    const PipelineHandle variant = skinned ? skinnedVariant : staticVariant;
                    if (!variant.IsValid())
                        continue;
                    if (variant != current)
                    {
                        cmd.SetPipeline(variant);
                        current = variant;
                    }
                    if (skinned)
                    {
                        const DescriptorWrite writes[] = {
                            {.Binding = 1, .Type = DescriptorType::UniformBuffer, .Buffer = draw.Params,
                             .Offset = draw.ParamsOffset, .Range = sizeof(MeshDecalProjection)},
                            {.Binding = 3, .Type = DescriptorType::StorageBuffer, .Buffer = paletteBuffer}};
                        const auto set = device.GetOrCreateDescriptorSet(maskSkinned.Layout, {writes, 2},
                                                                         "MeshDecal.MaskSkinned.Set0");
                        if (!set.IsValid())
                            continue;
                        cmd.BindDescriptorSet(0, set, variant);
                        cmd.SetVertexBuffer(draw.Bindings.coreVB, VertexBinding::Core);
                        cmd.SetVertexBuffer(draw.Bindings.jointsVB, VertexBinding::Joints);
                        cmd.SetVertexBuffer(draw.Bindings.weightsVB, VertexBinding::Weights);
                        cmd.SetVertexBuffer(draw.Bindings.joints1VB, VertexBinding::Joints1);
                        cmd.SetVertexBuffer(draw.Bindings.weights1VB, VertexBinding::Weights1);
                    }
                    else
                    {
                        const DescriptorWrite write{.Binding = 1, .Type = DescriptorType::UniformBuffer,
                                                    .Buffer = draw.Params, .Offset = draw.ParamsOffset,
                                                    .Range = sizeof(MeshDecalProjection)};
                        const auto set = device.GetOrCreateDescriptorSet(maskStatic.Layout, {&write, 1},
                                                                         "MeshDecal.MaskStatic.Set0");
                        if (!set.IsValid())
                            continue;
                        cmd.BindDescriptorSet(0, set, variant);
                        cmd.SetVertexBuffer(draw.Bindings.coreVB, VertexBinding::Core);
                    }
                    cmd.SetIndexBuffer(draw.Bindings.indexBuffer, static_cast<IndexType>(draw.IndexType));
                    cmd.SetScissor(static_cast<uint32>(draw.Bounds.X), static_cast<uint32>(draw.Bounds.Y),
                                   static_cast<uint32>(draw.Bounds.Width), static_cast<uint32>(draw.Bounds.Height));
                    cmd.DrawIndexed(draw.IndexCount, 1u, draw.FirstIndex, draw.VertexOffset, 0u);
                }
            });

        const auto colorStatic = m_MeshDecalColorStatic;
        const auto colorSkinned = m_MeshDecalColorSkinned;
        const bool surfaceMesh = std::any_of(meshDraws.begin(), meshDraws.end(),
                                              [](const MeshDecalDraw& draw) { return draw.ModulateSurface; });
        view.Frame.AddPass(view.PassName("MeshDecalColor").c_str(), PassPhase::kWorldRender,
            [&](RGPassBuilder& pass)
            {
                if (colorStatic.Pipeline.IsValid())
                    pass.UsePipeline(colorStatic.Pipeline);
                if (paletteAvailable && colorSkinned.Pipeline.IsValid())
                    pass.UsePipeline(colorSkinned.Pipeline);
                if (surfaceMesh)
                {
                    pass.UsePipeline(colorStatic.SurfacePipeline);
                    if (paletteAvailable)
                        pass.UsePipeline(colorSkinned.SurfacePipeline);
                }
                RGAttachmentOps colorOps{};
                colorOps.Load = RGLoadOp::Load;
                colorOps.Store = RGStoreOp::Store;
                pass.AttachColor(0, color, colorOps);
                RGAttachmentOps depthOps{};
                depthOps.Load = RGLoadOp::Load;
                depthOps.Store = RGStoreOp::Store;
                pass.AttachDepth(depth, depthOps, RGDepthAccess::ReadOnly);
                pass.Read(exposure.Graph, RGBufferRead::Storage);
                if (paletteGraph.IsValid())
                    pass.Read(paletteGraph, RGBufferRead::Storage);
            },
            [colorStatic, colorSkinned, surfaceMesh, paletteAvailable, paletteBuffer, exposure, linear, repeat, viewport,
             meshDraws](RGContext& ctx)
            {
                auto& cmd = *ctx.Cmd;
                auto& device = *ctx.GetDevice();
                const PipelineHandle staticVariant = colorStatic.Pipeline.IsValid()
                    ? ctx.GetOrCreatePipelineVariant(colorStatic.Pipeline) : PipelineHandle{};
                const PipelineHandle skinnedVariant = paletteAvailable && colorSkinned.Pipeline.IsValid()
                    ? ctx.GetOrCreatePipelineVariant(colorSkinned.Pipeline) : PipelineHandle{};
                const auto surfaceStatic = surfaceMesh ? ctx.GetOrCreatePipelineVariant(colorStatic.SurfacePipeline) : PipelineHandle{};
                const auto surfaceSkinned = surfaceMesh && paletteAvailable ? ctx.GetOrCreatePipelineVariant(colorSkinned.SurfacePipeline) : PipelineHandle{};
                cmd.SetViewport(viewport.X, viewport.Y, viewport.Width, viewport.Height);
                PipelineHandle current{};
                for (const MeshDecalDraw& draw : meshDraws)
                {
                    const bool skinned = draw.Skinned && skinnedVariant.IsValid();
                    const PipelineHandle variant = draw.ModulateSurface ? (skinned ? surfaceSkinned : surfaceStatic)
                                                                       : (skinned ? skinnedVariant : staticVariant);
                    if (!variant.IsValid())
                        continue;
                    if (variant != current)
                    {
                        cmd.SetPipeline(variant);
                        current = variant;
                    }
                    const auto sampler = draw.Repeat ? repeat : linear;
                    if (skinned)
                    {
                        const DescriptorWrite writes[] = {
                            {.Binding = 0, .Type = DescriptorType::CombinedImageSampler, .Texture = draw.Texture,
                             .Sampler = sampler},
                            {.Binding = 1, .Type = DescriptorType::UniformBuffer, .Buffer = draw.Params,
                             .Offset = draw.ParamsOffset, .Range = sizeof(MeshDecalProjection)},
                            {.Binding = 2, .Type = DescriptorType::StorageBuffer, .Buffer = exposure.Buffer,
                             .Offset = exposure.Offset, .Range = exposure.Size},
                            {.Binding = 3, .Type = DescriptorType::StorageBuffer, .Buffer = paletteBuffer}};
                        const auto set = device.GetOrCreateDescriptorSet(colorSkinned.Layout, {writes, 4},
                                                                         "MeshDecal.Skinned.Set0");
                        if (!set.IsValid())
                            continue;
                        cmd.BindDescriptorSet(0, set, variant);
                        cmd.SetVertexBuffer(draw.Bindings.coreVB, VertexBinding::Core);
                        cmd.SetVertexBuffer(draw.Bindings.jointsVB, VertexBinding::Joints);
                        cmd.SetVertexBuffer(draw.Bindings.weightsVB, VertexBinding::Weights);
                        cmd.SetVertexBuffer(draw.Bindings.joints1VB, VertexBinding::Joints1);
                        cmd.SetVertexBuffer(draw.Bindings.weights1VB, VertexBinding::Weights1);
                    }
                    else
                    {
                        const DescriptorWrite writes[] = {
                            {.Binding = 0, .Type = DescriptorType::CombinedImageSampler, .Texture = draw.Texture,
                             .Sampler = sampler},
                            {.Binding = 1, .Type = DescriptorType::UniformBuffer, .Buffer = draw.Params,
                             .Offset = draw.ParamsOffset, .Range = sizeof(MeshDecalProjection)},
                            {.Binding = 2, .Type = DescriptorType::StorageBuffer, .Buffer = exposure.Buffer,
                             .Offset = exposure.Offset, .Range = exposure.Size}};
                        const auto set = device.GetOrCreateDescriptorSet(colorStatic.Layout, {writes, 3},
                                                                         "MeshDecal.Static.Set0");
                        if (!set.IsValid())
                            continue;
                        cmd.BindDescriptorSet(0, set, variant);
                        cmd.SetVertexBuffer(draw.Bindings.coreVB, VertexBinding::Core);
                    }
                    cmd.SetIndexBuffer(draw.Bindings.indexBuffer, static_cast<IndexType>(draw.IndexType));
                    cmd.SetScissor(static_cast<uint32>(draw.Bounds.X), static_cast<uint32>(draw.Bounds.Y),
                                   static_cast<uint32>(draw.Bounds.Width), static_cast<uint32>(draw.Bounds.Height));
                    cmd.DrawIndexed(draw.IndexCount, 1u, draw.FirstIndex, draw.VertexOffset, 0u);
                }
            });
    }

    const auto& desc = view.Frame.Graph().ResourceDesc(color.Id);
    const auto resolve = view.ViewResolve;
    const bool resolveColor = desc.SampleCount > 1 && resolve.IsValid() &&
                              view.Frame.Graph().ResourceDesc(resolve.Id).Format == desc.Format;
    const auto passHandle = view.Frame.AddPass(view.PassName().c_str(), PassPhase::kWorldRender,
        [&](RGPassBuilder& pass)
        {
            pass.UsePipeline(program.Pipeline);
            if (surfaceDraws)
                pass.UsePipeline(program.SurfacePipeline);
            RGAttachmentOps ops{};
            ops.Load = RGLoadOp::Load;
            ops.Store = RGStoreOp::Store;
            pass.AttachColor(0, color, ops);
            pass.Read(depth, RGTextureRead::Sampled);
            pass.Read(exposure.Graph, RGBufferRead::Storage);
            if (maskTexture.IsValid())
                pass.Read(maskTexture, RGTextureRead::Sampled);
        },
        [pipeline = program.Pipeline, surface = program.SurfacePipeline, surfaceDraws, layout = program.Layout, depth, exposure, maskTexture, point, linear, repeat,
         viewport, draws = std::move(draws)](RGContext& ctx)
        {
            const auto ordinary = ctx.GetOrCreatePipelineVariant(pipeline);
            const auto modulated = surfaceDraws ? ctx.GetOrCreatePipelineVariant(surface) : PipelineHandle{};
            PipelineHandle current{};
            auto& cmd = *ctx.Cmd;
            auto& device = *ctx.GetDevice();
            cmd.SetViewport(viewport.X, viewport.Y, viewport.Width, viewport.Height);
            for (const Draw& draw : draws)
            {
                const auto variant = draw.ModulateSurface ? modulated : ordinary;
                if (!variant.IsValid())
                    continue;
                if (current != variant)
                {
                    cmd.SetPipeline(variant);
                    current = variant;
                }
                const DescriptorWrite bindings[] = {
                    {.Binding = 0, .Type = DescriptorType::CombinedImageSampler,
                     .Texture = ctx.GetTexture(depth), .Sampler = point},
                    {.Binding = 1, .Type = DescriptorType::CombinedImageSampler,
                     .Texture = draw.Texture, .Sampler = draw.Repeat ? repeat : linear},
                    {.Binding = 2, .Type = DescriptorType::StorageBuffer,
                     .Buffer = exposure.Buffer, .Offset = exposure.Offset, .Range = exposure.Size},
                    {.Binding = 3, .Type = DescriptorType::UniformBuffer,
                     .Buffer = draw.Params, .Offset = draw.Offset, .Range = sizeof(Projection)},
                    {.Binding = 4, .Type = DescriptorType::CombinedImageSampler,
                     // With masking disabled the shader skips the read. Depth has the matching sample count.
                     .Texture = ctx.GetTexture(maskTexture.IsValid() ? maskTexture : depth), .Sampler = point}};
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
    (void)PrepareMeshDecalPipelines(*device);
    if (const std::optional<PipelineFormatKey> key = ahead.SingleColorTargetKey(Names::View::Color))
    {
        device->RequestGraphicsPipeline(program.Pipeline, *key);
        bool hasSurfaceDecals = false;
        world->Query<ECS::Read<Components::DecalProjector>>().Each(
            [&](ECS::EntityHandle, const Components::DecalProjector& projector) { hasSurfaceDecals |= projector.ModulateSurface; });
        if (hasSurfaceDecals)
            device->RequestGraphicsPipeline(program.SurfacePipeline, *key);
    }
}
}
