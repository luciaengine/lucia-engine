// RenderServicesWorldPass.cpp
// Part of the RenderServices implementation — split by concern from the
// former single RenderServices.cpp. All files define members of the same
// RenderServices class; shared file-scope helpers live in RenderServicesDetail.h.
#include "Engine/Rendering/RenderServices.h"
#include "Core/CpuProfiler.h"
#include "DepthPrepassLineage.h"
#include "Engine/Rendering/DepthDrawRecorder.h"
#include "IndexedDepthDraw.h"
#include "StaticMeshletHistory.h"
#include "Engine/Rendering/IRenderFeature.h"

#include "Core/DebugMetrics.h"
#include "Engine/Rendering/ParallaxReliefDepth.h"
#include "Engine/Rendering/PathTracingService.h"
#include "Engine/Rendering/DrawStreamLookupKey.h"
#include "Engine/Rendering/ForwardDrainOrder.h"
#include "Engine/Rendering/Material.h"
#include "Engine/Rendering/MaterialBinder.h"
#include "Engine/Rendering/MaterialCompiler.h"
#include "Engine/Rendering/PropCoverageFloor.h"
#include "Engine/Rendering/RenderOrigin.h"
#include "Engine/Rendering/ShaderGraphMaterial.h"
#include "Engine/Rendering/ViewLodPolicy.h"
#include "Rendering/Core/GPUInstanceWorldKey.h"
#include "Rendering/Core/Pipeline/PipelineCache.h"
#include "Rendering/Geometry/VertexLayoutBuilder.h"
#include "Rendering/Materials/MaterialBuildService.h"
#include "Rendering/Materials/MaterialKeywordDerivation.h"
#include "Rendering/Materials/MaterialParamsLayout.h"
#include "Rendering/Materials/MaterialBuilder.h"
#include "Assets/AssetManager.h"
#include "Assets/BinaryAsset.h"
#include "Assets/MaterialAsset.h"
#include "Assets/ModelAsset.h"
#include "Assets/TextureAsset.h"
#include "Core/Application.h"
#include "Core/Engine.h"
#include "Engine/Rendering/RTShadowMaskService.h"
#include "Engine/Rendering/ScreenSpaceShadows/ScreenSpaceShadowWorldPass.h"
#include "Engine/Rendering/ShadowMapRenderFeature.h"
#include "Engine/Rendering/VirtualMaterial/VirtualMaterialRenderFeature.h"
#include "Engine/Rendering/VirtualMaterial/VirtualMaterialWorldPass.h"
#include "Engine/Rendering/VirtualShadows/VirtualShadowWorldPass.h"
#include "Engine/Rendering/DDGIProbeFeature.h"
#include "Engine/Rendering/ImageBasedLightingFeature.h"
#include "Engine/Rendering/IEnvironmentSource.h"
#include "Engine/Rendering/RuntimeVirtualTexture/RuntimeVirtualTextureFeature.h"
#include "Engine/Rendering/SurfaceBlendFeature.h"
#include "Engine/Rendering/SkyRenderFeature.h"
#include "Engine/Rendering/RetargetRenderFeature.h"
#include "Ocean/WaterRippleFeature.h"
#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/Pipeline/PipelineResourceNames.h"
#include "Engine/Rendering/Pipeline/ViewExposureHistory.h"
#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"
#include "Logger/Logger.h"
#include "Platform/Environment.h"
#include "Rendering/Common/Utils.h"
#include "Rendering/Core/BindlessResourceManager.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/DrawProducerRegistry.h"
#include "Rendering/Core/DeviceFormatting.h"
#include "Rendering/Core/Pipeline/PipelineTypes.h"
#include "Rendering/Camera/CameraDerivation.h"
#include "Rendering/Core/CullingStrategy.h"
#include "Rendering/Core/FrustumCullingStrategy.h"
#include "Rendering/Core/GPUCulling.h"
#include "Rendering/Core/GPUDrawStreamBuilder.h"
#include "Rendering/Core/GPUScene.h"
#include "Rendering/Materials/MaterialHelper.h"
#include "Rendering/Materials/Shader/ShaderReflection.h"
#include "Rendering/Passes/SRGBEncodePass.h"
#include "Rendering/Passes/MsaaColorResolvePass.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"
#include "Rendering/Utils/BufferHelpers.h"
#include "Rendering/Utils/TextureUploadHelpers.h"
#include "Rendering/Utils/CubeLut/CubeLutFileParser.h"
#include "Rendering/Utils/CubeLut/CubeLutGpuUpload.h"
#include "Rendering/Core/NamedPushConstantWriter.h"
#include "Types/StringId.h"
#include "Mathematics/Matrix4x4.h"
#include "Mathematics/MatrixOps.h"
#include "Rendering/Common/Frustum.h"
#include "Rendering/Common/MatrixUtils.h"

#include "Rendering/Core/ThreadingUtils.h"
#include "StickyGeometryBinder.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cassert>
#include <cstring>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include "RenderServicesDetail.h"

namespace GameEngine
{
namespace Engine::Renderer
{
using namespace ::GameEngine::Rendering;

namespace
{
void AttachExtraColors(RenderGraph::RGPassBuilder& builder,
                       const RenderServices::WorldPassTargetsRG& targets)
{
    for (uint32_t index = 0; index < targets.ExtraColorCount; ++index)
    {
        const auto& extra = targets.ExtraColor[index];
        if (!extra.Texture.IsValid())
            continue;
        if (extra.Resolve.IsValid())
            builder.AttachColorResolve(extra.Location, extra.Texture, extra.Resolve, extra.Ops);
        else
            builder.AttachColor(extra.Location, extra.Texture, extra.Ops, extra.Range);
    }
}

void AttachVrsTargets(RenderGraph::RGPassBuilder& builder,
                      const Rendering::IDevice* device,
                      const RenderServices::WorldPassTargetsRG& targets)
{
    if (!device)
        return;
    const auto& caps = device->GetCapabilities();
    if (targets.ShadingRateImage.IsValid() && caps.supportsVariableRateShadingImage)
    {
        builder.AttachShadingRateImage(targets.ShadingRateImage,
                                       targets.ShadingRateTexelWidth > 0u ? targets.ShadingRateTexelWidth : 16u,
                                       targets.ShadingRateTexelHeight > 0u ? targets.ShadingRateTexelHeight : 16u);
    }
    if (targets.RasterizationRateMap != nullptr && caps.supportsRasterizationRateMap)
        builder.SetRasterizationRateMap(targets.RasterizationRateMap);
}

// The reads the forward fog's textures need (forward_fog.glsl): the sky backdrop, bound on every pass
// (BuildPassResourcesRG), and the froxel volume on VolumetricFog-keyword passes.
void DeclareForwardFogReads(RenderGraph::RGPassBuilder& p, const RenderServices::WorldPassTargetsRG& targets,
                            Rendering::MaterialKeyword passKeywords)
{
    if (targets.SkyBackdrop.IsValid())
        p.Read(targets.SkyBackdrop, RenderGraph::RGTextureRead::Sampled);
    if (targets.VolumetricFog.IsValid() && HasKeyword(passKeywords, Rendering::MaterialKeyword::VolumetricFog))
        p.Read(targets.VolumetricFog, RenderGraph::RGTextureRead::Sampled);
    if (targets.VolumetricClouds.IsValid() && HasKeyword(passKeywords, Rendering::MaterialKeyword::VolumetricClouds))
        p.Read(targets.VolumetricClouds, RenderGraph::RGTextureRead::Sampled);
}

// The froxel volume a VolumetricFog-keyword pass samples (ge_volumetricFog): a transient of the frame
// (the integrated grid, or the temporal history the composite reads), so its physical texture exists
// only during preparation.
void BindVolumetricFogVolume(RenderGraph::RGPrepareContext& ctx, RenderGraph::RGTexture volume, SamplerHandle sampler,
                             ResolvedPassResources& res)
{
    if (!volume.IsValid())
        return;
    if (const TextureHandle texture = ctx.GetTexture(volume); texture.IsValid())
        res.Textures.PushBack({HashStringId("ge_volumetricFogTex"), texture, sampler});
}

// Topology for a contributor's colour variant. Mesh-backed contributors carry
// theirs on the registry entry; the procedural ones (terrain, grass, ocean)
// have no mesh and expand an index range into triangles, which is also the
// topology MaterialVariantCook keys their rows with.
Rendering::PrimitiveTopology ContributorTopology(const Rendering::MeshGPUEntry* entry)
{
    return entry ? entry->topology : Rendering::PrimitiveTopology::TriangleList;
}

struct ForwardCommandStorage
{
    std::vector<DrawCommand> Commands;
    std::vector<DrawBindings::BufferEntry> Buffers;
    std::vector<DrawBindings::TextureEntry> Textures;
    std::vector<std::byte> PushConstants;
    std::vector<DrawSubCommand> SubDraws;
};

template <class T>
std::span<const T> CopyForwardSpan(std::vector<T>& storage, std::span<const T> source)
{
    if (source.empty())
        return {};
    const size_t offset = storage.size();
    storage.insert(storage.end(), source.begin(), source.end());
    return {storage.data() + offset, source.size()};
}

std::span<const DrawCommand> CaptureForwardCommands(RenderGraph::RGFrame& frame,
                                                   std::span<const DrawCommand> commands)
{
    if (commands.empty())
        return {};
    auto* storage = frame.AllocatePassData<ForwardCommandStorage>();
    storage->Commands.assign(commands.begin(), commands.end());
    size_t buffers = 0, textures = 0, pushConstants = 0, subDraws = 0;
    for (const auto& command : commands)
    {
        buffers += command.Bindings.Buffers.size() + (command.SurfaceBlendPacked != 0u ? 1u : 0u);
        textures += command.Bindings.Textures.size();
        pushConstants += command.Bindings.PushConstants.size();
        subDraws += command.SubDraws.size();
    }
    // Reserve complete backing arrays before installing any command span.
    storage->Buffers.reserve(buffers);
    storage->Textures.reserve(textures);
    storage->PushConstants.reserve(pushConstants);
    storage->SubDraws.reserve(subDraws);
    for (auto& command : storage->Commands)
    {
        const size_t bufOffset = storage->Buffers.size();
        storage->Buffers.insert(storage->Buffers.end(), command.Bindings.Buffers.begin(),
                                command.Bindings.Buffers.end());
        if (command.SurfaceBlendPacked != 0u)
        {
            struct SurfaceBlendDrawUbo
            {
                uint32_t InstanceCount;
                uint32_t FallbackPacked;
                uint32_t DefaultPreset;
                uint32_t DefaultGroupMask;
            };
            const auto upload = frame.AllocUpload<SurfaceBlendDrawUbo>();
            if (upload.Valid())
            {
                *upload.Ptr = SurfaceBlendDrawUbo{0u, command.SurfaceBlendPacked, 0u, 0u};
                storage->Buffers.push_back(DrawBindings::BufferEntry{
                    HashStringId("SurfaceBlendPass"), upload.Buffer, upload.Offset, sizeof(SurfaceBlendDrawUbo)});
            }
        }
        command.Bindings.Buffers = {storage->Buffers.data() + bufOffset, storage->Buffers.size() - bufOffset};
        command.Bindings.Textures = CopyForwardSpan(storage->Textures, command.Bindings.Textures);
        command.Bindings.PushConstants = CopyForwardSpan(storage->PushConstants, command.Bindings.PushConstants);
        command.SubDraws = CopyForwardSpan(storage->SubDraws, command.SubDraws);
    }
    return storage->Commands;
}

struct OrderedOwnerMeshPush
{
    ComposedPCInstanced Instances{};
    uint64_t Core = 0, Tangent = 0, Color = 0, Index = 0, Work = 0, State = 0;
    uint32_t Index16 = 0;
    uint32_t Padding = 0;
};
static_assert(sizeof(OrderedOwnerMeshPush) == 80);
static_assert(offsetof(OrderedOwnerMeshPush, Index16) == 72);
static_assert(offsetof(OrderedOwnerMeshPush, Padding) == 76);

struct TemporalMeshletPush
{
    StaticMeshletPush Geometry;
    uint64_t Previous = 0, Current = 0, Statistics = 0;
    uint32_t PreviousEpoch = 0, CurrentEpoch = 0;
    uint32_t RecoveryOnly = 0, Padding = 0;
};
static_assert(sizeof(TemporalMeshletPush) == 120);

struct PreparedForwardDraw
{
    const DrawCommand* Source = nullptr;
    PreparedDrawBindings Bindings;
    Rendering::MeshGPUEntryBindings Geometry;
    DrawSubCommand Direct;
    Rendering::VertexAttributeFlags DrawVertexFlags = Rendering::VertexAttributeFlags::None;
    std::optional<uint32_t> ServedVersion;
    uint32_t MaterialIndex = 0;
    bool IndexedDepthEqual = false;
    IndexedOwnerReplay OwnerReplay{};
    PreparedDrawBindings OwnerMeshBindings{};
    OrderedOwnerMeshPush OwnerMeshConstants{};
    PreparedDrawBindings StaticMeshletBindings{};
    StaticMeshletPush StaticMeshletConstants{};
    PreparedDrawBindings LateMeshletBindings{};
    TemporalMeshletPush TemporalConstants{};
};

// The command and its spans belong to the frame's declaration snapshot.
std::optional<PreparedForwardDraw> PrepareForwardDrawCommand(
    const DrawCommand& command, uint32_t pipelineSetCount, RenderServices& services,
    const PassBindingContext& pass, Rendering::FrontFace winding, const RenderGraph::RGPrepareContext& context,
    ColorDepthTest depthTest = ColorDepthTest::Material)
{
    GE_CPU_PROFILE_SCOPE("World.Prepare.ForwardDraw");
    const auto& meshRegistry = services.GetMeshGPURegistry();
    auto& variants = services.Materials().Variants();
    auto& binder = services.Materials().Binder();
    const auto* material = command.Material;
    if (!material && (!command.InternedPipeline.IsValid() || !command.PipelineMeta))
        return std::nullopt;

    const Rendering::MeshGPUEntry* meshEntry = nullptr;
    Rendering::MeshGPUEntryBindings meshBindings{};
    Rendering::VertexAttributeFlags effectiveFlags = command.VertexFlags;
    if (command.Geometry.Mesh.IsValid())
    {
        GE_CPU_PROFILE_SCOPE("World.Prepare.ForwardDraw.MeshBindings");
        meshEntry = meshRegistry.Find(command.Geometry.Mesh);
        if (!meshEntry || meshEntry->indexCount == 0)
            return std::nullopt;
        if (!meshRegistry.TryGetDrawableBindings(*meshEntry, meshBindings))
            return std::nullopt;
        const bool wantsSmoothNormal =
            material && Rendering::HasKeyword(material->GetVariantKey().materialKeywords,
                                              Rendering::MaterialKeyword::ParallaxSilhouette);
        effectiveFlags =
            (command.InternedPipeline.IsValid() && command.VertexFlags != Rendering::VertexAttributeFlags::None)
                ? command.VertexFlags
                : BoundStreamVertexFlags(*meshEntry, meshBindings, material && material->IgnoresVertexColor(),
                                         wantsSmoothNormal);
    }

    Rendering::PipelineHandle pipeline{};
    if (command.InternedPipeline.IsValid())
    {
        auto internedId = command.InternedPipeline;
        if (command.Specialization && !command.Specialization->GetEntries().Empty() &&
            services.GetDevice() && services.GetDevice()->GetCapabilities().prefersForwardShaderSpecialization)
        {
            const auto specialized = services.GetDevice()->GetMutablePipelineCache().SpecializeGraphicsPipeline(
                internedId, *command.Specialization);
            if (specialized.IsValid())
                internedId = specialized;
        }
        if (command.DeferUntilPipelineReady && material &&
            !variants.EnsureConcreteWarm(*material, context.ResolveGraphicsPipelineId(internedId),
                                         context.BuildCurrentFormatKey()))
            return std::nullopt;
        pipeline = context.PreparePipeline(internedId);
    }
    const Rendering::ShaderMeta* variantMeta = command.PipelineMeta;
    std::span<const Rendering::DescriptorSetLayoutId> pipelineSetLayouts;
    const PipelineVariantCache::VariantServeUnit* served = nullptr;
    ColorDepthTest effectiveDepthTest = depthTest;
    if (!pipeline.IsValid() && material)
    {
        GE_CPU_PROFILE_SCOPE("World.Prepare.ForwardDraw.ColorVariant");
        const Rendering::MaterialKeyword contributorKeywords =
            Rendering::ContributorColorKeywords(pass.PassKeywords, command.PassKeywords,
                                                meshEntry != nullptr);
        // Contributor draws use the view's base winding (not parity-split).
        auto variant = variants.PrepareColorVariant(
            *material, effectiveFlags, ContributorTopology(meshEntry),
            contributorKeywords, winding, depthTest, context, command.Specialization);
        if (!variant.Pipeline.IsValid() && depthTest == ColorDepthTest::EqualToPrepass)
        {
            effectiveDepthTest = ColorDepthTest::Material;
            variant = variants.PrepareColorVariant(
                *material, effectiveFlags, ContributorTopology(meshEntry),
                contributorKeywords, winding, ColorDepthTest::Material, context, command.Specialization);
        }
        pipeline = variant.Pipeline;
        served = variant.Unit;
        if (served)
        {
            variantMeta = served->VariantMeta.get();
            pipelineSetLayouts = served->SetLayouts;
        }
    }
    if (!pipeline.IsValid())
        return std::nullopt;

    auto bindings = material
                        ? binder.PrepareMaterialForDraw(pass, *material, pipeline, variantMeta, command.Bindings,
                                                        pipelineSetCount, pipelineSetLayouts)
                        : binder.PreparePipelineForDraw(pass, pipeline, *command.PipelineMeta, command.Bindings,
                                                        pipelineSetCount, pipelineSetLayouts);
    if (!bindings.Pipeline.IsValid())
        return std::nullopt;
    if (served && material && services.GetDevice())
    {
        const Rendering::CullModeFlags cullMode = material->IsDoubleSided()
            ? Rendering::CullModeFlags{Rendering::CullModeFlagBits::None}
            : services.MakeDepthDrawServices().CullMode;
        bindings.RasterState = MakeDynamicRasterState(
            services.GetDevice()->GetCapabilities(), cullMode, winding, ContributorTopology(meshEntry),
            false, 0.0f, 0.0f, false, effectiveDepthTest == ColorDepthTest::EqualToPrepass, true);
    }
    DrawSubCommand direct{command.IndexCount, command.InstanceCount, command.FirstIndex, command.FirstInstance, command.VertexOffset};
    if (meshEntry)
    {
        meshBindings.indexType = meshEntry->indexType;
        if (direct.IndexCount == 0)
        {
            direct.IndexCount = meshEntry->indexCount;
            direct.FirstIndex = meshEntry->firstIndex;
            direct.VertexOffset = static_cast<int32_t>(meshEntry->vertexOffset);
        }
    }
    else
    {
        if (meshRegistry.IsBufferInStorageDomain(command.Geometry.AltGeom.VB, Rendering::MeshGPUStorageDomain::ClusterFine) ||
            meshRegistry.IsBufferInStorageDomain(command.Geometry.AltGeom.IB, Rendering::MeshGPUStorageDomain::ClusterFine))
            return std::nullopt;
        meshBindings.coreVB = command.Geometry.AltGeom.VB;
        meshBindings.indexBuffer = command.Geometry.AltGeom.IB;
        meshBindings.indexType = static_cast<uint32_t>(command.Geometry.AltGeom.IndexType);
        if (meshBindings.coreVB.IsValid())
            effectiveFlags |= Rendering::VertexAttributeFlags::HasPosition;
    }

    PreparedForwardDraw result{&command, bindings, meshBindings, direct, effectiveFlags, {}, 0};
    if (served)
    {
        result.MaterialIndex = material->GetGpuSceneMaterialIndex();
        result.ServedVersion = served->MaterialVersion;
    }
    return result;
}

struct IndexedOwnerMeshShader
{
    std::shared_ptr<const std::vector<uint8_t>> Bytes;
    Rendering::StageMeta Interface;
};

IndexedOwnerMeshShader LoadIndexedOwnerMeshShader(const char* path)
{
    Rendering::ShaderPackage package;
    if (!Rendering::LoadShaderPkg(path, Rendering::ShaderSourceKind::SpirV, package))
        return {};
    auto binary = package.stageBytes.find("ms");
    auto stage = package.meta.Stages.find("ms");
    if (binary == package.stageBytes.end() || binary->second.empty() || stage == package.meta.Stages.end())
        return {};
    return {std::make_shared<const std::vector<uint8_t>>(std::move(binary->second)), std::move(stage->second)};
}

const IndexedOwnerMeshShader& GetIndexedOwnerMeshShader(bool color)
{
    if (color)
    {
        static const auto s_Color = LoadIndexedOwnerMeshShader("Shaders/indexed_depth_replay_mesh_forward_color.shaderpkg");
        return s_Color;
    }
    static const auto s_Plain = LoadIndexedOwnerMeshShader("Shaders/indexed_depth_replay_mesh_forward.shaderpkg");
    return s_Plain;
}

PreparedDrawBindings PrepareForwardMeshBindings(const Material& material, const Rendering::ShaderMeta& sourceMeta,
    Rendering::GraphicsPipelineDesc pipeline, const std::shared_ptr<const std::vector<uint8_t>>& meshShader,
    const std::shared_ptr<const std::vector<uint8_t>>& taskShader, const DrawBindings& bindings,
    Rendering::IDevice& device, MaterialBinder& binder, const PassBindingContext& inputs,
    const RenderGraph::RGPrepareContext& context)
{
    for (auto& id : pipeline.DescriptorSetLayouts)
    {
        Rendering::DescriptorSetLayoutDesc layout;
        if (!device.CopyDescriptorSetLayout(id, layout))
            return {};
        const uint32_t replacementStages = kShaderStageMesh | (taskShader ? kShaderStageTask : 0u);
        for (auto& binding : layout.bindings)
            if (binding.shaderStages & kShaderStageVertex)
                binding.shaderStages = (binding.shaderStages & ~kShaderStageVertex) | replacementStages;
        id = device.InternDescriptorSetLayout(layout);
    }
    auto metadata = sourceMeta;
    const uint32_t replacementMetaStages =
        ShaderMetaStage::kMesh | (taskShader ? ShaderMetaStage::kTask : 0u);
    for (auto& set : metadata.Sets)
    {
        for (auto& binding : set.Bindings)
            if (binding.StagesMask & ShaderMetaStage::kVertex)
                binding.StagesMask = (binding.StagesMask & ~ShaderMetaStage::kVertex) | replacementMetaStages;
        Rendering::FinalizeSetLayout(set);
    }
    pipeline.Kind = GraphicsPipelineKind::MeshFragment;
    pipeline.MeshShader = meshShader;
    pipeline.AmplificationShader = taskShader;
    pipeline.VertexShader.reset();
    pipeline.VertexBindings.clear();
    pipeline.VertexAttributes.clear();
    pipeline.PushConstants.Size = static_cast<uint32_t>(bindings.PushConstants.size());
    pipeline.PushConstants.StageMask = kShaderStageMesh | (taskShader ? kShaderStageTask : 0u) |
                                       (pipeline.PushConstants.StageMask & kShaderStageFragment);
    pipeline.NamedPushConstantRanges.clear();
    const auto pipelineId = device.InternGraphicsPipeline(pipeline);
    if (!pipelineId.IsValid() || context.ResolveGraphicsPipelineId(pipelineId) != pipelineId)
        return {};
    const auto handle = context.PreparePipeline(pipelineId);
    if (!handle.IsValid())
        return {};

    return binder.PrepareMaterialForDraw(inputs, material, handle, &metadata, bindings, 0,
                                         pipeline.DescriptorSetLayouts);
}

void PrepareOrderedOwnerMesh(PreparedForwardDraw& prepared, const IndexedOwnerReplay& replay,
                             const DrawCommand& command, const Material& material,
                             const Rendering::ShaderMeta& sourceMeta, Rendering::GraphicsPipelineDesc pipeline,
                             Rendering::IDevice& device, MaterialBinder& binder, const PassBindingContext& inputs,
                             const RenderGraph::RGPrepareContext& context, Rendering::VertexAttributeFlags flags)
{
    if (!MatchesIndexedOwnerMeshVertexLayout(pipeline, flags) || pipeline.ColorBlend.alphaToCoverageEnable ||
        pipeline.ColorBlend.logicOpEnable || command.Bindings.PushConstants.size() != sizeof(ComposedPCInstanced))
        return;
    const bool tangent = Rendering::HasFlag(flags, Rendering::VertexAttributeFlags::HasTangent);
    const bool color = Rendering::HasFlag(flags, Rendering::VertexAttributeFlags::HasColor);
    const uint64_t coreAddress = device.GetBufferDeviceAddress(prepared.Geometry.coreVB);
    const uint64_t index = device.GetBufferDeviceAddress(prepared.Geometry.indexBuffer);
    const uint64_t tangents = tangent ? device.GetBufferDeviceAddress(prepared.Geometry.tangentVB) : 0;
    const uint64_t colors = color ? device.GetBufferDeviceAddress(prepared.Geometry.colorVB) : 0;
    if (!coreAddress || !index || (tangent && !tangents) || (color && !colors))
        return;

    const auto& shader = GetIndexedOwnerMeshShader(color);
    const auto fragment = sourceMeta.Stages.find("fs");
    if (!shader.Bytes || fragment == sourceMeta.Stages.end() ||
        !MatchesIndexedOwnerMeshFragmentInputs(fragment->second, shader.Interface))
        return;

    OrderedOwnerMeshPush mesh{};
    std::memcpy(&mesh.Instances, command.Bindings.PushConstants.data(), sizeof(mesh.Instances));
    mesh.Core = coreAddress;
    mesh.Tangent = tangents;
    mesh.Color = colors;
    mesh.Index = index;
    mesh.Work = replay.MeshWorkAddress;
    mesh.State = replay.MeshStateAddress;
    mesh.Index16 = prepared.Geometry.indexType == static_cast<uint32_t>(IndexType::Uint16) ? 1u : 0u;
    DrawBindings bindings = command.Bindings;
    bindings.PushConstants = std::as_bytes(std::span{&mesh, 1u});
    pipeline.DepthStencil.depthCompareOp = CompareOp::Equal;
    auto bound = PrepareForwardMeshBindings(material, sourceMeta, std::move(pipeline), shader.Bytes, {},
                                            bindings, device, binder, inputs, context);
    if (bound.Pipeline.IsValid())
    {
        bound.RasterState = prepared.Bindings.RasterState;
        bound.RasterState.HasTopology = false;
        bound.RasterState.HasDepthOverride = true;
        bound.RasterState.DepthTestEnable = true;
        bound.RasterState.DepthWriteEnable = false;
        bound.RasterState.DepthCompareOp = CompareOp::Equal;
        prepared.OwnerReplay = replay;
        prepared.OwnerMeshBindings = bound;
        prepared.OwnerMeshConstants = mesh;
    }
}

PreparedDrawBindings PrepareForwardMeshBindingsCached(const Material& material, const Rendering::ShaderMeta& sourceMeta,
    Rendering::GraphicsPipelineId sourcePipelineId, StaticMeshletPipelineKind kind,
    Rendering::DescriptorSetLayoutId extraSet2Layout,
    const std::shared_ptr<const std::vector<uint8_t>>& meshShader,
    const std::shared_ptr<const std::vector<uint8_t>>& taskShader, const DrawBindings& bindings,
    Rendering::IDevice& device, MaterialBinder& binder, const PassBindingContext& inputs,
    const RenderGraph::RGPrepareContext& context)
{
    const CachedStaticMeshletPipeline cached = GetOrCreateCachedStaticMeshletPipeline(
        device, sourcePipelineId, kind, extraSet2Layout,
        [&]() -> CachedStaticMeshletPipeline
        {
            CachedStaticMeshletPipeline result{};
            Rendering::GraphicsPipelineDesc pipeline;
            if (!device.CopyGraphicsPipeline(sourcePipelineId, pipeline))
                return result;
            if (extraSet2Layout.IsValid())
            {
                while (pipeline.DescriptorSetLayouts.size() < 2)
                    pipeline.DescriptorSetLayouts.push_back(device.InternDescriptorSetLayout({}));
                pipeline.DescriptorSetLayouts.push_back(extraSet2Layout);
            }
            const uint32_t replacementStages = kShaderStageMesh | (taskShader ? kShaderStageTask : 0u);
            for (auto& id : pipeline.DescriptorSetLayouts)
            {
                Rendering::DescriptorSetLayoutDesc layout;
                if (!device.CopyDescriptorSetLayout(id, layout))
                    return result;
                for (auto& binding : layout.bindings)
                    if (binding.shaderStages & kShaderStageVertex)
                        binding.shaderStages = (binding.shaderStages & ~kShaderStageVertex) | replacementStages;
                id = device.InternDescriptorSetLayout(layout);
            }
            auto metadata = std::make_shared<Rendering::ShaderMeta>(sourceMeta);
            const uint32_t replacementMetaStages =
                ShaderMetaStage::kMesh | (taskShader ? ShaderMetaStage::kTask : 0u);
            for (auto& set : metadata->Sets)
            {
                for (auto& binding : set.Bindings)
                    if (binding.StagesMask & ShaderMetaStage::kVertex)
                        binding.StagesMask = (binding.StagesMask & ~ShaderMetaStage::kVertex) | replacementMetaStages;
                Rendering::FinalizeSetLayout(set);
            }
            pipeline.Kind = GraphicsPipelineKind::MeshFragment;
            pipeline.MeshShader = meshShader;
            pipeline.AmplificationShader = taskShader;
            pipeline.VertexShader.reset();
            pipeline.VertexBindings.clear();
            pipeline.VertexAttributes.clear();
            pipeline.PushConstants.Size = static_cast<uint32_t>(bindings.PushConstants.size());
            pipeline.PushConstants.StageMask = kShaderStageMesh | (taskShader ? kShaderStageTask : 0u) |
                                               (pipeline.PushConstants.StageMask & kShaderStageFragment);
            pipeline.NamedPushConstantRanges.clear();
            const auto pipelineId = device.InternGraphicsPipeline(pipeline);
            if (!pipelineId.IsValid())
                return result;
            result.Valid = true;
            result.PipelineId = pipelineId;
            result.RemappedMeta = std::move(metadata);
            result.RemappedLayouts = std::move(pipeline.DescriptorSetLayouts);
            return result;
        });
    if (!cached.Valid || context.ResolveGraphicsPipelineId(cached.PipelineId) != cached.PipelineId)
        return {};
    const auto handle = context.PreparePipeline(cached.PipelineId);
    if (!handle.IsValid())
        return {};
    return binder.PrepareMaterialForDraw(inputs, material, handle, cached.RemappedMeta.get(), bindings, 0,
                                         cached.RemappedLayouts);
}

void PrepareStaticMeshlets(PreparedForwardDraw& prepared, const DrawCommand& command,
                           const Material& material, const Rendering::ShaderMeta& metadata,
                           Rendering::GraphicsPipelineId pipelineId, Rendering::VertexAttributeFlags flags,
                           Rendering::IDevice& device, MaterialBinder& binder, const PassBindingContext& inputs,
                           const RenderGraph::RGPrepareContext& context, const TemporalMeshletFrame* history,
                           SamplerHandle pointSampler, bool recover)
{
    if (command.IndirectMaxDrawCount == 0 || command.IndirectMaxDrawCount > device.GetCapabilities().staticMeshletDrawLimit ||
        command.Bindings.PushConstants.size() != sizeof(ComposedPCInstanced) ||
        (material.GetAlphaMode() != MaterialAlphaMode::Opaque && material.GetAlphaMode() != MaterialAlphaMode::Mask))
        return;
    for (const auto& define : metadata.RequiredDefines)
        if (define == "GE_MOTION_VECTORS" || define == "GE_SURFACE_INPUTS_AT_PIXEL_CENTER" ||
            define == "GE_COMPAT_PROFILE")
            return;
    const auto& spec = material.GetCompileSpec();
    if (!spec.vertexModifierPath.empty() || spec.customVertexShader || !spec.userKeywords.empty())
        return;
    const CachedStaticMeshletEligibility eligibility = GetOrCreateCachedStaticMeshletEligibility(
        device, pipelineId, flags,
        [&]() -> CachedStaticMeshletEligibility
        {
            CachedStaticMeshletEligibility result{};
            Rendering::GraphicsPipelineDesc pipeline;
            if (!device.CopyGraphicsPipeline(pipelineId, pipeline) ||
                !MatchesIndexedOwnerMeshVertexLayout(pipeline, flags) ||
                pipeline.ColorBlend.alphaToCoverageEnable || pipeline.ColorBlend.logicOpEnable)
                return result;
            result.Eligible = true;
            result.SupportsTemporal = pipeline.DescriptorSetLayouts.size() <= 2u;
            result.DefaultCullMode = pipeline.Rasterization.cullMode;
            result.DefaultFrontFace = pipeline.Rasterization.frontFace;
            return result;
        });
    if (!eligibility.Eligible)
        return;
    static const auto mesh = LoadIndexedOwnerMeshShader("Shaders/static_meshlet_forward.shaderpkg");
    static const auto task = std::make_shared<const std::vector<uint8_t>>(
        Rendering::Utils::ReadFile(Rendering::Utils::ResolveShaderPath("Shaders/static_meshlet_forward.task.spv")));
    const auto fragment = metadata.Stages.find("fs");
    if (!mesh.Bytes || task->empty() || fragment == metadata.Stages.end() ||
        !MatchesIndexedOwnerMeshFragmentInputs(fragment->second, mesh.Interface))
        return;

    StaticMeshletPush push{};
    std::memcpy(&push.Instances, command.Bindings.PushConstants.data(), sizeof(push.Instances));
    push.Core = device.GetBufferDeviceAddress(prepared.Geometry.coreVB);
    push.Index = device.GetBufferDeviceAddress(prepared.Geometry.indexBuffer);
    push.Records = device.GetBufferDeviceAddress(command.IndirectCommandBuffer);
    push.Count = device.GetBufferDeviceAddress(command.IndirectCountBuffer);
    if (!push.Core || !push.Index || !push.Records || !push.Count)
        return;
    if (prepared.Geometry.tangentVB.IsValid())
        push.Tangent = device.GetBufferDeviceAddress(prepared.Geometry.tangentVB);
    if (prepared.Geometry.colorVB.IsValid())
        push.Color = device.GetBufferDeviceAddress(prepared.Geometry.colorVB);
    push.Index16 = prepared.Geometry.indexType == static_cast<uint32_t>(IndexType::Uint16);
    push.Records += command.IndirectCommandOffset;
    push.Count += command.IndirectCountOffset;
    DrawBindings bindings = command.Bindings;
    bindings.PushConstants = std::as_bytes(std::span{&push, 1u});
    auto meshRasterState = prepared.Bindings.RasterState;
    meshRasterState.HasTopology = false;
    push.Flags = meshRasterState.Active
        ? StaticMeshletCullFlags(meshRasterState.CullMode, meshRasterState.Winding)
        : StaticMeshletCullFlags(eligibility.DefaultCullMode, eligibility.DefaultFrontFace);
    if (material.GetAlphaMode() == MaterialAlphaMode::Opaque &&
        history && history->Pyramid.IsValid() && pointSampler.IsValid() && eligibility.SupportsTemporal)
    {
        static const auto early = LoadIndexedOwnerMeshShader("Shaders/static_meshlet_early.shaderpkg");
        static const auto late = LoadIndexedOwnerMeshShader("Shaders/static_meshlet_late.shaderpkg");
        static const auto earlyTask = std::make_shared<const std::vector<uint8_t>>(
            Rendering::Utils::ReadFile(Rendering::Utils::ResolveShaderPath("Shaders/static_meshlet_early.task.spv")));
        static const auto lateTask = std::make_shared<const std::vector<uint8_t>>(
            Rendering::Utils::ReadFile(Rendering::Utils::ResolveShaderPath("Shaders/static_meshlet_late.task.spv")));
        TemporalMeshletPush temporal{push};
        temporal.Previous = device.GetBufferDeviceAddress(context.GetBuffer(history->Previous));
        temporal.Current = device.GetBufferDeviceAddress(context.GetBuffer(history->Current));
        temporal.Statistics = device.GetBufferDeviceAddress(context.GetBuffer(history->Statistics));
        temporal.PreviousEpoch = history->PreviousEpoch;
        temporal.CurrentEpoch = history->CurrentEpoch;
        temporal.RecoveryOnly = recover ? 0u : 1u;
        DescriptorSetLayoutDesc depthLayout;
        depthLayout.bindings.push_back({0, DescriptorType::CombinedImageSampler, 1, kShaderStageTask | kShaderStageMesh});
        const DescriptorWrite depth{.Binding = 0, .Type = DescriptorType::CombinedImageSampler,
            .Texture = context.GetTexture(history->Pyramid), .Sampler = pointSampler};
        if (early.Bytes && late.Bytes && !earlyTask->empty() && !lateTask->empty() &&
            temporal.Previous && temporal.Current && temporal.Statistics && depth.Texture.IsValid())
        {
            const DescriptorSetLayoutId depthLayoutId = device.InternDescriptorSetLayout(depthLayout);
            auto extended = bindings;
            extended.PushConstants = std::as_bytes(std::span{&temporal, 1u});
            auto lateBindings = PrepareForwardMeshBindingsCached(material, metadata, pipelineId,
                StaticMeshletPipelineKind::Late, depthLayoutId, late.Bytes, lateTask, extended, device, binder, inputs, context);
            if (lateBindings.Pipeline.IsValid())
            {
                lateBindings.Sets[2] = device.GetOrCreateDescriptorSet(depthLayout, std::span(&depth, 1u), "Meshlet.CurrentHZB");
                lateBindings.RasterState = meshRasterState;
            }
            if (lateBindings.Pipeline.IsValid() && lateBindings.Sets[2].IsValid())
            {
                auto selected = recover ? lateBindings : PrepareForwardMeshBindingsCached(material, metadata, pipelineId,
                    StaticMeshletPipelineKind::Early, {}, early.Bytes, earlyTask, extended, device, binder, inputs, context);
                if (selected.Pipeline.IsValid())
                {
                    selected.RasterState = meshRasterState;
                    prepared.StaticMeshletBindings = selected;
                    if (!recover) prepared.LateMeshletBindings = lateBindings;
                    prepared.TemporalConstants = temporal;
                    return;
                }
            }
        }
    }
    prepared.StaticMeshletBindings = PrepareForwardMeshBindingsCached(
        material, metadata, pipelineId, StaticMeshletPipelineKind::Forward, {}, mesh.Bytes, task, bindings, device, binder, inputs, context);
    if (prepared.StaticMeshletBindings.Pipeline.IsValid())
        prepared.StaticMeshletBindings.RasterState = meshRasterState;
    prepared.StaticMeshletConstants = push;
}

void BindForwardGeometryStreams(const PreparedForwardDraw& prepared, DrawGeometryBindings& geometryBindings)
{
    const auto& mesh = prepared.Geometry;
    if (Rendering::HasFlag(prepared.DrawVertexFlags, Rendering::VertexAttributeFlags::HasPosition))
        geometryBindings.BindVertexBuffer(mesh.coreVB, Rendering::VertexBinding::Core);
    const Rendering::OptionalStreamBinds optionalStreams =
        Rendering::CollectOptionalStreamBinds(prepared.DrawVertexFlags, mesh);
    for (const Rendering::OptionalStreamBind& stream : optionalStreams.View())
        geometryBindings.BindVertexBuffer(stream.Buffer, stream.Slot);
    if (Rendering::HasFlag(prepared.DrawVertexFlags, Rendering::VertexAttributeFlags::HasJoints))
        geometryBindings.BindVertexBuffer(mesh.jointsVB, Rendering::VertexBinding::Joints);
    if (Rendering::HasFlag(prepared.DrawVertexFlags, Rendering::VertexAttributeFlags::HasWeights))
        geometryBindings.BindVertexBuffer(mesh.weightsVB, Rendering::VertexBinding::Weights);
    if (Rendering::HasFlag(prepared.DrawVertexFlags, Rendering::VertexAttributeFlags::HasJoints1))
        geometryBindings.BindVertexBuffer(mesh.joints1VB, Rendering::VertexBinding::Joints1);
    if (Rendering::HasFlag(prepared.DrawVertexFlags, Rendering::VertexAttributeFlags::HasWeights1))
        geometryBindings.BindVertexBuffer(mesh.weights1VB, Rendering::VertexBinding::Weights1);
    geometryBindings.BindIndexBuffer(mesh.indexBuffer, static_cast<Rendering::IndexType>(mesh.indexType));
}

void RecordForwardDrawCommand(const PreparedForwardDraw& prepared, RenderServices& services,
                              PassBindingContext& pass, DrawGeometryBindings& geometryBindings)
{
    const auto& command = *prepared.Source;
    auto& binder = services.Materials().Binder();
    // Pure BDA meshlet draws pull vertex and index streams via buffer_reference;
    // skip all vertex/index buffer binds on the command list.
    if (prepared.StaticMeshletBindings.Pipeline.IsValid())
    {
        const auto constants = prepared.TemporalConstants.CurrentEpoch
            ? std::as_bytes(std::span<const TemporalMeshletPush>{&prepared.TemporalConstants, 1u})
            : std::as_bytes(std::span<const StaticMeshletPush>{&prepared.StaticMeshletConstants, 1u});
        binder.BindPreparedForDraw(pass, prepared.StaticMeshletBindings, constants);
        if (command.IndirectMeshTaskArgsBuffer.IsValid() &&
            services.GetDevice()->GetCapabilities().supportsIndirectMeshTasks)
            pass.Cmd->DrawMeshTasksIndirect(command.IndirectMeshTaskArgsBuffer, command.IndirectCountOffset * 4u);
        else
            pass.Cmd->DrawMeshTasks(command.IndirectMaxDrawCount);
        static std::atomic_flag temporalRecorded = ATOMIC_FLAG_INIT;
        if (prepared.TemporalConstants.CurrentEpoch && !temporalRecorded.test_and_set(std::memory_order_relaxed))
            Logger::Log::Info("[StaticMeshlets] Recorded temporal meshlet dispatch");
        static std::atomic_flag recorded = ATOMIC_FLAG_INIT;
        if (!recorded.test_and_set(std::memory_order_relaxed))
            Logger::Log::Info("[StaticMeshlets] Recorded opaque/mask meshlet dispatch ({} task groups)", command.IndirectMaxDrawCount);
        if (prepared.ServedVersion)
            services.Materials().Variants().RecordServedGeneration(
                prepared.MaterialIndex, ServedPassClass::Color, *prepared.ServedVersion);
        return;
    }
    const auto& replay = prepared.OwnerReplay;
    const bool meshReplay = prepared.OwnerMeshBindings.Pipeline.IsValid();
    if (meshReplay)
    {
        constexpr size_t kMeshArgumentsOffset = 14u * sizeof(uint32_t);
        binder.BindPreparedForDraw(pass, prepared.OwnerMeshBindings,
            std::as_bytes(std::span{&prepared.OwnerMeshConstants, 1u}));
        pass.Cmd->DrawMeshTasksIndirect(replay.Counts, kMeshArgumentsOffset);
    }
    BindForwardGeometryStreams(prepared, geometryBindings);
    binder.BindPreparedForDraw(pass, prepared.Bindings, command.Bindings.PushConstants);
    if (!meshReplay && replay.Counts.IsValid())
        pass.Cmd->DrawIndexedIndirectCount(replay.Draws, replay.Counts, replay.DrawLimit,
                                          command.IndirectStride, 0, sizeof(uint32_t));

    if (command.UseIndirect && command.IndirectCommandBuffer.IsValid())
    {
        if (replay.Counts.IsValid())
            pass.Cmd->DrawIndexedIndirectCount(command.IndirectCommandBuffer, replay.Counts,
                                               command.IndirectMaxDrawCount, command.IndirectStride,
                                               command.IndirectCommandOffset, 0u);
        else
            command.RecordIndirect(*pass.Cmd);
        if (prepared.IndexedDepthEqual && LogIndexedDepthReplayDiagnostics())
        {
            static std::atomic_flag logged = ATOMIC_FLAG_INIT;
            if (!logged.test_and_set(std::memory_order_relaxed))
                Logger::Log::Info("[IndexedDepthEqual] Recorded matched read-only forward draw");
        }
    }
    else if (command.SubDraws.empty())
    {
        pass.Cmd->DrawIndexed(prepared.Direct.IndexCount, prepared.Direct.InstanceCount, prepared.Direct.FirstIndex,
                              prepared.Direct.VertexOffset, prepared.Direct.FirstInstance);
    }
    else
    {
        for (const auto& sub : command.SubDraws)
        {
            pass.Cmd->DrawIndexed(sub.IndexCount, sub.InstanceCount,
                                  sub.FirstIndex, sub.VertexOffset, sub.FirstInstance);
        }
    }
    if (prepared.ServedVersion)
        services.Materials().Variants().RecordServedGeneration(
            prepared.MaterialIndex, ServedPassClass::Color, *prepared.ServedVersion);
}

// The DDGI atlases and probe state a world pass samples through the bindings
// BuildPassResourcesRG adds under the DDGI keyword, imported for the pass to
// declare. DDGIGen writes them earlier in the frame and the bindings alone
// form no edge; at GlossyResolveScale::Full no resolve sits between them and
// the pass. Gated like those bindings: empty without the keyword or the feature.
DDGIProbeFeature::GatherReadsRG ImportDdgiGatherReads(RenderGraph::RGFrame& frame, DDGIProbeFeature* ddgi,
                                                      Rendering::MaterialKeyword passKeywords)
{
    if (!HasKeyword(passKeywords, Rendering::MaterialKeyword::DDGI) || !ddgi || !ddgi->IsInitialized())
        return {};
    return ddgi->ImportGatherReads(frame);
}

void DeclareDdgiGatherReads(RenderGraph::RGPassBuilder& p, const DDGIProbeFeature::GatherReadsRG& reads)
{
    for (const RenderGraph::RGTexture& atlas : reads.Atlases)
        if (atlas.IsValid())
            p.Read(atlas, RenderGraph::RGTextureRead::Sampled);
    for (const RenderGraph::RGBuffer& probeState : reads.ProbeStates)
        if (probeState.IsValid())
            p.Read(probeState, RenderGraph::RGBufferRead::Storage);
}

// candidate set on occlusion-culled views.
//
// A phase-A extra color target as the recover pass attaches it. It loads what phase A stored and stores
// it again; a target that phase A discarded stays discarded. It never resolves: phase A's resolve wrote the
// single-sample target, and a second resolve would overwrite it from samples that phase A did not store.
RenderServices::WorldPassTargetsRG::ExtraColorAttachment RecoverExtraColor(
    const RenderServices::WorldPassTargetsRG::ExtraColorAttachment& phaseA)
{
    RenderServices::WorldPassTargetsRG::ExtraColorAttachment recover{};
    recover.Location = phaseA.Location;
    recover.Texture = phaseA.Texture;
    recover.Range = phaseA.Range;
    const bool kept = phaseA.Ops.Store == RenderGraph::RGStoreOp::Store && !phaseA.Resolve.IsValid();
    recover.Ops.Load = kept ? RenderGraph::RGLoadOp::Load : RenderGraph::RGLoadOp::DontCare;
    recover.Ops.Store = kept ? RenderGraph::RGStoreOp::Store : RenderGraph::RGStoreOp::DontCare;
    return recover;
}

bool PropCensusEnabled()
{
    static const bool kEnabled = Platform::EnvironmentSwitchEnabled("GE_PROP_CENSUS", false);
    return kEnabled;
}

void LogPropCoverageCensus(const Rendering::GPUScene& gpuScene,
                           const Rendering::CameraData& cam, uint32_t viewId,
                           uint32_t viewportW, uint32_t viewportH, uint32_t worldKey)
{
    const Rendering::LodProjection projection = ViewLodPolicy::Projection(cam);
    if (projection.ScaleY <= 0.0f || viewportH == 0u)
        return;

    // The census runs in the frame of the camera's render origin sector: viewProjRel planes,
    // each sector-local center composed against the sector.
    const Mathematics::Vector3Int originSector = CameraRenderOriginSector(cam);
    const Mathematics::Vector3 eye = CameraEyeRelativeToOrigin(cam);
    Rendering::Vector4 planes[6];
    Rendering::ExtractFrustumPlanes(cam.viewProjRel, planes);

    uint32_t visible = 0, subFloor = 0, subAdmit = 0, sub1 = 0, sub2 = 0, sub4 = 0, sub8 = 0;
    const float floorNdc = Rendering::CoverageFloorNdc(
        Rendering::kMinPropCoveragePx, Rendering::kCoverageFloorReferenceHeightPx);
    const float admitNdc =
        Rendering::CoverageFloorAdmitNdc(floorNdc, Rendering::kCoverageFloorHysteresis);
    for (const Rendering::GPUInstance& inst : gpuScene.GetInstances())
    {
        if (inst.meshIndex == 0xFFFFFFFFu)
            continue; // tombstone
        if (worldKey != 0u && Rendering::UnpackWorldKey16(inst.flags) != worldKey)
            continue;
        const Rendering::Vector3 center = Rendering::SectorLocalPointRelativeTo(
            inst.boundingCenter, inst.sectorPacked[0], inst.sectorPacked[1], originSector);
        if (!Rendering::TestSphereFrustum(center, inst.boundingRadius, planes))
            continue;
        ++visible;
        const float dx   = eye.x - center.x;
        const float dy   = eye.y - center.y;
        const float dz   = eye.z - center.z;
        const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
        const float covNdc = projection.Coverage(inst.boundingRadius, dist);
        // The recommended floor's candidate set (base threshold + the band top).
        if (covNdc < floorNdc)
            ++subFloor;
        if (covNdc < admitNdc)
            ++subAdmit;
        // Device-pixel context at this viewport height.
        const float covPx = covNdc * static_cast<float>(viewportH);
        if (covPx < 1.0f)
            ++sub1;
        if (covPx < 2.0f)
            ++sub2;
        if (covPx < 4.0f)
            ++sub4;
        if (covPx < 8.0f)
            ++sub8;
    }
    if (visible == 0u)
        return;
    Logger::Log::Info(
        "[PropCensus] view={} vp={}x{} visible={} | floor@{}px/1080ref: below={} ({:.2f}%) "
        "inBandTop={} ({:.2f}%) | actualPx <1:{} <2:{} <4:{} <8:{}",
        viewId, viewportW, viewportH, visible, Rendering::kMinPropCoveragePx, subFloor,
        100.0 * subFloor / visible, subAdmit, 100.0 * subAdmit / visible, sub1, sub2, sub4,
        sub8);
}

struct PreparedWorldDraw
{
    DrawCommand Command;
    PreparedForwardDraw Prepared;
    size_t PushConstantOffset = 0;
    size_t PushConstantSize = 0;
    bool Entity = false;
    uint32_t MaterialIndex = 0;
    uint32_t MeshIndex = 0;
    uint32_t MaxDrawCount = 0;
    size_t RangeCount = 0;
};
struct WorldPassData
{
    PassBindingContext Inputs;
    std::span<const DrawCommand> Commands;
    std::vector<PreparedWorldDraw> Draws;
    std::vector<std::byte> PushConstants;
    size_t BaseTextureCount = 0;
    TemporalMeshletFrame* MeshletHistory = nullptr;
    bool MeshletRecover = false;
    SamplerHandle MeshletSampler{};
    RenderGraph::RGTexture VolumetricFog{};
    const PreparedDepthOnlyPass* IndexedReplayProducer = nullptr;
    RenderGraph::RGPass IndexedReplayWorld{};
    size_t IndexedReplayCandidates = 0;
    size_t IndexedReplayMatches = 0;
    SamplerHandle FogSampler{};
    bool HasAnyDraws = false;
    size_t EntityBatchCount = 0;
    bool Consolidated = false;
    uint32_t LiveGroupCount = 0;
    FlatSet<uint64_t> PrepassTestedHeads;
    bool HasDepthPrepass = false;
    bool SkipOpaqueColor = false;
    bool UsesShadowDebug = false;
};
struct WorldBatchPreparation
{
    const WorldDrawBuilder::BatchKey& Key;
    const Engine::Renderer::Material* Material;
    const Rendering::MeshGPUEntry* Mesh;
    Rendering::MeshGPUEntryBindings Geometry;
    Rendering::VertexAttributeFlags VertexFlags;
    Rendering::MaterialKeyword Keywords;
    Rendering::GPUDrawStreamBuilder::BatchDrawRange Range;
    DrawBindings Bindings;
    uint64_t IndirectionAddress;
};

// The view's ViewParams and ExposureHistory that the pipeline publishes this frame, as the MSAA color
// resolve's inputs (Pipeline::MsaaResolveViewBuffersFor).
Passes::MsaaResolveViewBuffers PipelineMsaaResolveViewBuffers(const Pipeline::RenderPipelineInstance* instance,
                                                              const RenderGraph::RGFrame& frame, ViewId viewId,
                                                              BufferHandle placeholder)
{
    Pipeline::PipelineBufferBindingRG viewParams{};
    Pipeline::PipelineBufferBindingRG exposureHistory{};
    if (const Pipeline::PipelineFrameResources* resources = instance ? instance->FrameResourcesFor(&frame) : nullptr)
        resources->ForEachBufferBinding(
            viewId,
            [&viewParams, &exposureHistory](StringId nameId, const Pipeline::PipelineBufferBindingRG& binding)
            {
                constexpr StringId kViewParams = HashStringId(Pipeline::Names::Res::ViewParams);
                constexpr StringId kExposureHistory = HashStringId(Pipeline::Names::Res::ExposureHistory);
                if (nameId == kViewParams)
                    viewParams = binding;
                else if (nameId == kExposureHistory)
                    exposureHistory = binding;
            });
    return Pipeline::MsaaResolveViewBuffersFor(viewParams, exposureHistory, placeholder);
}


// The pipeline format key the world pass draws with, from the attachments it declares: the colour
// target it renders into (the resolve target when MSAA is off and the pass renders straight into
// it), the providers' extra colour slices and the depth target. Empty when an attachment is a
// formatless import, whose format only the record context can query.
std::optional<Rendering::PipelineFormatKey> WorldColorFormatKey(const Rendering::RenderGraph::RGFrame& frame,
                                                                const RenderServices::WorldPassTargetsRG& targets,
                                                                bool rendersIntoResolve)
{
    namespace RenderGraph = Rendering::RenderGraph;
    std::array<RenderGraph::RGAttachmentKeyInput, RenderServices::WorldPassTargetsRG::kMaxExtraColorAttachments + 2>
        inputs{};
    uint32_t count = 0;
    const auto add = [&](RenderGraph::RGTexture texture, uint32_t slot, bool isDepth) {
        const RenderGraph::RGResourceDesc& desc = frame.Graph().ResourceDesc(texture.Id);
        inputs[count++] = {slot, isDepth, static_cast<Rendering::TextureFormat>(desc.Format), desc.SampleCount};
        return desc.Format != 0u;
    };
    bool resolved = true;
    if (targets.Color.IsValid())
        resolved &= add(rendersIntoResolve ? targets.Resolve : targets.Color, 0u, false);
    for (uint32_t i = 0; i < targets.ExtraColorCount; ++i)
        if (targets.ExtraColor[i].Texture.IsValid())
            resolved &= add(targets.ExtraColor[i].Texture, targets.ExtraColor[i].Location, false);
    if (targets.Depth.IsValid())
        resolved &= add(targets.Depth, 0u, true);
    if (!resolved || count == 0)
        return std::nullopt;
    return RenderGraph::DeriveFormatKey(inputs.data(), count, Rendering::TextureFormat{});
}

// Inserts or replaces the texture entry of `name` in `resources`; the last call for a name wins.
void UpsertPassTexture(ResolvedPassResources& resources, StringId name, Rendering::TextureHandle handle,
                       Rendering::SamplerHandle sampler)
{
    if (!handle.IsValid() || !sampler.IsValid())
        return;
    for (ResolvedPassResources::TextureEntry& entry : resources.Textures)
    {
        if (entry.Name == name)
        {
            entry = {name, handle, sampler};
            return;
        }
    }
    resources.Textures.PushBack({name, handle, sampler});
}

// Whether the colour draw of `key` reads the relief depth the prepass wrote (ParallaxDepthFromPrepass).
bool ColorDrawReadsPrepassReliefDepth(const WorldDrawBuilder::BatchKey& key, ReliefDepthSource source)
{
    return key.material != nullptr &&
           Rendering::HasKeyword(WorldPassReliefDepthKeywords(key.material->GetVariantKey().materialKeywords,
                                                              key.material->GetAlphaMode(), source),
                                 Rendering::MaterialKeyword::ParallaxDepthFromPrepass);
}

} // namespace

bool RenderServices::BindViewFrameBuffer(Rendering::RenderGraph::RGFrame& frame, Rendering::ViewId viewId,
                                         StringId name, Rendering::BufferHandle buffer, uint64_t offset,
                                         uint64_t bytes)
{
    auto& vfr = ViewFrameRGFor(frame, viewId);
    const ViewFrameRG::UploadedBuffer range{buffer, offset, bytes};
    for (uint32_t i = 0; i < vfr.BoundBufferCount; ++i)
        if (vfr.BoundBuffers[i].Name == name)
        {
            vfr.BoundBuffers[i].Range = range;
            return true;
        }
    if (vfr.BoundBufferCount == kMaxViewFrameBuffers)
        return false;
    vfr.BoundBuffers[vfr.BoundBufferCount++] = {name, range};
    return true;
}

void RenderServices::AddFrameSamplers(ResolvedPassResources& resources)
{
    // A separate sampler binding reads only the sampler of its entry.
    const auto add = [&](StringId nameId, SamplerHandle sampler)
    {
        if (sampler.IsValid())
            resources.Textures.PushBack({nameId, TextureHandle{}, sampler});
    };
    add(HashStringId("ge_linearClampSampler"), m_Textures->GetSampler(Rendering::SamplerPreset::LinearClamp));
    add(HashStringId("ge_shadowCompareSampler"), GetCascadeShadowSampler());
    add(HashStringId("ge_pointClampSampler"), m_Textures->GetSampler(Rendering::SamplerPreset::PointClamp));
}

void RenderServices::AddFallbackBuffers(ResolvedPassResources& resources) const
{
    for (const auto& [nameId, buffer] : m_FallbackBuffers)
    {
        if (!buffer.IsValid())
            continue;
        bool present = false;
        for (const auto& entry : resources.Buffers)
        {
            if (entry.Name == nameId)
            {
                present = true;
                break;
            }
        }
        if (!present)
            resources.Buffers.PushBack({nameId, buffer, 0, 0});
    }
}

ResolvedPassResources RenderServices::BuildPassResourcesRG(
    Rendering::RenderGraph::RGFrame& frame,
    Rendering::ViewId viewId,
    Rendering::MaterialKeyword passKeywords,
    const WorldPassTargetsRG* targets,
    Rendering::BufferHandle camBuf,
    uint64_t camOffset)
{
    using namespace ::GameEngine::Rendering;

    ResolvedPassResources resources;
    if (!m_Device)
        return resources;

    AddFallbackBuffers(resources);

    if (const auto* pv = m_ViewRegistry.FindPerView(viewId))
    {
        const auto lightBuffer = pv->CurrentLightBuffer();
        if (lightBuffer.IsValid())
        {
            UpsertPassBuffer(resources, HashStringId("LightUBO"), lightBuffer);
            UpsertPassBuffer(resources, HashStringId("Light"),    lightBuffer);
        }
    }

    // Frame-guarded probe: an entry written by a different frame stream (or a
    // stale incarnation of this one) holds dead frame-local ids — treat as
    // absent. (Frame, FrameIndex), never pointer alone.
    const ViewFrameRG* vfr = FindViewFrameRGFor(frame, viewId);

    // AreaShadowData: the area arm's same-frame upload alloc (it was written
    // at that arm's declaration; the entry exists only when the arm declared).
    if (vfr && vfr->AreaShadowData.Valid())
    {
        UpsertPassBuffer(resources, HashStringId("AreaShadowData"), vfr->AreaShadowData.Buffer,
            vfr->AreaShadowData.Offset, sizeof(AreaShadowDataGPU));
    }
    if (vfr && vfr->SpotShadowData.Valid())
    {
        UpsertPassBuffer(resources, HashStringId("SpotShadowData"), vfr->SpotShadowData.Buffer,
            vfr->SpotShadowData.Offset, sizeof(SpotShadowDataGPU));
    }
    if (vfr && vfr->WaterRipplePoolData.Valid())
    {
        UpsertPassBuffer(resources, HashStringId("WaterRipplePool"), vfr->WaterRipplePoolData.Buffer,
            vfr->WaterRipplePoolData.Offset, sizeof(ViewFrameRG::WaterRipplePoolGPU));
        UpsertPassBuffer(resources, HashStringId("WaterRipplePoolUBO"), vfr->WaterRipplePoolData.Buffer,
            vfr->WaterRipplePoolData.Offset, sizeof(ViewFrameRG::WaterRipplePoolGPU));
    }
    if (vfr && vfr->SnowFieldData.Valid())
    {
        UpsertPassBuffer(resources, HashStringId("SnowField"), vfr->SnowFieldData.Buffer,
            vfr->SnowFieldData.Offset, sizeof(SnowFieldGPU));
        UpsertPassBuffer(resources, HashStringId("SnowFieldUBO"), vfr->SnowFieldData.Buffer,
            vfr->SnowFieldData.Offset, sizeof(SnowFieldGPU));
    }
    // MotionParams: the motion variant's per-view block, written at the
    // producer arm's declaration. Bound by the block's reflected INSTANCE
    // name; the zero fallback above covers every view whose producer did not
    // run, so the binding exists on every draw either way.
    if (vfr && vfr->DeformationMotion.Valid())
    {
        UpsertPassBuffer(resources, HashStringId(kDeformationMotionParamsName), vfr->DeformationMotion.Buffer,
            vfr->DeformationMotion.Offset, sizeof(DeformationMotionParamsGPU));
    }
    // MotionHistory: the scatter's per-instance rendered level and phase
    // history for this frame, the channel the motion variant reads validity
    // from. Present only while a view asks for the history, which is only
    // while a producer arm is enabled — and the motion variant is the only
    // program that declares the binding, so nothing else is affected by its
    // absence.
    if (m_DrawStreamBuilder)
    {
        const auto history =
            m_DrawStreamBuilder->GetRenderedHistoryForRead(static_cast<uint32_t>(viewId));
        if (history.IsValid())
            UpsertPassBuffer(resources, HashStringId("MotionHistory"), history.Buffer, 0, history.Bytes);
    }
    if (vfr && vfr->PointShadowData.Valid())
    {
        // M1: variable-length std430 slot array (budget * sizeof(PointShadowSlotGPU)).
        UpsertPassBuffer(resources, HashStringId("PointShadowData"), vfr->PointShadowData.Buffer,
            vfr->PointShadowData.Offset, vfr->PointShadowData.Bytes);
    }

    // Buffers bound for a view that runs no render pipeline (BindViewFrameBuffer).
    if (vfr)
        for (uint32_t i = 0; i < vfr->BoundBufferCount; ++i)
        {
            const auto& bound = vfr->BoundBuffers[i];
            UpsertPassBuffer(resources, bound.Name, bound.Range.Buffer, bound.Range.Offset, bound.Range.Bytes);
        }

    // Pipeline buffer bindings from the frame blackboard (the RenderGraph replacement
    // for ForEachBufferRef). Same upsert position as the old block: after the
    // fallbacks so pipeline entries OVERRIDE the fallback ShadowData/
    // ViewParams names, before MaterialParams/Cam. Upload allocs arrive as
    // {Buffer, Offset, Size}; device-local pool imports as whole-buffer
    // physicals.
    // The shadow views' ViewParams enter no table here: BuildShadowPassResources binds them in its own.
    if (auto* instance = m_FrameOrchestrator.PipelineInstanceForFrame(frame))
    {
        if (const auto* fr = instance->FrameResourcesFor(&frame))
        {
            fr->ForEachBufferBinding(
                viewId,
                [&resources](StringId nameId, const Pipeline::PipelineBufferBindingRG& binding)
                {
                    constexpr StringId kShadowViewParams = HashStringId(Pipeline::Names::Res::ShadowViewParams);
                    if (nameId != kShadowViewParams)
                        UpsertPassBuffer(resources, nameId, binding.Buffer, binding.Offset, binding.Size);
                });
        }
    }

    if (vfr && vfr->DirectionalShadowData.Valid())
        UpsertPassBuffer(resources, HashStringId("ShadowData"), vfr->DirectionalShadowData.Buffer,
                         vfr->DirectionalShadowData.Offset, sizeof(ShadowDataGPU));

    if (const auto materialParams = m_MaterialSystem.PackedMaterialParams();
        materialParams.Buffer.IsValid())
        UpsertPassBuffer(resources, HashStringId("MaterialParams"), materialParams.Buffer,
            materialParams.Offset, materialParams.Size);

    if (auto paletteBuf = GetSkinPaletteAtlas().GetBuffer(); paletteBuf.IsValid())
        UpsertPassBuffer(resources, HashStringId("BonePaletteAtlas"), paletteBuf);

    // Compatibility profile: the vertex stage reads GPUScene instances through a
    // set-0 SSBO instead of a device address, by way of this view's instance
    // index list (instance_io.glsl). Bound for every pass because entity draws
    // exist in both the colour and depth families; a view that draws nothing
    // keeps the fallback list.
    if (m_Profile.IsCompat())
    {
        if (auto* gpuScene = GetGPUScene(); gpuScene && gpuScene->GetInstanceBuffer().IsValid())
            UpsertPassBuffer(resources, HashStringId("GPUInstances"), gpuScene->GetInstanceBuffer());
        const ViewFrameRG::UploadedBuffer list = UploadCompatInstanceList(frame, viewId);
        if (list.Valid())
            UpsertPassBuffer(resources, HashStringId(CpuDrawStreamBuilder::kIndexListBindingName), list.Buffer, list.Offset, list.Bytes);
    }

    if (camBuf.IsValid())
        UpsertPassBuffer(resources, HashStringId("Cam"), camBuf, camOffset, sizeof(CameraData));

    // Bound on every pass whatever the keywords: each frame texture below is a separate image.
    AddFrameSamplers(resources);

    {
        // ge_sceneDepth: prefer the single-sample resolved depth so materials
        // sampling it as sampler2D work at any MSAA level. Targets must be
        // imports (pool/external) — PhysicalTexture asserts on a transient,
        // which is the documented constraint of this declaration-time table.
        //
        // The last resort is the area/spot shadow fallback, shared for its
        // shape (1x1 D32) and, more importantly, its VALUE: its texel is
        // reverse-Z FAR, which reads as "no opaque surface in front of me" —
        // the no-op every consumer of this binding wants. Depth passes pass a
        // null `targets` and land here by design.
        //
        // Consumers texelFetch this by SCREEN coordinate, so on the 1x1
        // fallback only (0,0) is in bounds; the rest are out-of-range fetches,
        // which no robustness feature is enabled to define. Keep any new
        // consumer clamped to textureSize(ge_sceneDepth, 0), not to
        // ge_screenSize.
        TextureHandle sceneDepth = m_AreaShadowFallbackTexture;
        if (targets)
        {
            // The attachment stands in only when it is an import: a multisampled view without a
            // DepthResolve node has no View.DepthResolved, and the late transparents' attachment is
            // then their own one-sample copy, a transient, so they keep the fallback.
            const Rendering::RenderGraph::RGTexture depthTex =
                targets->DepthResolved.IsValid() ? targets->DepthResolved : targets->Depth;
            if (depthTex.IsValid() && frame.Graph().IsImported(depthTex.Id))
            {
                const TextureHandle viewDepth = frame.PhysicalTexture(depthTex);
                if (viewDepth.IsValid())
                    sceneDepth = viewDepth;
            }
        }
        UpsertPassTexture(resources, HashStringId("ge_sceneDepthTex"), sceneDepth,
                   m_Textures->GetSampler(Rendering::SamplerPreset::LinearClamp));
    }

    const auto* pipeline = m_FrameOrchestrator.PipelineInstanceForFrame(frame);
    const auto* publications = pipeline ? pipeline->FrameResourcesFor(&frame) : nullptr;
    for (const char* name : {"ge_terrainCaptureColor", "ge_terrainCaptureNormal"})
    {
        TextureHandle texture = m_Textures->GetDefaultBlackTexture();
        if (publications)
        {
            const auto found = publications->Textures.find({viewId, name});
            if (found != publications->Textures.end() && found->second.IsValid())
                texture = frame.PhysicalTexture(found->second);
        }
        UpsertPassTexture(resources, HashStringId(name), texture, m_Textures->GetSampler(Rendering::SamplerPreset::LinearClamp));
    }

    {
        TextureHandle ripplePoolTex = m_Textures->GetDefaultBlackTexture();
        if (vfr && vfr->WaterRipplePoolTextureCount > 0u && vfr->WaterRipplePoolTextures[0].IsValid())
        {
            const TextureHandle physical = frame.PhysicalTexture(vfr->WaterRipplePoolTextures[0]);
            if (physical.IsValid())
                ripplePoolTex = physical;
        }
        UpsertPassTexture(resources, HashStringId("ge_waterRipplePoolTex"), ripplePoolTex,
                          m_Textures->GetSampler(Rendering::SamplerPreset::LinearClamp));
    }

    UpsertPassTexture(resources, HashStringId("ge_runtimeVirtualTextureCacheTex"),
                      m_Textures->GetDefaultWhiteArrayTexture(),
                      m_Textures->GetSampler(Rendering::SamplerPreset::LinearClamp));
    if (auto* runtimeVirtualTextures = GetFeature<RuntimeVirtualTextureFeature>())
    {
        RuntimeVirtualTextureViewBinding binding;
        if (runtimeVirtualTextures->AcquireViewResources(frame, viewId, *this, binding) && binding.IsValid())
        {
            auto& viewFrame = ViewFrameRGFor(frame, viewId);
            viewFrame.RuntimeVirtualTextureCache = binding.CacheTexture;
            UpsertPassBuffer(resources, HashStringId("RuntimeVirtualTextureTableBuffer"), binding.TableBuffer,
                             binding.TableByteOffset, binding.TableByteSize);
            const SamplerHandle sampler =
                binding.Sampler.IsValid() ? binding.Sampler
                                         : m_Textures->GetSampler(Rendering::SamplerPreset::LinearClamp);
            UpsertPassTexture(resources, HashStringId("ge_runtimeVirtualTextureCacheTex"), binding.CacheHandle,
                              sampler);
        }
    }

    if (HasKeyword(passKeywords, MaterialKeyword::SurfaceBlendId) && m_Device)
    {
        if (auto* surfaceBlend = GetFeature<SurfaceBlendFeature>())
        {
            const auto* viewDesc = m_ViewRegistry.FindViewDesc(viewId);
            const uint64_t worldId = viewDesc ? viewDesc->worldId : 0u;
            const PostProcessSettings& pp = GetEffectivePostProcessSettings(viewId, worldId);
            SurfaceBlendWorldPassBinding sbBinding{};
            if (surfaceBlend->AcquireWorldPassBinding(frame, *m_Device, worldId, pp, sbBinding))
            {
                UpsertPassBuffer(resources, HashStringId("SurfaceBlendIdBuffer"), sbBinding.IdBuffer, 0u,
                                 sbBinding.IdBufferSize);
                UpsertPassBuffer(resources, HashStringId("SurfaceBlendPass"), sbBinding.PassUbo,
                                 sbBinding.PassUboOffset, sbBinding.PassUboSize);
            }
        }
    }

    // ge_gtao: the screen-space GTAO result (rgb world bent normal, a visibility). Bound
    // only on GTAO-keyword passes (set when an AO volume is active for the view), so
    // non-AO variants never declare or expect binding 27. The fallback is the (0,0,0,1)
    // black texture — a=1 is full visibility (a no-op), rgb=0 the "no bent normal"
    // sentinel — kept defensively for the rare frame the keyword is set but the AO node
    // has not published yet.
    if (HasKeyword(passKeywords, MaterialKeyword::GTAO))
    {
        TextureHandle gtao = m_Textures->GetDefaultBlackTexture();
        if (targets && targets->GTAO.IsValid())
        {
            const TextureHandle viewGtao = frame.PhysicalTexture(targets->GTAO);
            if (viewGtao.IsValid())
                gtao = viewGtao;
        }
        UpsertPassTexture(resources, HashStringId("ge_gtaoTex"), gtao,
                   m_Textures->GetSampler(Rendering::SamplerPreset::LinearClamp));
    }

    // ge_skyBackdrop: what the sky pass draws its backdrop from, for the height fog's colour taken
    // from the sky (forward_fog.glsl). Bound whatever the keywords: the terrain and the grass draw in
    // this pass with the keywords their nodes chose, and every set this pass hands out must carry it.
    // Black without a sky; the fog reads it only when its colour source names the sky.
    if (targets)
    {
        TextureHandle backdrop = m_Textures->GetDefaultBlackTexture();
        if (targets->SkyBackdrop.IsValid())
        {
            const TextureHandle viewBackdrop = frame.PhysicalTexture(targets->SkyBackdrop);
            if (viewBackdrop.IsValid())
                backdrop = viewBackdrop;
        }
        UpsertPassTexture(resources, HashStringId("ge_skyBackdrop"), backdrop,
                   m_Textures->GetSampler(Rendering::SamplerPreset::LinearRepeat));
    }

    // ge_volumetricFogIrradiance: the IBL irradiance cube the volumetric fog lights its continuation
    // past the volume with (volumetric_fog_forward.glsl), as its composite does. The volume itself
    // is a transient of the frame, bound during preparation (BindVolumetricFogVolume).
    if (HasKeyword(passKeywords, MaterialKeyword::VolumetricFog))
    {
        TextureHandle irradiance = m_Textures->GetDefaultBlackCubeTexture();
        SamplerHandle cubeSampler = m_Textures->GetSampler(Rendering::SamplerPreset::LinearClamp);
        if (auto* ibl = GetFeature<ImageBasedLightingFeature>(); ibl && ibl->IsInitialized())
        {
            irradiance = ibl->GetIrradianceCube();
            cubeSampler = ibl->GetCubeSampler();
        }
        UpsertPassTexture(resources, HashStringId("ge_volumetricFogIrradianceTex"), irradiance, cubeSampler);
    }

    // ge_volumetricClouds: the view's resolved clouds (a pool texture of the graph), for the blended
    // surfaces drawn after the clouds composite that stand beyond them (forward_fog.glsl).
    if (HasKeyword(passKeywords, MaterialKeyword::VolumetricClouds) && targets && targets->VolumetricClouds.IsValid())
    {
        const TextureHandle clouds = frame.PhysicalTexture(targets->VolumetricClouds);
        UpsertPassTexture(resources, HashStringId("ge_volumetricCloudsTex"),
                          clouds.IsValid() ? clouds : m_Textures->GetDefaultWhiteTexture(),
                   m_Textures->GetSampler(Rendering::SamplerPreset::LinearClamp));
    }

    // ge_rtShadowMask: the ray-query directional shadow mask (R8, 1 = lit).
    // Bound only on RTShadowMask-keyword passes (set when the RT lane produced
    // a mask for the view this frame), so non-RT variants never declare or
    // expect binding 28. The fallback is the 1x1 WHITE texture — fully lit,
    // i.e. "no shadow", never garbage — kept defensively for a pass whose
    // keyword is set but whose physical import failed.
    if (HasKeyword(passKeywords, MaterialKeyword::RTShadowMask))
    {
        TextureHandle mask = m_Textures->GetDefaultWhiteTexture();
        if (vfr && vfr->RTShadowMask.IsValid())
        {
            const TextureHandle viewMask = frame.PhysicalTexture(vfr->RTShadowMask);
            if (viewMask.IsValid())
                mask = viewMask;
        }
        UpsertPassTexture(resources, HashStringId("ge_rtShadowMaskTex"), mask,
                   m_Textures->GetSampler(Rendering::SamplerPreset::PointClamp));
    }

    if (HasKeyword(passKeywords, MaterialKeyword::ScreenSpaceShadows) &&
        vfr && vfr->ScreenSpaceShadowMask.IsValid())
    {
        // R32_UINT: the keyword is armed only after the service has validated
        // this physical import. A normalized-colour fallback is not type-compatible.
        UpsertPassTexture(resources, HashStringId("ge_screenSpaceShadowMaskTex"),
                   frame.PhysicalTexture(vfr->ScreenSpaceShadowMask),
                   m_Textures->GetSampler(Rendering::SamplerPreset::PointClamp));
        TextureHandle localWdf = m_Textures->GetDefaultWhiteTexture();
        if (vfr->WdfLocalShadowMask.IsValid())
        {
            const TextureHandle phys = frame.PhysicalTexture(vfr->WdfLocalShadowMask);
            if (phys.IsValid())
                localWdf = phys;
        }
        UpsertPassTexture(resources, HashStringId("ge_wdfLocalShadowMaskTex"),
                   localWdf, m_Textures->GetSampler(Rendering::SamplerPreset::LinearClamp));
    }

    if (vfr && HasKeyword(passKeywords, MaterialKeyword::VirtualShadowMaps))
        BindVirtualShadowInputs(frame, vfr->VirtualShadows, passKeywords, resources);
    if (vfr && HasKeyword(passKeywords, MaterialKeyword::VirtualMaterialTextures))
        BindVirtualMaterialInputs(frame, vfr->VirtualMaterials, passKeywords, resources);

    // ge_sceneColor: the post-opaque scene-colour grab the transmissive pass refracts. Bound
    // only on SceneColorGrab-keyword passes (the dedicated transmissive pass, and only when the
    // grab actually ran), so non-glass / inline variants never declare or expect binding 22. The
    // fallback is a 1x1 black COLOUR texture (type/layout-compatible with the sampler2D), never the
    // live SceneColor — it just keeps the descriptor valid defensively.
    if (HasKeyword(passKeywords, MaterialKeyword::SceneColorGrab))
    {
        TextureHandle sceneColor = m_Textures->GetDefaultBlackTexture();
        if (targets && targets->SceneGrab.IsValid())
        {
            const TextureHandle grab = frame.PhysicalTexture(targets->SceneGrab);
            if (grab.IsValid())
                sceneColor = grab;
        }
        UpsertPassTexture(resources, HashStringId("ge_sceneColorTex"), sceneColor,
                   m_Textures->GetSampler(Rendering::SamplerPreset::LinearClamp));
    }

    if (HasKeyword(passKeywords, MaterialKeyword::Shadows))
    {
        const StringId kShadowMapName        = HashStringId("ge_shadowMapArrayTex");
        const StringId kShadowMomentsName    = HashStringId("ge_shadowMomentsArrayTex");
        const StringId kAreaShadowMapName    = HashStringId("ge_areaShadowMapTex");
        const StringId kAreaShadowMapRawName = HashStringId("ge_areaShadowMapRawTex");
        const StringId kSpotShadowMapName    = HashStringId("ge_spotShadowMapTex");
        const StringId kPointShadowMapName   = HashStringId("ge_pointShadowMapTex");

        // Prefer this frame's pool import — the SAME physical the cascade arm
        // attached. The feature cache is the second door to the same physical
        // (frame-stamped, so it reports absence rather than a handle whose image
        // the pool may have freed), and the typed 1x1 fallback closes the gap so
        // shadowed materials never sample an unwritten descriptor.
        auto* feature = GetFeature<ShadowMapRenderFeature>();
        TextureHandle shadowTex{};
        if (vfr && vfr->ShadowMapArray.IsValid())
            shadowTex = frame.PhysicalTexture(vfr->ShadowMapArray);
        if (!shadowTex.IsValid() && feature && feature->IsInitialized())
            shadowTex = feature->GetShadowMapTexture(viewId, frame);

        if (!shadowTex.IsValid())
        {
            // No cascade array for this view this frame. When none was owed that
            // is ordinary authoring — a terrain scene with nothing casting, an
            // area-lit scene with no casting directional, a thumbnail camera
            // before its first update — and a fully-lit fallback is the right
            // answer, silently. When one WAS owed the arm committed to importing
            // and then produced nothing, so the absence is a producer bug:
            // reported in ALL configs, because GE_DEV_DIAG is undefined in
            // Release and an assert-only diagnostic would ship mute.
            if (vfr && vfr->CascadeArrayOwed)
            {
                const auto health = m_Device ? m_Device->GetDeviceHealth()
                                             : Rendering::DeviceHealth::Healthy;
                if (health == Rendering::DeviceHealth::Healthy)
                {
                    Logger::Log::Error(
                        "[Shadows] view {}: the cascade arm committed to importing but no array is "
                        "live for this frame; binding the 1x1 fallback (everything reads lit). A "
                        "producer/declaration-order bug",
                        static_cast<uint32_t>(viewId));
#if defined(GE_DEV_DIAG)
                    assert(false && "cascade array missing after the arm committed to importing");
#endif
                }
                else
                {
                    // Rebuilding / AwaitingReprovision: a transient the recovery
                    // path must survive, not a producer bug.
                    Logger::Log::Warning(
                        "[Shadows] view {}: no cascade array during device recovery ({}); binding "
                        "the 1x1 fallback",
                        static_cast<uint32_t>(viewId),
                        Rendering::DeviceHealthToString(health));
                }
            }
            shadowTex = m_CascadeShadowFallbackTexture;
        }

        // ge_shadowMapArray is declared STATICALLY by every Shadows-keyword
        // receiver, so binding 9 must be written on every such pass or the
        // descriptor keeps the recycled set's previous occupant (the VUID-08114
        // family). The shared compare sampler (AddFrameSamplers) reads it.
        const SamplerHandle shadowSampler = GetCascadeShadowSampler();
        if (shadowTex.IsValid() && shadowSampler.IsValid())
        {
            UpsertPassTexture(resources, kShadowMapName, shadowTex, shadowSampler);
            // The compat profile's raw-depth read of the same array (PCSS's blocker
            // search, DPCF), a samplerless texture: the sampler is carriage only.
            if (GetProfile().IsCompat())
                UpsertPassTexture(resources, HashStringId("ge_shadowMapRaw"), shadowTex, shadowSampler);
        }
        else
        {
            // Both operands are engine-owned device defaults by this point, so
            // reaching here means provisioning itself failed. The binder fails
            // OPEN on an entry it cannot resolve — it skips the slot with a
            // warning that does not name this cause — so say it here.
            Logger::Log::Error(
                "[Shadows] view {}: ge_shadowMapArray cannot be bound (texture {}, sampler {}); "
                "binding 9 will be left unwritten. The cascade fallback resources failed to "
                "provision — see CreateShadowFallbackResources",
                static_cast<uint32_t>(viewId), shadowTex.IsValid() ? "ok" : "MISSING",
                shadowSampler.IsValid() ? "ok" : "MISSING");
            assert(false && "cascade shadow fallback texture/sampler not provisioned");
        }

        if (feature && feature->IsInitialized())
        {
            auto momentsTex = feature->GetMsmMomentsTextureForBinding(viewId, frame);
            auto momentsSampler = feature->GetMsmSampler();
            if (momentsTex.IsValid() && momentsSampler.IsValid())
                UpsertPassTexture(resources, kShadowMomentsName, momentsTex, momentsSampler);
        }

        // Glass transmittance cascade (translucent shadows). The real per-cascade tint
        // array exists only for views with glass casters; otherwise bind a 1x1 white
        // array so the receiver's tint sample is a no-op. Plain linear sampler (it's a
        // colour array, not depth-compare).
        const StringId kTransmittanceName = HashStringId("ge_transmittanceShadowArrayTex");
        TextureHandle tintTex{};
        if (vfr && vfr->TransmittanceShadowArray.IsValid())
            tintTex = frame.PhysicalTexture(vfr->TransmittanceShadowArray);
        if (!tintTex.IsValid())
            tintTex = m_TransmittanceShadowFallback;
        if (tintTex.IsValid())
            UpsertPassTexture(resources, kTransmittanceName, tintTex,
                       m_Textures->GetSampler(Rendering::SamplerPreset::LinearClamp));

        TextureHandle areaShadowTex{};
        if (vfr && vfr->AreaShadowMap.IsValid())
            areaShadowTex = frame.PhysicalTexture(vfr->AreaShadowMap);
        if (!areaShadowTex.IsValid())
            areaShadowTex = m_AreaShadowFallbackTexture;
        auto areaShadowSampler = GetAreaShadowSampler();
        if (areaShadowTex.IsValid() && areaShadowSampler.IsValid())
            UpsertPassTexture(resources, kAreaShadowMapName, areaShadowTex, areaShadowSampler);
        auto areaShadowRawSampler = GetAreaShadowRawSampler();
        if (areaShadowTex.IsValid() && areaShadowRawSampler.IsValid())
            UpsertPassTexture(resources, kAreaShadowMapRawName, areaShadowTex, areaShadowRawSampler);

        TextureHandle spotShadowTex{};
        if (vfr && vfr->SpotShadowMap.IsValid())
            spotShadowTex = frame.PhysicalTexture(vfr->SpotShadowMap);
        if (!spotShadowTex.IsValid())
            spotShadowTex = m_AreaShadowFallbackTexture;
        auto spotShadowSampler = GetSpotShadowSampler();
        if (spotShadowTex.IsValid() && spotShadowSampler.IsValid())
            UpsertPassTexture(resources, kSpotShadowMapName, spotShadowTex, spotShadowSampler);

        TextureHandle pointShadowTex{};
        if (vfr && vfr->PointShadowMap.IsValid())
            pointShadowTex = frame.PhysicalTexture(vfr->PointShadowMap);
        if (!pointShadowTex.IsValid())
            pointShadowTex = m_PointShadowFallbackTexture;
        auto pointShadowSampler = GetPointShadowSampler();
        if (pointShadowTex.IsValid() && pointShadowSampler.IsValid())
            UpsertPassTexture(resources, kPointShadowMapName, pointShadowTex, pointShadowSampler);
    }

    // Image-based lighting: bind the engine-shared environment cubes + BRDF LUT +
    // EnvData UBO by their reflected GLSL names (see ibl.glsl). The feature seeds
    // always-valid ambient-fallback cubes in Initialize, so UpsertPassTexture's
    // invalid-handle early-out only skips before the feature is initialized (the
    // IBLGen node initializes it ahead of the world pass). The EnvData reflected
    // name is the instance "Env"; a zero-filled "Env" fallback (registered with
    // the other fallback buffers) covers the pre-init frame.
    if (HasKeyword(passKeywords, MaterialKeyword::IBL))
    {
        if (auto* ibl = GetFeature<ImageBasedLightingFeature>(); ibl && ibl->IsInitialized())
        {
            if (auto* iblSource = ibl->GetEnvironmentSource(); iblSource && iblSource->HasActiveContent())
                ibl->SetIblIntensity(std::max(0.0f, iblSource->IblIntensity()));
            else
                ibl->SetIblIntensity(0.0f);
            // A reflection-probe capture with CaptureEnvironment off binds the
            // zero-filled fallback EnvData (iblIntensity 0) instead of the live
            // one, so the capture faces read no environment radiance and cannot
            // feed the cube they are baking back into themselves. EnvData is a
            // single per-frame ring element shared by every pass, so this must
            // be a SEPARATE buffer, not a re-upload — the last upload would win
            // for all passes. The cubes still bind to satisfy the descriptor
            // layout; iblIntensity 0 zeroes their contribution.
            // A probe capture view takes world 0: it binds the sky only, so a capture cannot read
            // a local probe, its own or a different one.
            const auto* iblView = m_ViewRegistry.FindViewDesc(viewId);
            const uint64_t probeWorld = iblView && !ibl->IsLocalProbeCaptureView(viewId) ? iblView->worldId : 0;
            const BufferHandle envData = m_WorldPassExcludeEnvironment
                                             ? m_FallbackBuffers[HashStringId("Env")]
                                             : ibl->UploadEnvData(m_Device, probeWorld);
            const BufferHandle localProbesData = m_WorldPassExcludeEnvironment
                                                     ? m_FallbackBuffers[HashStringId("LocalProbes")]
                                                     : ibl->UploadLocalProbesData(m_Device, probeWorld);

            UpsertPassTexture(resources, HashStringId("ge_irradianceCubeTex"), ibl->GetIrradianceCube(), ibl->GetCubeSampler());
            UpsertPassTexture(resources, HashStringId("ge_prefilterCubeTex"), ibl->GetPrefilterCube(), ibl->GetCubeSampler());
            UpsertPassTexture(resources, HashStringId("ge_brdfLUTTex"), ibl->GetBrdfLut(), ibl->GetLutSampler());
            UpsertPassTexture(resources, HashStringId("ge_irradianceCube"), ibl->GetIrradianceCube(), ibl->GetCubeSampler());
            UpsertPassTexture(resources, HashStringId("ge_prefilterCube"), ibl->GetPrefilterCube(), ibl->GetCubeSampler());
            UpsertPassTexture(resources, HashStringId("ge_brdfLUT"), ibl->GetBrdfLut(), ibl->GetLutSampler());
            UpsertPassTexture(resources, HashStringId("ge_iblSampler"), ibl->GetBrdfLut(), ibl->GetCubeSampler());
            static_assert(std::extent_v<decltype(ViewFrameRG::IblLocalIrradiance)> ==
                          ImageBasedLightingFeature::kMaxLocalProbes);
            // A slot with no capture binds the sky cubes; its Env record has ready = 0.
            for (uint32_t i = 0; i < ImageBasedLightingFeature::kMaxLocalProbes; ++i)
            {
                UpsertPassTexture(resources, HashStringId(ImageBasedLightingFeature::kLocalIrradianceNames[i]),
                                  ibl->GetLocalIrradiance(probeWorld, i), ibl->GetCubeSampler());
                UpsertPassTexture(resources, HashStringId(ImageBasedLightingFeature::kLocalPrefilterNames[i]),
                                  ibl->GetLocalPrefilter(probeWorld, i), ibl->GetCubeSampler());
            }
            // Fallback external imports when BuildPassResourcesRG is called without AddWorldPassForView.
            auto& vfrIbl = ViewFrameRGFor(frame, viewId);
            if (!vfrIbl.IblIrradiance.IsValid())
            {
                vfrIbl.IblIrradiance = frame.ImportExternalTexture(
                    "IBL_Irradiance", ibl->GetIrradianceCube(), Rendering::ResourceState::ShaderResource,
                    Rendering::TextureFormat::R16G16B16A16_FLOAT, 1,
                    ImageBasedLightingFeature::kNumCaptureFaces);
                vfrIbl.IblPrefilter = frame.ImportExternalTexture(
                    "IBL_Prefilter", ibl->GetPrefilterCube(), Rendering::ResourceState::ShaderResource,
                    Rendering::TextureFormat::R16G16B16A16_FLOAT, ibl->GetPrefilterMipCount(),
                    ImageBasedLightingFeature::kNumCaptureFaces);
                vfrIbl.IblBrdfLut = frame.ImportExternalTexture(
                    "IBL_BrdfLut", ibl->GetBrdfLut(), Rendering::ResourceState::ShaderResource,
                    Rendering::TextureFormat{}, 1, 1);
            }
            for (uint32_t i = 0; i < ImageBasedLightingFeature::kMaxLocalProbes; ++i)
            {
                if (vfrIbl.IblLocalIrradiance[i].IsValid())
                    continue;
                const auto* capture = ibl->GetLocalProbeCapture(probeWorld, i);
                if (!capture || !capture->IsInitialized())
                    continue;
                vfrIbl.IblLocalIrradiance[i] = frame.ImportExternalTexture(
                    ImageBasedLightingFeature::kLocalIrradianceNames[i], capture->GetIrradianceCube(),
                    Rendering::ResourceState::ShaderResource, Rendering::TextureFormat::R16G16B16A16_FLOAT,
                    1, ImageBasedLightingFeature::kNumCaptureFaces);
                vfrIbl.IblLocalPrefilter[i] = frame.ImportExternalTexture(
                    ImageBasedLightingFeature::kLocalPrefilterNames[i], capture->GetPrefilterCube(),
                    Rendering::ResourceState::ShaderResource, Rendering::TextureFormat::R16G16B16A16_FLOAT,
                    capture->GetPrefilterMipCount(), ImageBasedLightingFeature::kNumCaptureFaces);
            }
            UpsertPassBuffer(resources, HashStringId("Env"), envData);
            UpsertPassBuffer(resources, HashStringId("LocalProbes"), localProbesData);
        }
    }

    // DDGI: bind the engine-shared probe atlas + volume UBO by their
    // reflected GLSL names (Includes/ddgi_probes.glsl). Bound only on
    // DDGI-keyword passes (set per-view when a DDGIVolume resolved and
    // converged for the view's world — WorldRenderNode.cpp), so non-DDGI
    // variants never declare or expect b29-b32. Fallback texture is the 1x1
    // BLACK texture (same choice GTAO makes) — harmless even if a variant's
    // keyword and the feature's readiness briefly disagree, since
    // UploadVolumeData's own "enabled" flag (Params1.x) is the real gate
    // Includes/ibl.glsl checks before sampling it. The depth atlas (M3,
    // Chebyshev visibility) shares the same fallback/readiness logic as the
    // irradiance atlas — both are only ever valid or invalid together, since
    // EnsureGpuResources allocates them in the same pass.
    if (HasKeyword(passKeywords, MaterialKeyword::DDGI))
    {
        if (auto* ddgi = GetFeature<DDGIProbeFeature>(); ddgi && ddgi->IsInitialized())
        {
            const BufferHandle volumeData = ddgi->UploadVolumeData(m_Device);
            TextureHandle atlas = m_Textures->GetDefaultBlackTexture();
            TextureHandle depthAtlas = m_Textures->GetDefaultBlackTexture();
            SamplerHandle atlasSampler = ddgi->GetAtlasSampler();
            if (ddgi->GetIrradianceAtlas().IsValid() && atlasSampler.IsValid())
            {
                atlas = ddgi->GetIrradianceAtlas();
                depthAtlas = ddgi->GetDepthAtlas().IsValid() ? ddgi->GetDepthAtlas() : depthAtlas;
            }
            else
                atlasSampler = m_Textures->GetSampler(Rendering::SamplerPreset::LinearClamp);
            UpsertPassTexture(resources, HashStringId("ge_ddgiIrradianceAtlasTex"), atlas, atlasSampler);
            UpsertPassTexture(resources, HashStringId("ge_ddgiDepthAtlasTex"), depthAtlas, atlasSampler);
            // Reflected bindings resolve by the UBO's INSTANCE name (e.g.
            // "Env" for `uniform EnvDataUBO { ... } Env;` above), not its
            // block type name — MaterialBinder.cpp keys off b.Name, which
            // SPIRV-Reflect surfaces as the instance name. ddgi_probes.glsl
            // declares `uniform DDGIVolumeData { ... } DDGIVolume;` — the
            // reflected name is "DDGIVolume".
            UpsertPassBuffer(resources, HashStringId("DDGIVolume"), volumeData);
            // Unconditional: an unbound storage buffer is not a dimmer frame,
            // it is MaterialBinder dropping every draw in the world pass.
            // GetProbeStateBinding always yields a bindable buffer.
            const auto probeState = ddgi->GetProbeStateBinding();
            UpsertPassBuffer(resources, HashStringId("DDGIProbeStateRO"), probeState.Buffer, 0, probeState.Bytes);

            // M5 fine cascade (C1) — same fallback contract as C0 above: the
            // keyword's descriptor layout always grows these four bindings
            // (b33-36), so a valid-but-zero-weighted UBO/black-texture set
            // must always be supplied regardless of whether EnableFineCascade
            // is on, or a variant/feature-readiness mismatch would leave an
            // unbound descriptor.
            const BufferHandle volumeDataFine = ddgi->UploadVolumeDataFine(m_Device);
            TextureHandle atlasFine = m_Textures->GetDefaultBlackTexture();
            TextureHandle depthAtlasFine = m_Textures->GetDefaultBlackTexture();
            SamplerHandle atlasSamplerFine = ddgi->GetAtlasSampler();
            if (ddgi->GetIrradianceAtlasFine().IsValid() && atlasSamplerFine.IsValid())
            {
                atlasFine = ddgi->GetIrradianceAtlasFine();
                depthAtlasFine = ddgi->GetDepthAtlasFine().IsValid() ? ddgi->GetDepthAtlasFine() : depthAtlasFine;
            }
            else
                atlasSamplerFine = m_Textures->GetSampler(Rendering::SamplerPreset::LinearClamp);
            UpsertPassTexture(resources, HashStringId("ge_ddgiIrradianceAtlasFineTex"), atlasFine, atlasSamplerFine);
            // Same instance-vs-block-name fix as C0 above — ddgi_probes.glsl
            // declares `uniform DDGIVolumeDataFine { ... } DDGIVolumeFine;`.
            UpsertPassBuffer(resources, HashStringId("DDGIVolumeFine"), volumeDataFine);
            UpsertPassTexture(resources, HashStringId("ge_ddgiDepthAtlasFineTex"), depthAtlasFine, atlasSamplerFine);
            // C1's grid is only allocated while EnableFineCascade is on, but
            // b36 is declared either way — same unconditional bind as C0.
            const auto probeStateFine = ddgi->GetProbeStateBindingFine();
            UpsertPassBuffer(resources, HashStringId("DDGIProbeStateFineRO"), probeStateFine.Buffer, 0, probeStateFine.Bytes);

            // Reflection lobes (C0 at b37/b38, C1 at b39/b40) — same fallback
            // contract: the keyword's descriptor layout always declares all
            // four, so a variant/feature-readiness mismatch must still see a
            // bound (black) texture. EnableGlossy's real gate is each
            // cascade UBO's Params1.z.
            const SamplerHandle reflectionFallbackSampler =
                m_Textures->GetSampler(Rendering::SamplerPreset::LinearClamp);
            const SamplerHandle ddgiAtlasSampler = ddgi->GetAtlasSampler();

            TextureHandle roughAtlas = m_Textures->GetDefaultBlackTexture();
            SamplerHandle roughAtlasSampler = ddgiAtlasSampler;
            if (ddgi->GetRoughAtlas().IsValid() && ddgiAtlasSampler.IsValid())
                roughAtlas = ddgi->GetRoughAtlas();
            else
                roughAtlasSampler = reflectionFallbackSampler;
            UpsertPassTexture(resources, HashStringId("ge_ddgiRoughAtlasTex"), roughAtlas, roughAtlasSampler);

            TextureHandle glossyAtlas = m_Textures->GetDefaultBlackTexture();
            SamplerHandle glossyAtlasSampler = ddgiAtlasSampler;
            if (ddgi->GetGlossyAtlas().IsValid() && ddgiAtlasSampler.IsValid())
                glossyAtlas = ddgi->GetGlossyAtlas();
            else
                glossyAtlasSampler = reflectionFallbackSampler;
            UpsertPassTexture(resources, HashStringId("ge_ddgiGlossyAtlasTex"), glossyAtlas, glossyAtlasSampler);

            TextureHandle roughAtlasFine = m_Textures->GetDefaultBlackTexture();
            SamplerHandle roughAtlasFineSampler = ddgiAtlasSampler;
            if (ddgi->GetRoughAtlasFine().IsValid() && ddgiAtlasSampler.IsValid())
                roughAtlasFine = ddgi->GetRoughAtlasFine();
            else
                roughAtlasFineSampler = reflectionFallbackSampler;
            UpsertPassTexture(resources, HashStringId("ge_ddgiRoughAtlasFineTex"), roughAtlasFine, roughAtlasFineSampler);

            TextureHandle glossyAtlasFine = m_Textures->GetDefaultBlackTexture();
            SamplerHandle glossyAtlasFineSampler = ddgiAtlasSampler;
            if (ddgi->GetGlossyAtlasFine().IsValid() && ddgiAtlasSampler.IsValid())
                glossyAtlasFine = ddgi->GetGlossyAtlasFine();
            else
                glossyAtlasFineSampler = reflectionFallbackSampler;
            UpsertPassTexture(resources, HashStringId("ge_ddgiGlossyAtlasFineTex"), glossyAtlasFine, glossyAtlasFineSampler);

            // A view without a resolve contributes zero coverage in both reflection lobes.
            TextureHandle resolveLobes = m_Textures->GetDefaultTransparentArrayTexture();
            TextureHandle resolveIrradiance = m_Textures->GetDefaultBlackTexture();
            TextureHandle resolveGatherNormal = m_Textures->GetDefaultBlackTexture();
            if (targets && targets->DDGIResolveLobes.IsValid() &&
                targets->DDGIResolveIrradiance.IsValid() && targets->DDGIResolveGatherNormal.IsValid())
            {
                const TextureHandle lobesPhys = frame.PhysicalTexture(targets->DDGIResolveLobes);
                const TextureHandle irrPhys = frame.PhysicalTexture(targets->DDGIResolveIrradiance);
                const TextureHandle gatherNormalPhys = frame.PhysicalTexture(targets->DDGIResolveGatherNormal);
                if (lobesPhys.IsValid() && irrPhys.IsValid() && gatherNormalPhys.IsValid())
                {
                    resolveLobes = lobesPhys;
                    resolveIrradiance = irrPhys;
                    resolveGatherNormal = gatherNormalPhys;
                }
            }
            UpsertPassTexture(resources, HashStringId("ge_ddgiResolveLobesTex"), resolveLobes, reflectionFallbackSampler);
            UpsertPassTexture(resources, HashStringId("ge_ddgiResolveIrradianceTex"), resolveIrradiance, reflectionFallbackSampler);
            UpsertPassTexture(resources, HashStringId("ge_ddgiResolveGatherNormalTex"), resolveGatherNormal, reflectionFallbackSampler);
        }
    }

    return resources;
}

bool RenderServices::HasTransmissionInView(ViewId viewId)
{
    const auto forwardCommands = GetForwardCommands(viewId);
    for (const auto& cmd : forwardCommands)
    {
        if (cmd.Material &&
            Rendering::HasKeyword(cmd.Material->GetVariantKey().materialKeywords,
                                  Rendering::MaterialKeyword::Transmission))
        {
            return true;
        }
    }
    const uint64_t frame = m_Device ? m_Device->GetFrameIndex() : 0;
    if (const auto* pv = m_ViewRegistry.FindPerView(viewId); pv && pv->TransmissionMemo.first == frame)
        return pv->TransmissionMemo.second;
    const auto keys = m_WorldDrawBuilder.GetBatchKeys(viewId);
    const bool result =
        std::any_of(keys.begin(), keys.end(),
                    [](const WorldDrawBuilder::BatchKey& key)
                    {
                        return key.material &&
                               Rendering::HasKeyword(key.material->GetVariantKey().materialKeywords,
                                                     Rendering::MaterialKeyword::Transmission);
                    });
    m_ViewRegistry.PerView(viewId).TransmissionMemo = {frame, result};
    return result;
}

bool RenderServices::HasTransmissiveCasterInView(ViewId viewId) const
{
    return m_WorldDrawBuilder.HasTransmissiveCasterSubmissions(viewId);
}

SceneColorGrab& RenderServices::GetOrCreateTransmissionSceneGrab()
{
    if (!m_TransmissionSceneGrab)
        m_TransmissionSceneGrab =
            std::make_unique<SceneColorGrab>("Transmission_SceneGrab");
    return *m_TransmissionSceneGrab;
}

class RenderServices::WorldPassPreparation
{
  public:
    WorldPassPreparation(RenderServices& services, WorldPassData& data,
                         RenderGraph::RGPrepareContext& context, Rendering::ViewId viewId,
                         Rendering::MaterialKeyword keywords, ReliefDepthSource reliefDepthSource,
                         WorldPassDrawScope scope, Rendering::GPUDrawStreamBuilder::SlicePhase phase,
                         uint8_t sliceCascadeIndex, RenderGraph::RGTexture prepassDepth,
                         Rendering::SamplerHandle prepassDepthSampler)
        : m_Services(services), m_Data(&data), m_Context(context), m_ViewId(viewId),
          m_PassKeywords(keywords), m_ReliefDepthSource(reliefDepthSource), m_Scope(scope),
          m_Phase(phase), m_SliceCascadeIndex(sliceCascadeIndex), m_PrepassDepth(prepassDepth),
          m_PrepassDepthSampler(prepassDepthSampler)
    {
    }

    bool Prepare()
    {
        GE_CPU_PROFILE_SCOPE("World.Prepare");
        m_Data->Draws.clear();
        m_Data->PushConstants.clear();
        m_Data->IndexedReplayCandidates = 0;
        m_Data->IndexedReplayMatches = 0;
        m_Data->Inputs.PassResources.Textures.Resize(m_Data->BaseTextureCount, {});
        BindVolumetricFogVolume(m_Context, m_Data->VolumetricFog, m_Data->FogSampler,
                                 m_Data->Inputs.PassResources);
        m_Data->HasAnyDraws = false;
        m_Data->EntityBatchCount = 0;
        m_Data->Consolidated = false;
        m_Data->LiveGroupCount = 0;
        m_EntityKeys = m_Services.m_WorldDrawBuilder.GetBatchKeys(m_ViewId);
        LogMeshPassDiagnostic(
            "color", "pass-enter", m_ViewId,
            m_EntityKeys.size(), m_Data->Commands.size(),
            m_Services.m_DrawStreamBuilder ? m_Services.m_DrawStreamBuilder->GetRangeCount() : 0u);
        // Contributors can draw even when the entity batch list is empty.
        m_HasEntityDraws = !m_EntityKeys.empty();
        m_Data->HasAnyDraws = m_HasEntityDraws || !m_Data->Commands.empty();
        if (!m_Data->HasAnyDraws)
        {
            LogMeshPassDiagnostic(
                "color", "pass-no-draws", m_ViewId,
                m_EntityKeys.size(), m_Data->Commands.size(),
                m_Services.m_DrawStreamBuilder ? m_Services.m_DrawStreamBuilder->GetRangeCount() : 0u);
            return true;
        }

        m_Data->Draws.reserve(m_EntityKeys.size() + m_Data->Commands.size());

        m_Scene = m_Services.GetGPUScene();

        m_InstanceAddress = 0;
        if (m_Services.m_Device && m_Scene && m_Scene->GetInstanceBuffer().IsValid())
            m_InstanceAddress =
                m_Services.m_Device->GetBufferDeviceAddress(m_Scene->GetInstanceBuffer());

        if (m_PrepassDepth.IsValid())
        {
            if (const TextureHandle depth = m_Context.GetTexture(m_PrepassDepth); depth.IsValid())
                m_Data->Inputs.PassResources.Textures.PushBack(
                    {HashStringId("ge_prepassDepthTex"), depth, m_PrepassDepthSampler});
        }
        m_Data->Inputs.SealPassResources();
        m_UploadedCompatListBytes =
            UploadedCompatInstanceListBytes(m_Data->Inputs.PassResources);
        m_Data->EntityBatchCount = m_EntityKeys.size();
        m_Data->Consolidated = !m_Services.MeshPoolGroupSpanForDraws().empty();
        m_Data->LiveGroupCount = m_Services.m_MeshPoolGroups.LiveGroupCount();
        m_ScatterReady = m_Services.m_DrawStreamBuilder && m_Services.m_DrawStreamBuilder->IntrospectScatter().PipelineReady;

        DrainForwardOpaqueFirst([this](bool blendPhase)
                                { PrepareEntities(blendPhase); },
                                [this](bool blendPhase)
                                { PrepareContributors(blendPhase); });

        if (m_Data->IndexedReplayProducer && LogIndexedDepthReplayDiagnostics())
            Logger::Log::Info("[IndexedDepthReplay] view={} candidates={} match={}",
                              m_ViewId, m_Data->IndexedReplayCandidates, m_Data->IndexedReplayMatches);

        // Vector growth is finished: install stable command/PC addresses once.
        for (auto& draw : m_Data->Draws)
        {
            draw.Command.Bindings.PushConstants = draw.PushConstantSize == 0
                                                      ? std::span<const std::byte>{}
                                                      : std::span<const std::byte>(m_Data->PushConstants.data() + draw.PushConstantOffset,
                                                                                   draw.PushConstantSize);
            draw.Prepared.Source = &draw.Command;
        }
        return true;
    }

  private:
    void Append(const DrawCommand& command, const PreparedForwardDraw& prepared,
                bool entity = false, uint32_t materialIndex = 0, uint32_t meshIndex = 0,
                uint32_t maxDrawCount = 0, size_t rangeCount = 0)
    {
        const auto bytes = command.Bindings.PushConstants;
        const size_t offset = m_Data->PushConstants.size();
        m_Data->PushConstants.insert(m_Data->PushConstants.end(), bytes.begin(), bytes.end());
        m_Data->Draws.push_back({command, prepared, offset, bytes.size(), entity,
                                 materialIndex, meshIndex, maxDrawCount, rangeCount});
    }

    void PrepareEntityBatch(const WorldDrawBuilder::BatchKey& key, const DrawStreamLookupKey& lookup,
                            const CpuDrawStreamBuilder::InstanceList* orderedRun = nullptr)
    {
        ComposedPCInstanced instanceConstants{};

        const Material* material = key.material;
        if (!material)
        {
            LogMeshDrawSkipDiagnostic(
                "color", "material-null", m_ViewId,
                key.materialIndex, key.meshIndex,
                m_ScatterReady,
                false, 0ull, m_InstanceAddress,
                m_Services.m_Device ? m_Services.m_Device->GetCapabilities().supportsBufferDeviceAddress : false,
                m_Services.m_DrawStreamBuilder ? m_Services.m_DrawStreamBuilder->GetRangeCount() : 0u);
            return;
        }
        if (m_Data->SkipOpaqueColor && material->GetAlphaMode() == MaterialAlphaMode::Opaque &&
            !Rendering::HasKeyword(material->GetVariantKey().materialKeywords, Rendering::MaterialKeyword::Transmission))
            return;
        if (IsOrderDependentBlendMaterial(*material) && m_Services.IsSortedTransparentActive(m_ViewId))
        {
            return;
        }
        if (m_Scope != WorldPassDrawScope::All)
        {
            const bool isTransmissive = Rendering::HasKeyword(
                material->GetVariantKey().materialKeywords, Rendering::MaterialKeyword::Transmission);
            if (m_Scope == WorldPassDrawScope::OpaqueOnly && isTransmissive)
            {
                LogMeshDrawSkipDiagnostic(
                    "color", "scope-opaque-filter", m_ViewId,
                    key.materialIndex, key.meshIndex,
                    m_ScatterReady,
                    false, 0ull, m_InstanceAddress,
                    m_Services.m_Device ? m_Services.m_Device->GetCapabilities().supportsBufferDeviceAddress : false,
                    m_Services.m_DrawStreamBuilder ? m_Services.m_DrawStreamBuilder->GetRangeCount() : 0u);
                return;
            }
            if (m_Scope == WorldPassDrawScope::TransmissiveOnly && !isTransmissive)
            {
                LogMeshDrawSkipDiagnostic(
                    "color", "scope-transmissive-filter", m_ViewId,
                    key.materialIndex, key.meshIndex,
                    m_ScatterReady,
                    false, 0ull, m_InstanceAddress,
                    m_Services.m_Device ? m_Services.m_Device->GetCapabilities().supportsBufferDeviceAddress : false,
                    m_Services.m_DrawStreamBuilder ? m_Services.m_DrawStreamBuilder->GetRangeCount() : 0u);
                return;
            }
        }
        const auto* entry = m_Services.GetMeshGPURegistry().Find(key.mesh);
        if (!entry)
        {
            LogMeshDrawSkipDiagnostic(
                "color", "mesh-entry-missing", m_ViewId,
                key.materialIndex, key.meshIndex,
                m_ScatterReady,
                false, 0ull, m_InstanceAddress,
                m_Services.m_Device ? m_Services.m_Device->GetCapabilities().supportsBufferDeviceAddress : false,
                m_Services.m_DrawStreamBuilder ? m_Services.m_DrawStreamBuilder->GetRangeCount() : 0u);
            return;
        }
        Rendering::MeshGPUEntryBindings entryBindings{};
        const bool drawable = m_Services.GetMeshGPURegistry().TryGetDrawableBindings(*entry, entryBindings);
        if (!drawable || entry->indexCount == 0)
        {
            LogMeshDrawSkipDiagnostic(
                "color", !drawable ? kMeshNotDrawableReason : "index-count-zero",
                m_ViewId, key.materialIndex, key.meshIndex,
                m_ScatterReady,
                false, 0ull, m_InstanceAddress,
                m_Services.m_Device ? m_Services.m_Device->GetCapabilities().supportsBufferDeviceAddress : false,
                m_Services.m_DrawStreamBuilder ? m_Services.m_DrawStreamBuilder->GetRangeCount() : 0u);
            return;
        }

        const bool wantsSmoothNormal =
            Rendering::HasKeyword(material->GetVariantKey().materialKeywords,
                                  Rendering::MaterialKeyword::ParallaxSilhouette);
        const Rendering::VertexAttributeFlags effectiveFlags =
            BoundStreamVertexFlags(*entry, entryBindings, material->IgnoresVertexColor(), wantsSmoothNormal);

        const Rendering::MaterialKeyword entityKeywords =
            m_PassKeywords | Rendering::MaterialKeyword::Instanced | WorldPassReliefDepthKeywords(material->GetVariantKey().materialKeywords, material->GetAlphaMode(), m_ReliefDepthSource);

        if (m_Services.m_Profile.IsCompat())
        {
            const CpuDrawStreamBuilder::InstanceList instances =
                orderedRun ? *orderedRun : m_Services.m_CpuDrawStream.GetInstances(m_ViewId, key.materialIndex, key.meshIndex, CpuDrawStreamBuilder::InstanceSet::Camera);
            if (instances.Count == 0u)
                return;
            assert(m_UploadedCompatListBytes == m_Services.m_CpuDrawStream.GetIndexList(m_ViewId).size_bytes() &&
                   "the view's instance list was rebuilt after its first pass declared");

            const auto variant = m_Services.m_MaterialSystem.Variants().PrepareColorVariant(
                *material, effectiveFlags, entry->topology, entityKeywords, m_Services.m_FrontFace, m_Context);
            const auto pipeline = variant.Pipeline;
            const auto* variantEntry = variant.Unit;
            if (!pipeline.IsValid())
            {
                LogMeshDrawSkipDiagnostic(
                    "color", "color-pipeline-invalid", m_ViewId,
                    key.materialIndex, key.meshIndex, false, false, 0ull,
                    m_InstanceAddress, false, 0u);
                return;
            }

            // firstInstance stays 0: it does not reach gl_InstanceIndex
            // through SPIRV-Cross/Metal, so the list offset is the push
            // constant on every compat backend.
            const uint32_t compatListFirst = instances.First;
            Engine::Renderer::DrawBindings compatBindings{};
            compatBindings.PushConstants = std::span<const std::byte>(
                reinterpret_cast<const std::byte*>(&compatListFirst),
                sizeof(compatListFirst));

            auto preparedBindings = m_Services.Materials().Binder().PrepareMaterialForDraw(
                m_Data->Inputs, *material, pipeline,
                variantEntry ? variantEntry->VariantMeta.get() : nullptr, compatBindings, /*pipelineSetCount=*/0,
                variantEntry ? std::span<const Rendering::DescriptorSetLayoutId>(variantEntry->SetLayouts)
                             : std::span<const Rendering::DescriptorSetLayoutId>{});
            if (!preparedBindings.Pipeline.IsValid())
            {
                LogMeshDrawSkipDiagnostic(
                    "color", "material-bind-invalid", m_ViewId,
                    key.materialIndex, key.meshIndex, false, false, 0ull,
                    m_InstanceAddress, false, 0u);
                return;
            }
            if (m_Services.m_Device)
            {
                const Rendering::CullModeFlags cullMode = material->IsDoubleSided()
                    ? Rendering::CullModeFlags{Rendering::CullModeFlagBits::None}
                    : m_Services.m_CullMode;
                preparedBindings.RasterState = MakeDynamicRasterState(
                    m_Services.m_Device->GetCapabilities(), cullMode, m_Services.m_FrontFace, entry->topology);
            }

            DrawCommand command{};
            command.Bindings = compatBindings;
            PreparedForwardDraw prepared{nullptr, preparedBindings, entryBindings, {entry->indexCount, instances.Count, entry->firstIndex, 0u, static_cast<int32_t>(entry->vertexOffset)}, effectiveFlags, {}, material->GetGpuSceneMaterialIndex()};
            prepared.Geometry.indexType = entry->indexType;
            if (variantEntry)
                prepared.ServedVersion = variantEntry->MaterialVersion;
            Append(command, prepared, true, key.materialIndex, key.meshIndex, 1u, 0u);
            return;
        }

        if (!m_ScatterReady)
        {
            LogMeshDrawSkipDiagnostic(
                "color", "drawstream-pipeline-invalid", m_ViewId,
                key.materialIndex, key.meshIndex,
                false, false, 0ull, m_InstanceAddress,
                m_Services.m_Device ? m_Services.m_Device->GetCapabilities().supportsBufferDeviceAddress : false,
                m_Services.m_DrawStreamBuilder ? m_Services.m_DrawStreamBuilder->GetRangeCount() : 0u);
            return;
        }
        // The pass's own Color-table slice; the caller resolved both axes.
        // The representative material (key.material) binds the PSO.
        const Rendering::GPUDrawStreamBuilder::BatchDrawRange drawRange =
            m_Services.m_DrawStreamBuilder->FindBatchDrawRange(
                static_cast<uint32_t>(m_ViewId), m_SliceCascadeIndex,
                lookup.classKey, lookup.meshKey, m_Phase);
        if (!drawRange.IsValid() || !m_Services.m_Device)
        {
            LogMeshDrawSkipDiagnostic(
                "color", !m_Services.m_Device ? "device-null" : "draw-range-invalid", m_ViewId,
                key.materialIndex, key.meshIndex,
                true, drawRange.IsValid(), 0ull, m_InstanceAddress,
                m_Services.m_Device ? m_Services.m_Device->GetCapabilities().supportsBufferDeviceAddress : false,
                m_Services.m_DrawStreamBuilder->GetRangeCount());
            return;
        }
        // Shared indirection buffer: records carry arena-global
        // firstInstance, so one BDA serves every batch and slice.
        const uint64_t slotIndirectionBda =
            m_Services.m_DrawStreamBuilder->GetSharedIndirectionAddress();
        if (slotIndirectionBda == 0 || m_InstanceAddress == 0)
        {
            LogMeshDrawSkipDiagnostic(
                "color", slotIndirectionBda == 0 ? "indirection-bda-zero" : "instance-bda-zero",
                m_ViewId, key.materialIndex, key.meshIndex,
                true, true, slotIndirectionBda, m_InstanceAddress,
                m_Services.m_Device->GetCapabilities().supportsBufferDeviceAddress,
                m_Services.m_DrawStreamBuilder->GetRangeCount());
            return;
        }

        instanceConstants.indirectionAddr = slotIndirectionBda;
        instanceConstants.gpuInstancesAddr = m_InstanceAddress;
        instanceConstants.materialOverride = DrawStreamRangeMaterial(key, lookup);
        std::span<const std::byte> constantBytes(
            reinterpret_cast<const std::byte*>(&instanceConstants), sizeof(instanceConstants));

        Engine::Renderer::DrawBindings drawBindings{};
        drawBindings.PushConstants = constantBytes;

        const WorldBatchPreparation batch{key, material, entry, entryBindings, effectiveFlags,
                                          entityKeywords, drawRange, drawBindings, slotIndirectionBda};
        const Rendering::FrontFace baseWinding = m_Services.m_FrontFace;
        for (const auto& drawSegment : drawRange.Segments())
            PrepareSegment(batch, drawSegment.mirrored ? Rendering::FlipWinding(baseWinding) : baseWinding,
                           drawSegment.crossfading, drawSegment.segment);
    }

    bool HasCurrentMaskBindings(const WorldBatchPreparation& batch, const PreparedForwardDraw& prepared,
                                const Rendering::ShaderMeta& meta) const
    {
        return prepared.ServedVersion == batch.Material->GetVersion() &&
            batch.Key.colorClassId == batch.Key.materialIndex &&
            batch.Key.materialIndex == batch.Material->GetGpuSceneMaterialIndex() &&
            HasBoundIndexedMaskSets(meta, prepared.Bindings) &&
            HasPublishedReplayAlbedo(*batch.Material, m_Services.Textures(), prepared.Bindings, m_Context) &&
            m_Services.Materials().IsCurrentPackedMaterialRow(*batch.Material, BoundMaterialParams(m_Data->Inputs));
    }

    void PrepareSegment(const WorldBatchPreparation& batch, Rendering::FrontFace winding,
                        bool crossfading, const Rendering::GPUDrawStreamBuilder::BatchDrawSegment& segment)
    {
        const size_t commandOffset = segment.cmdByteOffset;
        const size_t countOffset = segment.countByteOffset;
        const uint32_t maxDrawCount = segment.maxDrawCount;
        if (crossfading)
            m_Services.m_DrawStreamBuilder->ReportImpostorTail(countOffset, Rendering::GPUDrawStreamBuilder::FadePass::Color, false);
        const Rendering::MaterialKeyword segmentKeywords =
            crossfading ? (batch.Keywords | Rendering::MaterialKeyword::LodCrossfade)
                        : batch.Keywords;
        const bool testsEqualCoverage =
            !crossfading && winding == m_Services.m_FrontFace &&
            m_Data->PrepassTestedHeads.Contains(
                MaskHeadId(batch.Key.materialIndex, batch.Key.meshIndex));
        const ColorDepthTest requestedDepthTest =
            testsEqualCoverage ? ColorDepthTest::EqualToPrepass : ColorDepthTest::Material;
        ColorDepthTest effectiveDepthTest = requestedDepthTest;
        auto variant = m_Services.m_MaterialSystem.Variants().PrepareColorVariant(
            *batch.Material, batch.VertexFlags, batch.Mesh->topology, segmentKeywords, winding,
            requestedDepthTest, m_Context);
        const bool exactTail = crossfading && variant.Pipeline.IsValid() && variant.Unit &&
                               variant.Unit->MaterialVersion == batch.Material->GetVersion();
        // A cold fade variant uses the head variant to preserve mesh coverage.
        if (!variant.Pipeline.IsValid() && crossfading)
        {
            effectiveDepthTest = ColorDepthTest::Material;
            variant = m_Services.m_MaterialSystem.Variants().PrepareColorVariant(
                *batch.Material, batch.VertexFlags, batch.Mesh->topology, batch.Keywords, winding,
                ColorDepthTest::Material, m_Context);
        }
        else if (!variant.Pipeline.IsValid() && testsEqualCoverage)
        {
            // Keep drawing with the nearer-or-equal variant while EqualToPrepass compiles.
            effectiveDepthTest = ColorDepthTest::Material;
            variant = m_Services.m_MaterialSystem.Variants().PrepareColorVariant(
                *batch.Material, batch.VertexFlags, batch.Mesh->topology, segmentKeywords, winding,
                ColorDepthTest::Material, m_Context);
        }
        const auto [pipeline, variantEntry, concreteId] = variant;
        if (!pipeline.IsValid())
        {
            LogMeshDrawSkipDiagnostic(
                "color", "color-pipeline-invalid", m_ViewId,
                batch.Key.materialIndex, batch.Key.meshIndex, true,
                false, batch.IndirectionAddress, m_InstanceAddress,
                m_Services.m_Device->GetCapabilities().supportsBufferDeviceAddress,
                m_Services.m_DrawStreamBuilder->GetRangeCount());
            return;
        }
        DynamicRasterState rasterState{};
        if (m_Services.m_Device)
        {
            const Rendering::CullModeFlags cullMode = batch.Material->IsDoubleSided()
                ? Rendering::CullModeFlags{Rendering::CullModeFlagBits::None}
                : m_Services.m_CullMode;
            rasterState = MakeDynamicRasterState(
                m_Services.m_Device->GetCapabilities(), cullMode, winding, batch.Mesh->topology,
                false, 0.0f, 0.0f, false, effectiveDepthTest == ColorDepthTest::EqualToPrepass, true);
        }
        DrawCommand command{};
        command.Bindings = batch.Bindings;
        command.UseIndirect = true;
        command.IndirectCommandBuffer = batch.Range.recordBuffer;
        command.IndirectCountBuffer = batch.Range.countBuffer;
        command.IndirectMeshTaskArgsBuffer = batch.Range.meshTaskArgsBuffer;
        command.IndirectMaxDrawCount = maxDrawCount;
        command.IndirectStride = 5u * sizeof(uint32_t);
        command.IndirectCommandOffset = commandOffset;
        command.IndirectCountOffset = countOffset;
        if (exactTail)
            m_Services.m_DrawStreamBuilder->ReportImpostorTail(countOffset, Rendering::GPUDrawStreamBuilder::FadePass::Color, true);
        PreparedDrawBindings seedBindings{};
        seedBindings.RasterState = rasterState;
        PreparedForwardDraw prepared{nullptr, seedBindings, batch.Geometry, {}, batch.VertexFlags, {}, batch.Material->GetGpuSceneMaterialIndex()};
        prepared.Geometry.indexType = batch.Mesh->indexType;
        if (variantEntry)
            prepared.ServedVersion = variantEntry->MaterialVersion;
        const auto* meta = variantEntry ? variantEntry->VariantMeta.get() : nullptr;
        static const bool indexedMeshletControl = Platform::EnvironmentSwitchEnabled("GE_STATIC_MESHLET_INDEXED_CONTROL", false);
        const bool tryStaticMeshlets = batch.Mesh->HasMeshlets && meta && !crossfading && !indexedMeshletControl;
        if (tryStaticMeshlets && batch.Material->GetAlphaMode() == MaterialAlphaMode::Opaque)
            PrepareStaticMeshlets(prepared, command, *batch.Material, *meta, concreteId, batch.VertexFlags,
                                  *m_Services.m_Device, m_Services.Materials().Binder(), m_Data->Inputs, m_Context,
                                  m_Data->MeshletHistory, m_Data->MeshletSampler, m_Data->MeshletRecover);
        if (!prepared.StaticMeshletBindings.Pipeline.IsValid())
        {
            auto preparedBindings = m_Services.Materials().Binder().PrepareMaterialForDraw(
                m_Data->Inputs, *batch.Material, pipeline,
                variantEntry ? variantEntry->VariantMeta.get() : nullptr, batch.Bindings, /*pipelineSetCount=*/0,
                variantEntry ? std::span<const Rendering::DescriptorSetLayoutId>(variantEntry->SetLayouts)
                             : std::span<const Rendering::DescriptorSetLayoutId>{});
            if (!preparedBindings.Pipeline.IsValid())
            {
                LogMeshDrawSkipDiagnostic(
                    "color", "material-bind-invalid", m_ViewId,
                    batch.Key.materialIndex, batch.Key.meshIndex,
                    true, true, batch.IndirectionAddress, m_InstanceAddress,
                    m_Services.m_Device->GetCapabilities().supportsBufferDeviceAddress,
                    m_Services.m_DrawStreamBuilder->GetRangeCount());
                return;
            }
            if (m_Services.m_Device)
                preparedBindings.RasterState = rasterState;
            prepared.Bindings = std::move(preparedBindings);
            if (tryStaticMeshlets)
                PrepareStaticMeshlets(prepared, command, *batch.Material, *meta, concreteId, batch.VertexFlags,
                                      *m_Services.m_Device, m_Services.Materials().Binder(), m_Data->Inputs, m_Context,
                                      m_Data->MeshletHistory, m_Data->MeshletSampler, m_Data->MeshletRecover);
        }
        if (m_Data->IndexedReplayProducer &&
            batch.Material->GetAlphaMode() == MaterialAlphaMode::Mask)
        {
            ++m_Data->IndexedReplayCandidates;
            const auto source = GetIndexedDepthDraw(command, prepared.Geometry);
            const auto vertexAlpha = StockMaskVertexAlpha(meta, false, crossfading);
            if (source && vertexAlpha && HasCurrentMaskBindings(batch, prepared, *meta))
            {
                const auto depthId = FindPreparedIndexedDepthPipeline(
                    *m_Data->IndexedReplayProducer, *source, *batch.Material, winding, *vertexAlpha, m_Context);
                Rendering::GraphicsPipelineDesc depth, color;
                auto& device = *m_Services.m_Device;
                const bool copied = depthId.IsValid() && device.CopyGraphicsPipeline(depthId, depth) &&
                                    device.CopyGraphicsPipeline(concreteId, color);
                if (copied)
                {
                    // IndexedReplayProducer requires a read-only depth attachment. Vulkan
                    // disables writes for that attachment even when the material template enables them.
                    color.DepthStencil.depthWriteEnable = false;
                }
                if (copied && MatchesIndexedDepthRaster(depth, color, *vertexAlpha) &&
                    MatchesIndexedDepthHexTiling(depth, color, {batch.Material->GetCacheData(), batch.Material->GetCacheSize()}))
                {
                    ++m_Data->IndexedReplayMatches;
                    const auto replay = MatchIndexedOwnerCompaction(*m_Data->IndexedReplayProducer, *source);
                    const auto equal = m_Services.Materials().Variants().PrepareIndexedDepthEqual(
                        *batch.Material, *meta, concreteId, color, m_Context.BuildCurrentFormatKey(),
                        CanSpecializeWhiteMaps(*batch.Material, m_Services.Textures(), color),
                        CanSpecializeWhiteMetalRough(*batch.Material,
                            m_Services.Textures().DefaultWhiteBindlessIndex(), *meta, color));
                    if (equal.Pipeline.IsValid())
                    {
                        prepared.Bindings.Pipeline = equal.Pipeline;
                        prepared.IndexedDepthEqual = true;
                        if (replay.MeshWorkAddress)
                        {
                            if (device.CopyGraphicsPipeline(equal.ConcreteId, color))
                                PrepareOrderedOwnerMesh(prepared, replay, command, *batch.Material, *meta, std::move(color),
                                    device, m_Services.Materials().Binder(), m_Data->Inputs, m_Context, batch.VertexFlags);
                        }
                        else
                            prepared.OwnerReplay = replay;
                    }
                }
            }
        }
        if (prepared.IndexedDepthEqual || prepared.OwnerMeshBindings.Pipeline.IsValid())
            prepared.StaticMeshletBindings = {};
        if (!prepared.IndexedDepthEqual && !crossfading &&
                 m_Phase == Rendering::GPUDrawStreamBuilder::SlicePhase::A &&
                 m_SliceCascadeIndex == Rendering::GPUDrawStreamBuilder::kCascadeIndexNone &&
                 m_Services.m_Device->GetCapabilities().prefersForwardShaderSpecialization &&
                 batch.Material->GetAlphaMode() == MaterialAlphaMode::Mask &&
                 StockMaskVertexAlpha(meta, false, false) && HasCurrentMaskBindings(batch, prepared, *meta))
        {
            Rendering::GraphicsPipelineDesc color;
            if (m_Services.m_Device->CopyGraphicsPipeline(concreteId, color) &&
                AcceptsOrdinaryWhiteMapOverride(*meta, color, batch.Key.materialIndex) &&
                CanSpecializeWhiteMaps(*batch.Material, m_Services.Textures(), color))
            {
                const bool whiteMetalRough = CanSpecializeWhiteMetalRough(
                    *batch.Material, m_Services.Textures().DefaultWhiteBindlessIndex(), *meta, color);
                auto& variants = m_Services.Materials().Variants();
                const auto format = m_Context.BuildCurrentFormatKey();
                auto white = variants.PrepareWhiteMapVariant(*batch.Material, concreteId, format, whiteMetalRough);
                if (whiteMetalRough && !white.IsValid())
                    white = variants.PrepareWhiteMapVariant(*batch.Material, concreteId, format);
                if (white.IsValid())
                    prepared.Bindings.Pipeline = white;
            }
        }
        Append(command, prepared, true, batch.Key.materialIndex, batch.Key.meshIndex,
               maxDrawCount, m_Services.m_DrawStreamBuilder->GetRangeCount());
    }

    void PrepareContributor(const DrawCommand& command)
    {
        if (!command.Material && (!command.InternedPipeline.IsValid() || !command.PipelineMeta))
            return;
        const ColorDepthTest depthTest =
            ContributorColorDepthTest(command, m_Data->HasDepthPrepass, m_Data->UsesShadowDebug);
        if (auto prepared = PrepareForwardDrawCommand(
                command, command.PipelineSetCount, m_Services, m_Data->Inputs, m_Services.m_FrontFace, m_Context,
                depthTest))
            Append(command, *prepared);
    }

    void PrepareEntities(bool blendPhase)
    {
        if (!m_HasEntityDraws)
            return;
        const std::span<const uint32_t> meshGroups = m_Services.MeshPoolGroupSpanForDraws();
        // Color-table slices key on the color class whatever their
        // cascade index: MaterialDependent keeps the depth-class remap
        // (a Shadow-table concern) out of the resolution.

        if (blendPhase && m_Services.m_Profile.IsCompat() && m_Scene)
        {
            struct OrderedInstance
            {
                const WorldDrawBuilder::BatchKey* Key;
                uint32_t IndexOffset;
                float Depth;
            };
            std::vector<OrderedInstance> ordered;
            const auto& camData = m_Services.m_ViewRegistry.ResolveCameraData(m_ViewId);
            const auto camera = Rendering::DeriveCameraData(camData,
                                                            m_Services.m_ViewRegistry.ResolveCameraRanges(m_ViewId));
            const auto& instances = m_Scene->GetInstances();
            for (const auto& key : m_EntityKeys)
            {
                if (!IsBlendedMaterial(key.material))
                    continue;
                const auto list = m_Services.m_CpuDrawStream.GetInstances(m_ViewId, key.materialIndex,
                                                                          key.meshIndex, CpuDrawStreamBuilder::InstanceSet::Camera);
                const auto indices = m_Services.m_CpuDrawStream.GetIndexList(m_ViewId);
                {
                    for (uint32_t instanceIndex = 0; instanceIndex < list.Count; ++instanceIndex)
                    {
                        const uint32_t instance = indices[list.First + instanceIndex];
                        if (instance >= instances.size())
                            continue;
                        const auto& center = instances[instance].boundingCenter;
                        const float depth = (center.x - camData.cameraPos.x) * camera.Forward.x +
                                            (center.y - camData.cameraPos.y) * camera.Forward.y +
                                            (center.z - camData.cameraPos.z) * camera.Forward.z;
                        ordered.push_back({&key, list.First + instanceIndex, depth});
                    }
                }
            }
            std::stable_sort(ordered.begin(), ordered.end(), [](const auto& a, const auto& b)
                             {
                    if (a.Depth != b.Depth) return a.Depth > b.Depth;
                    return a.IndexOffset < b.IndexOffset; });
            for (size_t instanceIndex = 0; instanceIndex < ordered.size();)
            {
                const auto& first = ordered[instanceIndex];
                CpuDrawStreamBuilder::InstanceList run{first.IndexOffset, 1};
                size_t next = instanceIndex + 1;
                // Coalesce only neighbours whose sorted order remains
                // identical to consecutive entries in the uploaded index list.
                while (next < ordered.size() && ordered[next].Key == first.Key &&
                       ordered[next].IndexOffset == run.First + run.Count)
                {
                    ++run.Count;
                    ++next;
                }
                PrepareEntityBatch(*first.Key, Lookup(*first.Key, meshGroups), &run);
                instanceIndex = next;
            }
            return;
        }
        if (meshGroups.empty())
        {
            for (const auto& key : m_EntityKeys)
                if (IsBlendedMaterial(key.material) == blendPhase)
                    PrepareEntityBatch(key, Lookup(key, meshGroups));
        }
        else
        {
            std::unordered_set<uint64_t> drawnGroups;
            drawnGroups.reserve(m_EntityKeys.size());
            for (const auto& key : m_EntityKeys)
            {
                if (IsBlendedMaterial(key.material) != blendPhase)
                    continue;
                const DrawStreamLookupKey lookup = Lookup(key, meshGroups);
                if (lookup.meshKey == Rendering::MeshPoolGroupPlan::kAbsentGroup)
                    continue; // dead mesh row — instances self-reject GPU-side
                const uint64_t drawKey =
                    (static_cast<uint64_t>(lookup.classKey) << 24) | lookup.meshKey;
                if (!drawnGroups.insert(drawKey).second)
                    continue;
                PrepareEntityBatch(key, lookup);
            }
        }
    }

    DrawStreamLookupKey Lookup(const WorldDrawBuilder::BatchKey& key,
                               std::span<const uint32_t> meshGroups) const
    {
        return ResolveDrawStreamLookupKey(
            key, m_SliceCascadeIndex,
            Rendering::MaterialDepthClass::MaterialDependent, meshGroups);
    }

    void PrepareContributors(bool blendPhase)
    {
        for (const auto& command : m_Data->Commands)
        {
            if (IsBlendedContributor(command) != blendPhase)
                continue;
            const bool isTransmissive =
                command.Material &&
                Rendering::HasKeyword(command.Material->GetVariantKey().materialKeywords,
                                      Rendering::MaterialKeyword::Transmission);
            if (m_Scope == WorldPassDrawScope::OpaqueOnly && isTransmissive)
                continue;
            if (m_Scope == WorldPassDrawScope::TransmissiveOnly && !isTransmissive)
                continue;
            PrepareContributor(command);
        }
    }

    RenderServices& m_Services;
    WorldPassData* m_Data;
    RenderGraph::RGPrepareContext& m_Context;
    Rendering::ViewId m_ViewId;
    Rendering::MaterialKeyword m_PassKeywords;
    ReliefDepthSource m_ReliefDepthSource;
    WorldPassDrawScope m_Scope;
    Rendering::GPUDrawStreamBuilder::SlicePhase m_Phase;
    uint8_t m_SliceCascadeIndex;
    RenderGraph::RGTexture m_PrepassDepth;
    Rendering::SamplerHandle m_PrepassDepthSampler;
    std::span<const WorldDrawBuilder::BatchKey> m_EntityKeys;
    Rendering::GPUScene* m_Scene = nullptr;
    uint64_t m_InstanceAddress = 0;
    uint64_t m_UploadedCompatListBytes = 0;
    bool m_HasEntityDraws = false;
    bool m_ScatterReady = false;
};

RenderServices::WorldPassRG RenderServices::AddWorldPassForView(
    Rendering::RenderGraph::RGFrame& frame, ViewId viewId,
    const WorldPassTargetsRG& targets, MaterialKeyword passKeywords, WorldPassDrawScope scope,
    uint8_t sliceCascadeIndex)
{
    return AddWorldPassImpl(frame, viewId, targets, passKeywords, scope,
                            Rendering::GPUDrawStreamBuilder::SlicePhase::A, sliceCascadeIndex);
}

RenderServices::WorldPassRG RenderServices::AddWorldColorRecoverPassForView(
    Rendering::RenderGraph::RGFrame& frame, ViewId viewId,
    const WorldPassTargetsRG& targets, MaterialKeyword passKeywords, WorldPassDrawScope scope)
{
    assert(targets.ExtraColorCount == 0 &&
           "the recover pass attaches the extra color targets of phase A; pass none to it");
    WorldPassTargetsRG recoverTargets = targets;
    if (const ViewFrameRG* phaseA = FindViewFrameRGFor(frame, viewId))
    {
        for (uint32_t i = 0; i < phaseA->WorldExtraColorCount; ++i)
        {
            const WorldPassTargetsRG::ExtraColorAttachment recover = RecoverExtraColor(phaseA->WorldExtraColor[i]);
            recoverTargets.AddExtraColor(recover.Location, recover.Texture, recover.Ops);
        }
    }
    return AddWorldPassImpl(frame, viewId, recoverTargets, passKeywords, scope,
                            Rendering::GPUDrawStreamBuilder::SlicePhase::B,
                            Rendering::GPUDrawStreamBuilder::kCascadeIndexNone);
}

namespace
{
// The first word of a world pass name's key in m_WorldPassNames: the slice in bits 8..15, the flags in bits 2..5 and
// the kind in bits 0..1. The fields do not overlap.
constexpr uint64_t kWorldPassNameSliceShift = 8;
constexpr uint64_t kWorldPassNameRecoverBit = 1u << 2;
constexpr uint64_t kWorldPassNameNonOccludingBit = 1u << 3;
constexpr uint64_t kWorldPassNameTransmissiveOnlyBit = 1u << 4;
constexpr uint64_t kWorldPassNameLateNonOccludingBit = 1u << 5;
// The second word of a forward pass name's key in m_ForwardPassNames: the pass or its color resolve.
constexpr uint64_t kForwardPassNameWord = 0;
constexpr uint64_t kForwardColorResolveNameWord = 1;
} // namespace

void RenderServices::BuildWorldPassName(std::string& name, const ViewDesc& view, const WorldPassNameVariant& variant)
{
    name = variant.IsTransmissiveOnly ? "Transmissive" : "";
    name += variant.Kind == WorldPassNameKind::DepthPrepass ? "DepthPrepass[" : "RenderEntities[";
    name += view.debugName && view.debugName[0] != '\0' ? view.debugName : "View";
    name += "#" + std::to_string(static_cast<uint32_t>(view.id)) + "]";
    if (variant.SliceCascadeIndex != Rendering::GPUDrawStreamBuilder::kCascadeIndexNone)
        name += ".Slice" + std::to_string(static_cast<uint32_t>(variant.SliceCascadeIndex));
    if (variant.IsRecover)
        name += "B";
    if (variant.IsNonOccluding)
        name += "NonOccluding";
    if (variant.IsLateNonOccluding)
        name += "LateNonOccluding";
    if (variant.Kind == WorldPassNameKind::ColorResolve)
        name += ".ColorResolve";
}

const std::string& RenderServices::WorldPassName(const ViewDesc& view, const WorldPassNameVariant& variant)
{
    static_assert(static_cast<uint64_t>(WorldPassNameKind::Count) <= kWorldPassNameRecoverBit,
                  "the key of a kept world pass name holds the WorldPassNameKind in bits 0..1: a fifth kind needs a "
                  "wider kind field, and the flags and the slice move up");
    const uint64_t key = (static_cast<uint64_t>(variant.SliceCascadeIndex) << kWorldPassNameSliceShift) |
                         (variant.IsRecover ? kWorldPassNameRecoverBit : 0u) |
                         (variant.IsNonOccluding ? kWorldPassNameNonOccludingBit : 0u) |
                         (variant.IsLateNonOccluding ? kWorldPassNameLateNonOccludingBit : 0u) |
                         (variant.IsTransmissiveOnly ? kWorldPassNameTransmissiveOnlyBit : 0u) |
                         static_cast<uint64_t>(variant.Kind);
    return m_WorldPassNames.GetOrBuild(view.id, {key, 0},
                                       [&view, &variant](std::string& name) { BuildWorldPassName(name, view, variant); });
}

namespace
{
// Writes "<passName>[<view>#<id>]" into the empty `name`.
void BuildForwardPassName(std::string& name, const ViewDesc& view, std::string_view passName)
{
    name = passName;
    name += "[";
    name += view.debugName && view.debugName[0] != '\0' ? view.debugName : "View";
    name += "#" + std::to_string(static_cast<uint32_t>(view.id)) + "]";
}
} // namespace

RenderServices::ForwardPassNames RenderServices::KeptForwardPassNames(const ViewDesc& view, std::string_view passName)
{
    const StringId passNameId = HashStringId(passName);
    const std::string& pass = m_ForwardPassNames.GetOrBuild(
        view.id, {passNameId, kForwardPassNameWord},
        [&view, passName](std::string& name) { BuildForwardPassName(name, view, passName); });
    const std::string& colorResolve = m_ForwardPassNames.GetOrBuild(
        view.id, {passNameId, kForwardColorResolveNameWord},
        [&pass](std::string& name) { name = pass + ".ColorResolve"; });
    return {pass, colorResolve};
}

void RenderServices::ReleaseWorldPassNames(ViewId viewId)
{
    m_WorldPassNames.EraseView(viewId);
    m_ForwardPassNames.EraseView(viewId);
}

RenderServices::WorldPassRG RenderServices::AddWorldPassImpl(
    Rendering::RenderGraph::RGFrame& frame, ViewId viewId,
    const WorldPassTargetsRG& targets, MaterialKeyword passKeywords, WorldPassDrawScope scope,
    Rendering::GPUDrawStreamBuilder::SlicePhase phase, uint8_t sliceCascadeIndex)
{
    GE_CPU_PROFILE_SCOPE("World.Declare.Pass");
    if (!Spine().BindWorldGeometry(frame))
        return {};

    namespace RenderGraph = Rendering::RenderGraph;

    // Phase B is the additive HZB "recover" pass: it LOADS the phase-A colour +
    // depth (never clears), does not arm WorldDeclared, and consumes phase-B
    // scatter ranges. Everything else (resources, keywords, resolve, shadows,
    // IBL) is identical to phase A so recovered geometry shades the same.
    const bool isRecover = (phase == Rendering::GPUDrawStreamBuilder::SlicePhase::B);

    float bandStart = 0.0f, bandEnd = 0.0f;
    int distanceMode = 0;
    if (GetDepthPixelationBandRange(viewId, bandStart, bandEnd, distanceMode))
        passKeywords |= Rendering::MaterialKeyword::DepthPixelationBand;

    WorldPassRG result{};

    const ViewDesc* view = nullptr;
    for (const auto& v : m_ViewRegistry.GetViews())
    {
        if (v.id == viewId)
        {
            view = &v;
            break;
        }
    }
    if (!view)
        return result;

    // The old activation predicate, evaluated at declaration: not declared =
    // not compiled. (The renderLayerMask/external-request term is the
    // slice-4 spine's job — calling this function IS the request.)
    const bool hasTargets = targets.Color.IsValid() || targets.Depth.IsValid();
    // The recover pass never activates just to clear (it always loads) — it only
    // runs when there is phase-B geometry to draw.
    const bool anyClearRequested =
        !isRecover && (view->targets.clearColor || view->targets.clearDepth ||
                       view->targets.clearStencil);
    // Phase B only recovers GPU-cullable entity batches. Explicit forward
    // contributors (terrain, grass, ocean, fog) are not part of the HZB
    // scatter and were already drawn in phase A; draining them here draws the
    // entire contributor a second time.
    const bool hasForwardContributors = !isRecover && HasForwardCommands(viewId);
    if (!hasTargets ||
        (!anyClearRequested && m_WorldDrawBuilder.GetBatchKeys(viewId).empty() &&
         !hasForwardContributors))
        return result;

    WorldPassNameVariant nameVariant{};
    nameVariant.IsRecover = isRecover;
    nameVariant.IsTransmissiveOnly = scope == WorldPassDrawScope::TransmissiveOnly;
    nameVariant.SliceCascadeIndex = sliceCascadeIndex;
    const std::string& passName = WorldPassName(*view, nameVariant);

    // Shadow array: CONSUME-only — the SAME resource id the cascade arm
    // imported and attached earlier this frame (contract order), so the Read
    // below chains from the depth writes. The world never CREATES the array:
    // ImportShadowMapArrayRG allocates ~Resolution²×cascades of D32 from the
    // pool, and a pipeline with no cascade producer (shadowless blueprint
    // with shadow-capable materials, keyword-less thumbnails) must not pay
    // that for an array nothing ever writes — with no producer this frame
    // the world binds the dummy, exactly like a keyword-less view.
    if (auto* virtualMaterials = GetFeature<VirtualMaterialRenderFeature>())
        virtualMaterials->DeclareForView(frame, viewId, *this);
    const bool wantsShadows =
        Rendering::HasKeyword(passKeywords, Rendering::MaterialKeyword::Shadows);
    auto& vfr = ViewFrameRGFor(frame, viewId);
    if (auto* waterRipples = GetFeature<Ocean::WaterRippleFeature>();
        waterRipples && !vfr.WaterRipplePoolData.Valid())
    {
        const auto& camData = m_ViewRegistry.ResolveCameraData(viewId);
        const bool hasEye = camData.Eye.X != 0.0 || camData.Eye.Y != 0.0 || camData.Eye.Z != 0.0;
        const Mathematics::Vector3 focusPosWS{
            hasEye ? static_cast<float>(camData.Eye.X) : camData.cameraPos.x,
            hasEye ? static_cast<float>(camData.Eye.Y) : camData.cameraPos.y,
            hasEye ? static_cast<float>(camData.Eye.Z) : camData.cameraPos.z};
        std::vector<Ocean::WaterRippleGpuBinding> rippleBindings;
        if (waterRipples->DeclareActivePoolsForWorldRG(
                frame, view->worldId, focusPosWS, ViewFrameRG::WaterRipplePoolGPU::kMaxWaterRipplePools, rippleBindings) &&
            !rippleBindings.empty())
        {
            auto poolUpload = frame.AllocUpload<ViewFrameRG::WaterRipplePoolGPU>();
            if (poolUpload.Valid())
            {
                const uint32_t count = static_cast<uint32_t>(std::min<size_t>(
                    rippleBindings.size(), ViewFrameRG::WaterRipplePoolGPU::kMaxWaterRipplePools));
                *poolUpload.Ptr = ViewFrameRG::WaterRipplePoolGPU{};
                poolUpload.Ptr->PoolCount[0] = count;
                vfr.WaterRipplePoolTextureCount = count;
                const bool useBindless = !m_Profile.IsCompat();
                for (uint32_t i = 0u; i < count; ++i)
                {
                    const auto& b = rippleBindings[i];
                    vfr.WaterRipplePoolTextures[i] = b.Texture;
                    auto& dst = poolUpload.Ptr->Pools[i];
                    dst.BoundsXZ = b.BoundsXZ;
                    dst.WaterParams = {
                        b.WaterParams.x,
                        b.InteractionHeightBand,
                        b.WaterParams.z,
                        b.WaterParams.w};
                    if (useBindless && b.Handle.IsValid())
                    {
                        const uint32_t bindlessIdx = m_Textures->GetBindlessIndex(b.Handle);
                        if (bindlessIdx != 0u)
                        {
                            dst.BindlessIndex = bindlessIdx;
                            dst.HasBindless = 1u;
                        }
                    }
                }
                vfr.WaterRipplePoolData = poolUpload;
            }
        }
    }
    const RenderGraph::RGTexture shadowArr =
        (wantsShadows && vfr.ShadowMapArray.IsValid()) ? vfr.ShadowMapArray : RenderGraph::RGTexture{};

    // MSM moments: dedup FALLBACK import (feature-owned physical). On MSM4
    // frames the producer node (ShadowMapNode) owns the import and
    // handle-dedup lands both sites on one id (RGFrame FindImport) — this arm
    // only creates the resource when the producer declared nothing this frame
    // (PCSS frames: nothing writes, so declared ShaderResource is truthful).
    // On producer frames the world's all-layer Sampled read below is the edge
    // that homogenizes written layers back to ShaderReadOnly.
    if (auto* feature = GetFeature<ShadowMapRenderFeature>();
        wantsShadows && feature && feature->IsInitialized() && !vfr.MsmMoments.IsValid())
    {
        if (auto momentsTex = feature->GetMsmMomentsTexture(viewId, frame); momentsTex.IsValid())
        {
            const auto& cfg = feature->GetConfig();
            const std::string momentsName =
                "MsmMoments.View" + std::to_string(static_cast<uint32_t>(viewId));
            vfr.MsmMoments = frame.ImportExternalTexture(
                momentsName.c_str(), momentsTex, Rendering::ResourceState::ShaderResource,
                Rendering::TextureFormat::R16G16B16A16_UNORM, 1, cfg.NumCascades);
        }
    }

    // IBL bake outputs: import the engine-shared cubes the keyword-IBL world draw
    // samples. Dedup-by-handle lands these on the SAME ids the IBLGen bake's writes
    // produced, so the setup-lambda Read below forms the bake->world
    // StorageWrite->Sampled edge and orders the bake before this view's world pass.
    // Imported here even on PCSS/keyword-less-IBL? No — only when IBL is requested,
    // mirroring the binding gate in BuildPassResourcesRG.
    if (Rendering::HasKeyword(passKeywords, Rendering::MaterialKeyword::IBL))
    {
        if (auto* ibl = GetFeature<ImageBasedLightingFeature>(); ibl && ibl->IsInitialized())
        {
            if (!vfr.IblIrradiance.IsValid())
            {
                vfr.IblIrradiance = frame.ImportExternalTexture(
                    "IBL_Irradiance", ibl->GetIrradianceCube(), Rendering::ResourceState::ShaderResource,
                    Rendering::TextureFormat::R16G16B16A16_FLOAT, 1,
                    ImageBasedLightingFeature::kNumCaptureFaces);
                vfr.IblPrefilter = frame.ImportExternalTexture(
                    "IBL_Prefilter", ibl->GetPrefilterCube(), Rendering::ResourceState::ShaderResource,
                    Rendering::TextureFormat::R16G16B16A16_FLOAT, ibl->GetPrefilterMipCount(),
                    ImageBasedLightingFeature::kNumCaptureFaces);
                vfr.IblBrdfLut = frame.ImportExternalTexture(
                    "IBL_BrdfLut", ibl->GetBrdfLut(), Rendering::ResourceState::ShaderResource,
                    Rendering::TextureFormat{}, 1, 1);
            }
            const auto* iblView = m_ViewRegistry.FindViewDesc(viewId);
            const uint64_t probeWorld = iblView && !ibl->IsLocalProbeCaptureView(viewId) ? iblView->worldId : 0;
            for (uint32_t i = 0; i < ImageBasedLightingFeature::kMaxLocalProbes; ++i)
            {
                if (vfr.IblLocalIrradiance[i].IsValid())
                    continue;
                const auto* capture = ibl->GetLocalProbeCapture(probeWorld, i);
                if (!capture || !capture->IsInitialized())
                    continue;
                vfr.IblLocalIrradiance[i] = frame.ImportExternalTexture(
                    ImageBasedLightingFeature::kLocalIrradianceNames[i], capture->GetIrradianceCube(),
                    Rendering::ResourceState::ShaderResource, Rendering::TextureFormat::R16G16B16A16_FLOAT,
                    1, ImageBasedLightingFeature::kNumCaptureFaces);
                vfr.IblLocalPrefilter[i] = frame.ImportExternalTexture(
                    ImageBasedLightingFeature::kLocalPrefilterNames[i], capture->GetPrefilterCube(),
                    Rendering::ResourceState::ShaderResource, Rendering::TextureFormat::R16G16B16A16_FLOAT,
                    capture->GetPrefilterMipCount(), ImageBasedLightingFeature::kNumCaptureFaces);
            }
        }
    }

    // Phase A arms the misorder tripwire (producers after this point derive
    // WAR). The recover pass LEGITIMATELY follows the phase-A raster, so it must
    // not arm it (and the phase-A pass already published the blackboard).
    if (!isRecover)
        vfr.WorldDeclared = true;
    // The recover pass pairs with the view's own opaque world pass and attaches its extra color targets.
    if (!isRecover && scope != WorldPassDrawScope::TransmissiveOnly &&
        sliceCascadeIndex == Rendering::GPUDrawStreamBuilder::kCascadeIndexNone)
    {
        vfr.WorldExtraColor = targets.ExtraColor;
        vfr.WorldExtraColorCount = targets.ExtraColorCount;
    }

    // Depth-clear suppression + read-only depth: the RenderGraph prepass is declared
    // only when it runs and always clears, so the old prepassWillExecute
    // dance collapses to the per-frame record. Texture IDENTITY, not a bool:
    // a prepass that ran on an override depth didn't write THIS depth, and
    // suppressing the clear would depth-test against stale content.
    const bool hasDepthPrepass = vfr.DepthPrepassDepth.IsValid() && targets.Depth.IsValid() &&
                                 vfr.DepthPrepassDepth.Id == targets.Depth.Id;
    // Recover always loads the phase-A depth (the phase-B depth recover already
    // wrote newly-revealed fragments into it) — never clears.
    //
    // The transmissive pass composites over an already-rasterized opaque scene and attaches that
    // scene's depth read-only: clearing it would both discard depth later passes still read and
    // leave the glass testing against a cleared buffer. Independent of the prepass, whose absence
    // would otherwise let the view's clearDepth through on a pass that only ever loads.
    const bool suppressDepthClear =
        hasDepthPrepass || isRecover || scope == WorldPassDrawScope::TransmissiveOnly;
    const bool needsClear = view->targets.clearColor ||
                            (view->targets.clearDepth && !suppressDepthClear) ||
                            view->targets.clearStencil;
    const auto entityBatchKeys = m_WorldDrawBuilder.GetBatchKeys(viewId);

    // The prepass wrote this view's opaque depth, Mask coverage included (its alpha-tested heads run
    // the colour pass's own cutoff), and the depth of every forward draw whose producer emitted its
    // head there (ForwardDrawDepth::Prepass, or PrepassNonOccluding through the non-occluding prepass
    // after DepthResolve), so the world pass only tests against it. A forward
    // draw that writes its own depth (ForwardDrawDepth::ColourPass) keeps it writable.
    const ViewRegistry::PerViewResources* forwardView = m_ViewRegistry.FindPerView(viewId);
    bool depthReadOnly =
        hasDepthPrepass && !(forwardView && forwardView->ForwardDrawsWritingDepth != 0u);
    // A Blend material that authors zWrite writes its own depth in this pass whenever blended
    // entities draw here (compatibility profile, drain fallback, order-independent blends). A
    // read-only attachment drops those writes, so later depth readers (a DepthResolve after
    // SortedTransparent) would see the backdrop behind the sprite instead.
    if (depthReadOnly &&
        std::any_of(entityBatchKeys.begin(), entityBatchKeys.end(),
                    [](const WorldDrawBuilder::BatchKey& key)
                    {
                        return key.material && key.material->GetAlphaMode() == MaterialAlphaMode::Blend &&
                               key.material->GetDepthWriteOverride().value_or(false);
                    }))
        depthReadOnly = false;
    // The transmissive pass never writes depth: glass composites over the lit opaque scene
    // and only depth-tests (ReadOnly) against the opaque depth — single-layer, order-independent.
    if (scope == WorldPassDrawScope::TransmissiveOnly)
        depthReadOnly = true;

    // A parallax material's colour draw reads the relief depth the prepass wrote, from the depth it
    // attaches read-only (ge_prepassDepth), and rebuilds the hit instead of marching again. The read is
    // declared only when such a draw is in view.
    const ReliefDepthSource reliefDepthSource = WorldPassReliefDepthSource(
        hasDepthPrepass, depthReadOnly && scope != WorldPassDrawScope::TransmissiveOnly,
        targets.Depth.IsValid() ? frame.Graph().ResourceDesc(targets.Depth.Id).SampleCount : 1u);
    const bool readsReliefDepth =
        (reliefDepthSource == ReliefDepthSource::PrepassReadable ||
         reliefDepthSource == ReliefDepthSource::PrepassReadableMultisample) &&
        std::any_of(entityBatchKeys.begin(), entityBatchKeys.end(),
                    [reliefDepthSource](const WorldDrawBuilder::BatchKey& key)
                    { return ColorDrawReadsPrepassReliefDepth(key, reliefDepthSource); });

    // Recover loads the phase-A colour (additive) — treat it as already
    // initialized so the attach below takes the Load branch, never Clear.
    const bool vrrActive = targets.RasterizationRateMap != nullptr && m_Device != nullptr &&
                           m_Device->GetCapabilities().supportsRasterizationRateMap;
    const bool colorAlreadyInit = !vrrActive && (isRecover || m_ViewRegistry.IsViewSkyBackdropScheduled(viewId));

    // MSAA resolve three-way, decided from declared descs (old: TryGetTextureDesc).
    bool canResolveColor = false;
    bool collapseToResolve = false;
    if (targets.Color.IsValid() && targets.Resolve.IsValid() &&
        targets.Resolve.Id != targets.Color.Id)
    {
        const auto& colorDesc = frame.Graph().ResourceDesc(targets.Color.Id);
        const auto& resolveDesc = frame.Graph().ResourceDesc(targets.Resolve.Id);
        if (resolveDesc.SampleCount == 1u)
        {
            if (colorDesc.SampleCount > 1u)
            {
                // A resolve target of another format is the wrong target for
                // this color: render to the MSAA color only rather than
                // resolve into it.
                if (Rendering::Passes::CanResolveMsaaColor(
                        static_cast<Rendering::TextureFormat>(colorDesc.Format), colorDesc.SampleCount,
                        static_cast<Rendering::TextureFormat>(resolveDesc.Format), resolveDesc.SampleCount))
                    canResolveColor = true;
                else
                {
                    static std::atomic<int> sFmtWarnBudget{8};
                    if (sFmtWarnBudget.fetch_sub(1, std::memory_order_relaxed) > 0)
                        Logger::Log::Warning(
                            "RenderServices WorldView.Color (RenderGraph): skipping MSAA resolve -- "
                            "color fmt {} vs resolve fmt {}",
                            colorDesc.Format, resolveDesc.Format);
                }
            }
            else if (targets.ResolveFromPipeline)
            {
                // MSAA off: render straight into the pipeline's resolve target
                // so the post-FX chain never samples an uninitialized texture.
                collapseToResolve = true;
            }
        }
    }
    result.EffectiveColor = (canResolveColor || collapseToResolve) ? targets.Resolve
                                                                   : targets.Color;

    // Viewport snapshot at declaration (old: exec-time GetTextureSize).
    uint32_t viewportW = 0;
    uint32_t viewportH = 0;
    if (vrrActive)
    {
        viewportW = std::max(1u, targets.RasterizationRateMap->ScreenWidth());
        viewportH = std::max(1u, targets.RasterizationRateMap->ScreenHeight());
    }
    else
    {
        const RenderGraph::RGTexture vpTex = targets.Resolve.IsValid() ? targets.Resolve : targets.Color;
        if (vpTex.IsValid())
        {
            const auto& d = frame.Graph().ResourceDesc(vpTex.Id);
            viewportW = d.Width;
            viewportH = d.Height;
        }
    }
    // Publish the view's render-target height for the SSE-budget LOD scale
    // (read at next frame's scatter registration; see PerViewResources).
    if (viewportH != 0u)
        m_ViewRegistry.PerView(viewId).WorldViewportHeight = viewportH;
    // Sample count of the world pass's color attachment; 0 until the view's first world pass.
    // RecordPausedViewWarmKeys reads it as "the view drew".
    if (targets.Color.IsValid())
        m_ViewRegistry.PerView(viewId).WorldColorSampleCount =
            frame.Graph().ResourceDesc(targets.Color.Id).SampleCount;
    // And the formats it draws with, for the forward producers and the scene warm that request a
    // pipeline's build at the next frame (PerViewResources::WorldColorFormatKey).
    if (!isRecover && scope == WorldPassDrawScope::All)
    {
        if (const std::optional<Rendering::PipelineFormatKey> fk =
                WorldColorFormatKey(frame, targets, collapseToResolve))
            m_ViewRegistry.PerView(viewId).WorldColorFormatKey = *fk;
        m_ViewRegistry.PerView(viewId).WorldReliefDepthSource = reliefDepthSource;
    }

    // Camera UBO: upload-ring alloc written NOW. Clear-only frames still get
    // valid camera data — the old arm wrote before its draw guard for the
    // same reason. Raster domain: TAA views rasterize with the jittered
    // projection (no-op when TAA is off).
    auto cam = frame.AllocUpload<CameraData>();
    if (cam.Valid())
        *cam.Ptr = m_ViewRegistry.ResolveJitteredCameraData(viewId, frame.FrameIndex(),
                                                            viewportW, viewportH);

    const ResolvedShadowSettings& worldShadowSettings = GetWorldShadowSettings(view->worldId);
    // The ray-traced mask (DirectionalShadowMode::RayTraced) replaces the directional shadow
    // factor's source for opaque world passes. It reads single-sample prepass-written depth only:
    // without a prepass the depth is unwritten until the world pass itself rasterizes, and the
    // mask would trace clears. It unprojects with the same jittered camera the prepass rasterized
    // with (exact reconstruction under TAA; no-op when TAA is off).
    if (m_RTShadowMask)
        passKeywords = m_RTShadowMask->ContributeWorldPass(
            *this, frame, viewId, targets.DepthResolved.IsValid() ? targets.DepthResolved : targets.Depth,
            cam.Valid() ? cam.Ptr : nullptr, !isRecover && vfr.DepthPrepassDepth.IsValid(),
            scope == WorldPassDrawScope::TransmissiveOnly, vfr.RTShadowMask, passKeywords);

    const ScreenSpaceShadowView contactView{
        static_cast<uint32_t>(viewId), view->worldId,
        targets.OccluderDepthResolved.IsValid() ? targets.OccluderDepthResolved
        : targets.DepthResolved.IsValid()       ? targets.DepthResolved
                                                : targets.Depth,
        cam.Valid() ? cam.Ptr : nullptr, worldShadowSettings,
        !isRecover && vfr.DepthPrepassDepth.IsValid(),
        scope == WorldPassDrawScope::TransmissiveOnly, vfr.RTShadowMask.IsValid()};
    passKeywords = ContributeScreenSpaceShadows(
        *this, frame, contactView, m_ScreenSpaceShadows, vfr.ScreenSpaceShadowMask, passKeywords);
    passKeywords = ContributeDistanceFieldShadows(
        *this, frame, contactView, vfr.ScreenSpaceShadowMask, vfr.WdfLocalShadowMask,
        vfr.WdfLocalShadowPackedIndices, passKeywords);
    passKeywords = ContributeVirtualShadows(vfr.VirtualShadows, passKeywords);
    passKeywords = ContributeVirtualMaterials(vfr.VirtualMaterials, passKeywords);
    const ViewLetterbox letterbox = m_ViewRegistry.GetViewLetterbox(viewId);
    // The sun mask resolves the virtual page lookup per prepass receiver, from the depth and the
    // jittered camera the prepass rasterized with, like the ray-traced mask above.
    const VirtualShadowSunMaskView sunMaskView{
        static_cast<uint32_t>(viewId), view->worldId,
        targets.DepthResolved.IsValid() ? targets.DepthResolved : targets.Depth,
        cam.Valid() ? cam.Ptr : nullptr, letterbox, !isRecover && vfr.DepthPrepassDepth.IsValid(),
        scope == WorldPassDrawScope::TransmissiveOnly};
    passKeywords = ContributeVirtualShadowSunMask(*this, frame, sunMaskView, vfr.VirtualShadows, passKeywords);

    // MaterialKeyword::LodCrossfade is deliberately NOT set here. It is a
    // per-SEGMENT property (BatchDrawRange::Segments) selected by the entity
    // recorders for tail draws only, because the dither's `discard` forfeits
    // early-Z on every draw it is compiled into and only tail records carry a
    // fade code. Setting it view-wide would put that discard into every head
    // draw and every forward contributor — terrain, grass and ocean take the
    // full GetWorldPassKeywords set and have no mesh LOD chain to fade. The
    // depth prepass reaches the same conclusion independently: its entity heads
    // start from kEntityDepthPassKeywords and add LodCrossfade per tail segment
    // (DepthDrawRecorder), so its dither and this pass's are the same test on
    // the same records.

    // Keep the recorded keywords current in both arms: the depth-pass keyword
    // narrowing reads them, and so does the blueprint-raced fallback in
    // ResolveWorldPassKeywordsForPrewarm. External callers (thumbnails) pass
    // None, which leaves the recorded value unchanged.
    if (passKeywords != Rendering::MaterialKeyword::None)
        m_ViewRegistry.PerView(viewId).WorldPassKeywords = passKeywords;
    if (!isRecover && scope == WorldPassDrawScope::All)
        m_ViewRegistry.PerView(viewId).DeclaredWorldPassKeywords = passKeywords;

    const auto* shadowFeature = GetFeature<ShadowMapRenderFeature>();
    // Shadow diagnostics can return a color before applying the ordinary alpha cutoff.
    const bool usesShadowDebug = shadowFeature && shadowFeature->GetDebugMode() != ShadowDebugMode::Off;

    // Asked here, before either pass records. This depth is the prepass's own (hasDepthPrepass), and the
    // prepass records with its formats and the entity depth keywords.
    FlatSet<uint64_t> prepassTestedHeads;
    if (hasDepthPrepass && !isRecover && scope != WorldPassDrawScope::TransmissiveOnly && !usesShadowDebug)
    {
        const RenderGraph::RGResourceDesc& depthDesc = frame.Graph().ResourceDesc(targets.Depth.Id);
        if (const std::optional<Rendering::PipelineFormatKey> prepassFormats = CameraPrepassFormatKey(
                static_cast<Rendering::TextureFormat>(depthDesc.Format), depthDesc.SampleCount))
            prepassTestedHeads = MaskHeadsTestingPrepassCoverage(
                entityBatchKeys, reliefDepthSource, GetMeshGPURegistry(), m_MaterialSystem.Variants(),
                *prepassFormats, m_FrontFace);
    }

    // Coverage census (GE_PROP_CENSUS; throttled). Declaration-time: extraction
    // is complete and this pass's scatter snapshot was captured from the same
    // CPU instance state. Skipped for the recover/transmissive re-entries so
    // each view logs once.
    if (PropCensusEnabled() && !isRecover && scope == WorldPassDrawScope::All &&
        cam.Valid() && m_Device != nullptr && (m_Device->GetFrameIndex() % 120u) == 0u)
    {
        if (const Rendering::GPUScene* censusScene = GetGPUScene())
            LogPropCoverageCensus(*censusScene, *cam.Ptr, static_cast<uint32_t>(viewId),
                                  viewportW, viewportH, WorldKeyForView(viewId));
    }

    // Planar-reflection winding fix: a mirror-matrix view flips triangle winding,
    // so flip the viewport Y to re-invert it (front face stays correct). See
    // SetViewWorldPassFlipY. The sampler flips V to compensate the image flip.
    const bool flipViewportY = m_ViewRegistry.GetViewWorldPassFlipY(viewId);

    ResolvedPassResources resources =
        BuildPassResourcesRG(frame, viewId, passKeywords, &targets, cam.Buffer, cam.Offset);
    const DDGIProbeFeature::GatherReadsRG ddgiReads =
        ImportDdgiGatherReads(frame, GetFeature<DDGIProbeFeature>(), passKeywords);
    // ge_prepassDepth is the depth attachment itself, which a multisampled view allocates per frame:
    // resolved to its physical texture at record time, below.
    const RenderGraph::RGTexture prepassDepth = readsReliefDepth ? targets.Depth : RenderGraph::RGTexture{};
    const SamplerHandle prepassDepthSampler = m_Textures->GetSampler(Rendering::SamplerPreset::PointClamp);

    // Snapshot the view's forward-contributor commands AT DECLARATION: the
    // stream is per view and REPLACED by every emit, so a second pass declared
    // on the same view this frame (a probe's next cube face) would otherwise
    // hand this pass the later face's commands at exec.
    // Explicit contributors do not participate in the phase-B HZB recovery
    // stream — they were already drawn in phase A, so the recover pass takes
    // an empty list rather than drawing each contributor twice.
    std::span<const DrawCommand> forwardSnapshot;
    if (phase != Rendering::GPUDrawStreamBuilder::SlicePhase::B)
    {
        const std::span<const DrawCommand> emitted = GetForwardCommands(viewId);
        forwardSnapshot = CaptureForwardCommands(frame, emitted);
    }

    auto* data = frame.AllocatePassData<WorldPassData>();
    data->PrepassTestedHeads = std::move(prepassTestedHeads);
    data->HasDepthPrepass = hasDepthPrepass && !isRecover && scope != WorldPassDrawScope::TransmissiveOnly;
    data->UsesShadowDebug = usesShadowDebug;
    if (m_Device && m_Device->GetCapabilities().supportsTemporalMeshlets && hasDepthPrepass &&
        !flipViewportY && !letterbox.active && GetGPUScene() && scope != WorldPassDrawScope::TransmissiveOnly &&
        sliceCascadeIndex == GPUDrawStreamBuilder::kCascadeIndexNone)
    {
        if (!isRecover && !targets.HasMeshletOccluderDepth)
        {
            if (auto* history = GetFeature<StaticMeshletHistory>()) history->SkipView(viewId);
        }
        else if (!isRecover && !vfr.MeshletReplay)
        {
            vfr.MeshletReplay = EnsureFeature<StaticMeshletHistory>().Begin(frame, viewId,
                m_ViewRegistry.ResolveCameraData(viewId), viewportW, viewportH,
                GetMeshGPURegistry().GetContentRevision(), GetGPUScene()->GetReleasedSlotCount());
            data->MeshletHistory = vfr.MeshletReplay;
            if (vfr.MeshletReplay)
                vfr.MeshletReplay->RecoverEarlyDraws = [data, this](PassBindingContext& pass)
                {
                    for (const auto& draw : data->Draws)
                    {
                        const auto& prepared = draw.Prepared;
                        if (!prepared.LateMeshletBindings.Pipeline.IsValid()) continue;
                        Materials().Binder().BindPreparedForDraw(pass, prepared.LateMeshletBindings,
                            std::as_bytes(std::span{&prepared.TemporalConstants, 1u}));
                        if (draw.Command.IndirectMeshTaskArgsBuffer.IsValid() &&
                            m_Device && m_Device->GetCapabilities().supportsIndirectMeshTasks)
                            pass.Cmd->DrawMeshTasksIndirect(draw.Command.IndirectMeshTaskArgsBuffer,
                                                            draw.Command.IndirectCountOffset * 4u);
                        else
                            pass.Cmd->DrawMeshTasks(draw.Command.IndirectMaxDrawCount);
                    }
                };
        }
        else if (isRecover && vfr.MeshletReplay && targets.MeshletHZB.IsValid())
        {
            const auto& extent = frame.Graph().ResourceDesc(targets.MeshletHZB.Id);
            // A whole-number tile ratio preserves the viewport-to-depth texel mapping.
            // Rounded edge tiles require the original viewport extent in the shader.
            if (extent.Width && extent.Height && viewportW % extent.Width == 0 &&
                viewportH % extent.Height == 0 && viewportW / extent.Width == viewportH / extent.Height)
            {
                data->MeshletHistory = vfr.MeshletReplay;
                data->MeshletRecover = true;
                vfr.MeshletReplay->Pyramid = targets.MeshletHZB;
            }
        }
        data->MeshletSampler = prepassDepthSampler;
    }
    data->Inputs.View = viewId;
    data->Inputs.PassKeywords = passKeywords;
    data->Inputs.PassInstanceIndex = WorldPassInstanceIndex(sliceCascadeIndex, phase);
    data->Inputs.PassResources = std::move(resources);
    data->Commands = forwardSnapshot;
    data->BaseTextureCount = data->Inputs.PassResources.Textures.Size();
    data->VolumetricFog = HasKeyword(passKeywords, MaterialKeyword::VolumetricFog)
                              ? targets.VolumetricFog : RenderGraph::RGTexture{};
    data->FogSampler = m_Textures->GetSampler(Rendering::SamplerPreset::LinearClamp);

    const bool reuseIndexedDepth = !isRecover && scope != WorldPassDrawScope::TransmissiveOnly &&
        !usesShadowDebug && IndexedDepthReuseEnabled(*m_Device);
    result.Pass = frame.AddPass(
        passName.c_str(), Rendering::PassPhase::kWorldRender,
        [&](RenderGraph::RGPassBuilder& p)
        {
            // A2.4-P0-R: the world/forward+ exec is self-contained — it sets its
            // own viewport/scissor and binds per draw (CONC-F13), so its interior
            // may record into a worker secondary under GE_PARALLEL_RECORD.
            p.RecordInSecondary();
            if (data->MeshletHistory)
            {
                p.Read(data->MeshletHistory->Previous, RenderGraph::RGBufferRead::MeshStorage);
                if (data->MeshletRecover)
                {
                    p.Read(data->MeshletHistory->Pyramid, RenderGraph::RGTextureRead::SampledMesh);
                    p.Write(data->MeshletHistory->Current, RenderGraph::RGBufferWrite::MeshStorage);
                    p.Write(data->MeshletHistory->Statistics, RenderGraph::RGBufferWrite::MeshStorage);
                }
            }
            if (reuseIndexedDepth && depthReadOnly && vfr.IndexedReplayProducer)
                ReadIndexedOwnerCompaction(p, *vfr.IndexedReplayProducer);
            // Slice-3 contract reads. SkinPaletteAtlas is the compute→VS
            // barrier (the VS binds it descriptor-direct, so only this
            // declared read orders skinning). DrawStreamOrdering is the
            // bucketer's ordering proxy: the Read must be recorded AFTER its
            // Write or the edge derives WAR and draws consume frame N−1 slots.
            if (m_FrameRG.For.IsFor(frame) && m_FrameRG.SkinPaletteAtlas.IsValid())
                p.Read(m_FrameRG.SkinPaletteAtlas);
            else if (m_GPUAnimDataStore.GetInstanceCount() != 0)
                Logger::Log::Error(
                    "[RenderGraph] AddWorldPassForView(view {}): skinned instances pending but no "
                    "SkinPaletteAtlas value is published — declare "
                    "ScheduleGpuSkinningAndRetarget(frame) BEFORE the world pass",
                    viewId);
            if (m_FrameRG.For.IsFor(frame) && m_FrameRG.DrawStreamOrdering.IsValid())
                p.Read(m_FrameRG.DrawStreamOrdering, RenderGraph::RGBufferRead::Indirect);
            else if (m_DrawStreamBuilder && m_DrawStreamBuilder->GetPendingSliceCount() != 0)
                Logger::Log::Error(
                    "[RenderGraph] AddWorldPassForView(view {}): buckets are registered but no "
                    "DrawStreamOrdering value is published — declare "
                    "ScheduleWorldBucketerDispatches(frame) BEFORE the world pass",
                    viewId);

            if (shadowArr.IsValid())
                p.Read(shadowArr, RenderGraph::RGTextureRead::Sampled);
            // PCSS min/max pyramid: the same compute->fragment edge as the RT
            // mask below, and even more load-bearing — the PCSS early-out reads
            // the pyramid through a BINDLESS index, so there is no by-name
            // binding here at all and this read is the ONLY thing ordering the
            // reduction dispatches before the draw that samples them. Whole
            // resource (every mip, every cascade layer): the early-out picks its
            // level per pixel. The pyramid is GENERAL-resident, so the barrier
            // is a memory dependency, not a layout change.
            if (wantsShadows && vfr.ShadowPcssPyramid.IsValid())
                p.Read(vfr.ShadowPcssPyramid, RenderGraph::RGTextureRead::Sampled);
            // Glass transmittance cascade: declare the sampled read so the RG inserts
            // the RenderTarget->ShaderRead transition + orders the tint cascade writes
            // before this world sample (the binding alone forms no producer->consumer edge).
            if (vfr.TransmittanceShadowArray.IsValid())
                p.Read(vfr.TransmittanceShadowArray, RenderGraph::RGTextureRead::Sampled);
            if (wantsShadows && vfr.MsmMoments.IsValid())
                p.Read(vfr.MsmMoments, RenderGraph::RGTextureRead::Sampled);
            // RT shadow-mask: the declared read forms the compute->fragment
            // (StorageWrite->Sampled) edge that orders the ray-query mask pass
            // before this draw — the by-name binding alone forms no edge.
            if (vfr.RTShadowMask.IsValid())
                p.Read(vfr.RTShadowMask, RenderGraph::RGTextureRead::Sampled);
            if (vfr.ScreenSpaceShadowMask.IsValid())
                p.Read(vfr.ScreenSpaceShadowMask, RenderGraph::RGTextureRead::Sampled);
            if (vfr.WdfLocalShadowMask.IsValid())
                p.Read(vfr.WdfLocalShadowMask, RenderGraph::RGTextureRead::Sampled);
            if (HasKeyword(passKeywords, MaterialKeyword::VirtualShadowMaps))
                ReadVirtualShadowInputs(p, vfr.VirtualShadows, passKeywords);
            if (HasKeyword(passKeywords, MaterialKeyword::VirtualMaterialTextures))
                ReadVirtualMaterialInputs(p, vfr.VirtualMaterials, passKeywords);
            if (vfr.AreaShadowMap.IsValid())
                p.Read(vfr.AreaShadowMap, RenderGraph::RGTextureRead::Sampled);
            if (vfr.SpotShadowMap.IsValid())
                p.Read(vfr.SpotShadowMap, RenderGraph::RGTextureRead::Sampled);
            if (vfr.PointShadowMap.IsValid())
                p.Read(vfr.PointShadowMap, RenderGraph::RGTextureRead::Sampled);
            if (vfr.CloudShadowMap.IsValid())
                p.Read(vfr.CloudShadowMap, RenderGraph::RGTextureRead::Sampled);
            // IBL bake -> world edge: these Reads land on the same ids the IBLGen
            // bake's StorageWrites produced (dedup-by-handle), inserting the
            // StorageWrite->Sampled barrier and ordering the bake before this draw.
            if (vfr.IblIrradiance.IsValid())
                p.Read(vfr.IblIrradiance, RenderGraph::RGTextureRead::Sampled);
            if (vfr.IblPrefilter.IsValid())
                p.Read(vfr.IblPrefilter, RenderGraph::RGTextureRead::Sampled);
            for (uint32_t i = 0; i < ImageBasedLightingFeature::kMaxLocalProbes; ++i)
            {
                if (vfr.IblLocalIrradiance[i].IsValid())
                    p.Read(vfr.IblLocalIrradiance[i], RenderGraph::RGTextureRead::Sampled);
                if (vfr.IblLocalPrefilter[i].IsValid())
                    p.Read(vfr.IblLocalPrefilter[i], RenderGraph::RGTextureRead::Sampled);
            }
            if (vfr.IblBrdfLut.IsValid())
                p.Read(vfr.IblBrdfLut, RenderGraph::RGTextureRead::Sampled);
            for (uint32_t i = 0u; i < vfr.WaterRipplePoolTextureCount; ++i)
            {
                if (vfr.WaterRipplePoolTextures[i].IsValid())
                    p.Read(vfr.WaterRipplePoolTextures[i], RenderGraph::RGTextureRead::Sampled);
            }
            if (vfr.RainWindowFieldTex.IsValid())
                p.Read(vfr.RainWindowFieldTex, RenderGraph::RGTextureRead::Sampled);
            if (vfr.SnowTrackFieldTex.IsValid())
                p.Read(vfr.SnowTrackFieldTex, RenderGraph::RGTextureRead::SampledVertex);
            if (vfr.RuntimeVirtualTextureCache.IsValid())
                p.Read(vfr.RuntimeVirtualTextureCache, RenderGraph::RGTextureRead::Sampled);
            // ge_gtao samples the AO node's storage-written output: this read is
            // the compute->fragment RAW edge AND the General->ShaderReadOnly
            // transition that matches the descriptor's SHADER_READ_ONLY claim
            // (VUID-vkCmdDraw-None-09600 fired every frame without it — the
            // by-name binding alone forms no edge). Gated exactly like the
            // ge_gtao binding in BuildPassResourcesRG.
            if (targets.GTAO.IsValid() && HasKeyword(passKeywords, MaterialKeyword::GTAO))
                p.Read(targets.GTAO, RenderGraph::RGTextureRead::Sampled);
            // The DDGI fragment samples use the textures written by the resolve compute passes.
            if (targets.DDGIResolveLobes.IsValid() &&
                targets.DDGIResolveIrradiance.IsValid() && targets.DDGIResolveGatherNormal.IsValid() &&
                HasKeyword(passKeywords, MaterialKeyword::DDGI))
            {
                p.Read(targets.DDGIResolveLobes, RenderGraph::RGTextureRead::Sampled);
                p.Read(targets.DDGIResolveIrradiance, RenderGraph::RGTextureRead::Sampled);
                p.Read(targets.DDGIResolveGatherNormal, RenderGraph::RGTextureRead::Sampled);
            }
            DeclareDdgiGatherReads(p, ddgiReads);
            // ge_sceneColor samples the transmission grab: the read is the
            // copy->draw RAW edge the grab's contract requires (SceneColorGrab.h)
            // — without it ordering rides only the scheduler's declaration-order
            // tie-break. Gated exactly like the ge_sceneColor binding.
            if (targets.SceneGrab.IsValid() &&
                HasKeyword(passKeywords, MaterialKeyword::SceneColorGrab))
                p.Read(targets.SceneGrab, RenderGraph::RGTextureRead::Sampled);
            // Producer-emitted forward draws that sample render-graph textures
            // descriptor-direct registered their imports at emit time
            // (EmitForwardSampledRead — ocean cascades in probe-face captures).
            // Declaring them here orders the writing sim before this draw and
            // restores ShaderReadOnly; without it the draw samples the sim's
            // Storage-state output (the export batch only lands at end of
            // frame). SampledVertex: emitted draws can displace vertices. The
            // stamp check matches the emit's import frame (RGTexture ids are
            // frame-local; a foreign frame must not consume them).
            {
                const auto& pvRes = m_ViewRegistry.PerView(viewId);
                if (pvRes.ForwardSampledFor.IsFor(frame))
                {
                    for (const auto& texture : pvRes.ForwardSampledRG)
                    {
                        if (texture.IsValid())
                            p.Read(texture, RenderGraph::RGTextureRead::SampledVertex);
                    }
                }
                // Buffers a GPU-driven node reads as indirect args / index /
                // vertex-stage SSBOs (CBT terrain, terrain grass). Each carries
                // its access so the arg buffer gets an Indirect edge (not
                // Storage), ordering the producing compute pass before the draw,
                // and its own import frame, since nodes emit from the frame they
                // declare in.
                for (const auto& bufferRead : pvRes.ForwardSampledBufferRG)
                {
                    if (bufferRead.For.IsFor(frame) && bufferRead.Buffer.IsValid())
                        p.Read(bufferRead.Buffer, bufferRead.Access);
                }
            }
            // ge_sceneDepth samples the resolved depth when it is a DISTINCT
            // texture — that read needs its own edge (the AttachDepth below
            // covers only targets.Depth).
            if (targets.DepthResolved.IsValid() && targets.DepthResolved.Id != targets.Depth.Id)
                p.Read(targets.DepthResolved, RenderGraph::RGTextureRead::Sampled);
            // ge_prepassDepth samples the depth attachment itself, attached read-only: the sampled read
            // and the read-only attach meet in the DepthReadOnly layout, and the read orders the
            // fragment stage after the prepass's write.
            if (readsReliefDepth)
                p.Read(targets.Depth, RenderGraph::RGTextureRead::Sampled);
            // Precise pipeline-buffer reads (the old arm's blanket
            // ReadBuffer-over-everything): only Graph-valid entries — the
            // device-local pool imports (ClusterBuffer, LightIndexBuffer)
            // whose compute writers must order before this pass. Upload
            // allocs are host-coherent and get no edge.
            if (auto* instance = m_FrameOrchestrator.PipelineInstanceForFrame(frame))
            {
                if (const auto* fr = instance->FrameResourcesFor(&frame))
                {
                    fr->ForEachBufferBinding(
                        viewId,
                        [&p](StringId nameId, const Pipeline::PipelineBufferBindingRG& b)
                        {
                            if (b.Graph.IsValid())
                            {
                                constexpr StringId kHeightFogParams =
                                    HashStringId(Pipeline::Names::Res::HeightFogParams);
                                p.Read(b.Graph, nameId == kHeightFogParams ? RenderGraph::RGBufferRead::Uniform
                                                                           : RenderGraph::RGBufferRead::Storage);
                            }
                        });
                }
            }
            // Local shadow data UBOs are upload-ring allocs (host-coherent): no
            // declaration needed.

            if (targets.Color.IsValid())
            {
                RenderGraph::RGAttachmentOps col{};
                if (vrrActive)
                {
                    col.Load = RenderGraph::RGLoadOp::Clear;
                    col.Clear.Color = ColorLinear{0.0f, 0.0f, 0.0f, 0.0f};
                }
                else if (view->targets.clearColor && !colorAlreadyInit &&
                         scope != WorldPassDrawScope::TransmissiveOnly)
                {
                    col.Load = RenderGraph::RGLoadOp::Clear;
                    col.Clear.Color = view->targets.clearColorValue;
                }
                else
                {
                    col.Load = RenderGraph::RGLoadOp::Load;
                }
                col.Store = RenderGraph::RGStoreOp::Store;

                if (collapseToResolve)
                    p.AttachColor(0, targets.Resolve, col, targets.ColorRange);
                else
                    p.AttachColor(0, targets.Color, col, targets.ColorRange);
            }
            // Feature-owned MRT slices, attached verbatim: formats, clears and
            // locations belong to the contributing provider.
            AttachExtraColors(p, targets);
            AttachVrsTargets(p, m_Device, targets);
            DeclareForwardFogReads(p, targets, passKeywords);
            if (targets.Depth.IsValid())
            {
                RenderGraph::RGAttachmentOps dops{};
                const bool clearDepthNow =
                    vrrActive || (needsClear && view->targets.clearDepth && !suppressDepthClear);
                dops.Load = clearDepthNow ? RenderGraph::RGLoadOp::Clear : RenderGraph::RGLoadOp::Load;
                dops.Store = RenderGraph::RGStoreOp::Store;
                if (clearDepthNow)
                    dops.Clear.Depth = vrrActive ? Rendering::ReverseZ::kClearFar : view->targets.clearDepthValue;
                // No stencil clear plumbing: D32 depth targets carry no stencil
                // aspect. The recorder derives the stencil ops from the depth
                // attach — load DontCare, store None when read-only else DontCare.
                // dops.Store is likewise advisory: a ReadOnly attach records None.
                p.AttachDepth(targets.Depth, dops,
                              depthReadOnly ? RenderGraph::RGDepthAccess::ReadOnly
                                            : RenderGraph::RGDepthAccess::ReadWrite,
                              targets.DepthRange);
            }
            p.Prepare([this, data, viewId, passKeywords, reliefDepthSource, scope, phase,
                       sliceCascadeIndex, prepassDepth, prepassDepthSampler, &frame,
                       reuseIndexedDepth, hasDepthPrepass, depthReadOnly,
                       colorOnly = targets.ExtraColorCount == 0u && !letterbox.active && !flipViewportY &&
                           targets.Color.IsValid(),
                       replayProducer = vfr.IndexedReplayProducer, replayPrepass = vfr.IndexedReplayPrepass,
                       replayCamera = vfr.IndexedReplayCamera,
                       replayContinuations = vfr.IndexedReplayContinuations,
                       replayExtentMatches = !letterbox.active && !flipViewportY && viewportW != 0 && viewportH != 0 &&
                           viewportW == vfr.IndexedReplayViewportWidth && viewportH == vfr.IndexedReplayViewportHeight,
                       worldCamera = cam.Valid() ? cam.Ptr : nullptr,
                       depth = targets.Depth](RenderGraph::RGPrepareContext& context)
            {
                // Preparation follows declaration of the whole graph. Keep prepass
                // coverage and the existing sky for misses and subpixel silhouettes.
                data->SkipOpaqueColor = colorOnly && data->HasDepthPrepass && depthReadOnly &&
                    !data->UsesShadowDebug && !data->MeshletHistory &&
                    sliceCascadeIndex == GPUDrawStreamBuilder::kCascadeIndexNone &&
                    m_PathTracing && m_PathTracing->ReplacesOpaqueColor(frame, viewId);
                data->IndexedReplayProducer = nullptr;
                if (reuseIndexedDepth && (!hasDepthPrepass || !depthReadOnly || !replayProducer))
                {
                    if (LogIndexedDepthReplayDiagnostics())
                        Logger::Log::Info("[IndexedDepthReplay] view={} attachment gate rejected: prepass={} readOnly={} producer={}",
                                          viewId, hasDepthPrepass, depthReadOnly, replayProducer != nullptr);
                }
                else if (reuseIndexedDepth && (!replayExtentMatches || !replayCamera || !worldCamera ||
                            std::memcmp(replayCamera, worldCamera, sizeof(CameraData)) != 0))
                {
                    if (LogIndexedDepthReplayDiagnostics())
                        Logger::Log::Info("[IndexedDepthReplay] view={} camera raster rejected: matchingViewport={}",
                                          viewId, replayExtentMatches);
                }
                else if (reuseIndexedDepth && !HasMatchingIndexedDepthViewParams(*replayProducer, data->Inputs))
                {
                    if (LogIndexedDepthReplayDiagnostics())
                        Logger::Log::Info("[IndexedDepthReplay] view={} view params rejected", viewId);
                }
                else if (reuseIndexedDepth)
                {
                    const auto& attachments = frame.Attachments();
                    const auto isDepthIn = [depth](const auto& entry, RenderGraph::RGPass pass) {
                        return entry.Pass == pass.Id && entry.IsDepth && entry.Tex == depth.Id;
                    };
                    const auto before = std::find_if(attachments.begin(), attachments.end(),
                        [&](const auto& entry) { return isDepthIn(entry, replayPrepass); });
                    const auto after = std::find_if(attachments.begin(), attachments.end(),
                        [&](const auto& entry) { return isDepthIn(entry, data->IndexedReplayWorld); });
                    std::array<const RenderGraph::RGAttachmentRec*, std::tuple_size_v<decltype(replayContinuations)>> extensions{};
                    size_t extensionCount = 0;
                    bool missingExtension = false;
                    for (const auto pass : replayContinuations)
                    {
                        if (!pass.IsValid())
                            continue;
                        const auto extension = std::find_if(attachments.begin(), attachments.end(),
                            [&](const auto& entry) { return isDepthIn(entry, pass); });
                        if (extension == attachments.end())
                        {
                            missingExtension = true;
                            break;
                        }
                        extensions[extensionCount++] = &*extension;
                    }
                    const auto& graph = frame.Graph();
                    // Vulkan compares individual samples in the same unresolved attachment.
                    const bool allowMultisampledDepth = m_Device->GetAPI() == Rendering::GraphicsAPI::Vulkan;
                    const auto lineage = before != attachments.end() && after != attachments.end() && !missingExtension
                        ? RenderGraph::CheckDepthPrepassLineage(graph, *before, *after, frame.IsPoolBackedTexture(depth),
                                                               std::span(extensions.data(), extensionCount),
                                                               allowMultisampledDepth)
                        : RenderGraph::DepthPrepassLineage{"missing attachment"};
                    if (lineage)
                        data->IndexedReplayProducer = replayProducer;
                    else if (LogIndexedDepthReplayDiagnostics())
                        Logger::Log::Info("[IndexedDepthReplay] view={} depth lineage rejected: reason={} pass={} resource={} producerPass={} worldPass={}",
                                          viewId, lineage.Rejection,
                                          lineage.BlockingPass != RenderGraph::kInvalidId
                                              ? graph.PassName(lineage.BlockingPass) : "",
                                          depth.Id, replayPrepass.Id, data->IndexedReplayWorld.Id);
                }

                return WorldPassPreparation(*this, *data, context, viewId, passKeywords, reliefDepthSource,
                    scope, phase, sliceCascadeIndex, prepassDepth, prepassDepthSampler).Prepare();
            });
        },
        [this, data, viewId, viewportW, viewportH, letterbox, flipViewportY, scope, sliceCascadeIndex,
         phase](RenderGraph::RGContext& ctx)
        {
            auto* cl = ctx.Cmd;
            if (!cl)
                return;

            if (viewportW != 0 && viewportH != 0)
            {
                if (letterbox.active)
                {
                    cl->SetViewport(static_cast<float>(letterbox.x),
                                    static_cast<float>(letterbox.y),
                                    static_cast<float>(letterbox.width),
                                    static_cast<float>(letterbox.height));
                    cl->SetScissor(letterbox.x, letterbox.y, letterbox.width, letterbox.height);
                }
                else if (flipViewportY)
                {
                    // Flipped-height viewport (origin at the bottom): inverts the
                    // rasterized winding on both backends so the mirror view's
                    // geometry isn't back-face culled. Matches the shadow-debug
                    // overlay's y-flip form.
                    cl->SetViewport(0.0f, static_cast<float>(viewportH),
                                    static_cast<float>(viewportW), -static_cast<float>(viewportH));
                    cl->SetScissor(0, 0, viewportW, viewportH);
                }
                else
                {
                    cl->SetViewport(0.0f, 0.0f, static_cast<float>(viewportW),
                                    static_cast<float>(viewportH));
                    cl->SetScissor(0, 0, viewportW, viewportH);
                }
            }

            PassBindingContext pass{};
            pass.Cmd = cl;
            if (data->MeshletRecover)
            {
                ctx.SetProfilerScope("Meshlet.Late");
                data->MeshletHistory->RecoverEarlyDraws(pass);
                ctx.SetProfilerScope(nullptr);
            }
            if (!data->HasAnyDraws)
                return;
            auto& binder = Materials().Binder();
            uint32_t attribDrawsIssued = 0;
            Rendering::IndirectSlotStats::Tally slotTally(
                m_DrawStreamBuilder ? &m_DrawStreamBuilder->IndirectSlots() : nullptr,
                scope == WorldPassDrawScope::TransmissiveOnly ? "color-transmissive" : "color",
                static_cast<uint32_t>(viewId), sliceCascadeIndex, static_cast<uint8_t>(phase));
            DrawGeometryBindings geometryBindings(*cl);

            const auto& producerNames = Rendering::DrawProducerRegistry::ScopeNames();
            for (const auto& draw : data->Draws)
            {
                const auto producer = draw.Entity ? Rendering::DrawProducerRegistry::kInstances : draw.Command.Producer;
                ctx.SetProfilerScope(producerNames[producer].data());
                RecordForwardDrawCommand(draw.Prepared, *this, pass, geometryBindings);
                if (draw.Entity)
                {
                    ++attribDrawsIssued;
                    if (draw.Command.UseIndirect && draw.Command.IndirectCommandBuffer.IsValid())
                        slotTally.Add(draw.MaxDrawCount);
                    PushMeshDrawIssuedDiagnostic("color", viewId, draw.MaterialIndex,
                                                 draw.MeshIndex, draw.MaxDrawCount, draw.RangeCount);
                }
            }
            ctx.SetProfilerScope(nullptr);
            if (DrawAttributionEnabled())
                LogDrawAttribution("color", viewId, data->EntityBatchCount, attribDrawsIssued,
                                   pass.PipelineBinds, pass.DescriptorBinds,
                                   data->Consolidated, data->LiveGroupCount);
            binder.EndPass(pass);
        });

    data->IndexedReplayWorld = result.Pass;
    if (canResolveColor && result.Pass.IsValid())
    {
        const Rendering::Passes::MsaaResolveViewBuffers resolveView = PipelineMsaaResolveViewBuffers(
            m_FrameOrchestrator.PipelineInstanceForFrame(frame), frame, viewId, m_DefaultPlaceholderBuffer);
        nameVariant.Kind = WorldPassNameKind::ColorResolve;
        Rendering::Passes::AddMsaaColorResolvePassRG(frame, targets.Color, targets.Resolve, targets.BloomSampleDelta,
                                                     resolveView, WorldPassName(*view, nameVariant).c_str());
    }
    if (data->MeshletRecover)
        GetFeature<StaticMeshletHistory>()->ReadStatistics(frame, viewId, *data->MeshletHistory);
    return result;
}

Rendering::RenderGraph::RGPass RenderServices::AddForwardCommandPassForView(
    Rendering::RenderGraph::RGFrame& frame, ViewId viewId,
    const WorldPassTargetsRG& targets, MaterialKeyword passKeywords,
    std::span<const DrawCommand> commands,
    std::span<const Rendering::RenderGraph::RGTexture> sampledTextures,
    const char* passName,
    std::span<const ForwardBufferReadRG> sampledBuffers,
    Rendering::RenderGraph::RGDepthAccess depthAccess, bool* allCommandsSubmitted, const CameraData* captureCamera)
{
    if (allCommandsSubmitted)
        *allCommandsSubmitted = false;
    if (!Spine().BindWorldGeometry(frame))
        return {};

    namespace RenderGraph = Rendering::RenderGraph;

    if (commands.empty())
        return {};

    const ViewDesc* view = nullptr;
    for (const auto& v : m_ViewRegistry.GetViews())
    {
        if (v.id == viewId)
        {
            view = &v;
            break;
        }
    }
    if (!view || (!targets.Color.IsValid() && !targets.Depth.IsValid()))
        return {};

    if (auto* virtualMaterials = GetFeature<VirtualMaterialRenderFeature>())
        virtualMaterials->DeclareForView(frame, viewId, *this);
    auto& vfr = ViewFrameRGFor(frame, viewId);
    passKeywords = ContributeVirtualShadows(vfr.VirtualShadows, passKeywords);
    passKeywords = ContributeVirtualMaterials(vfr.VirtualMaterials, passKeywords);
    const bool wantsShadows =
        Rendering::HasKeyword(passKeywords, Rendering::MaterialKeyword::Shadows);
    const RenderGraph::RGTexture shadowArr =
        (wantsShadows && vfr.ShadowMapArray.IsValid()) ? vfr.ShadowMapArray : RenderGraph::RGTexture{};

    bool canResolveColor = false;
    bool collapseToResolve = false;
    if (targets.Color.IsValid() && targets.Resolve.IsValid() &&
        targets.Resolve.Id != targets.Color.Id)
    {
        const auto& colorDesc = frame.Graph().ResourceDesc(targets.Color.Id);
        const auto& resolveDesc = frame.Graph().ResourceDesc(targets.Resolve.Id);
        if (resolveDesc.SampleCount == 1u)
        {
            if (colorDesc.SampleCount > 1u)
                canResolveColor = Rendering::Passes::CanResolveMsaaColor(
                    static_cast<Rendering::TextureFormat>(colorDesc.Format), colorDesc.SampleCount,
                    static_cast<Rendering::TextureFormat>(resolveDesc.Format), resolveDesc.SampleCount);
            else if (targets.ResolveFromPipeline)
                collapseToResolve = true;
        }
    }

    uint32_t viewportW = 0;
    uint32_t viewportH = 0;
    {
        const RenderGraph::RGTexture vpTex =
            targets.Resolve.IsValid() ? targets.Resolve : targets.Color.IsValid() ? targets.Color : targets.Depth;
        if (vpTex.IsValid())
        {
            const auto& d = frame.Graph().ResourceDesc(vpTex.Id);
            viewportW = d.Width;
            viewportH = d.Height;
        }
    }
    const ViewLetterbox letterbox = captureCamera ? ViewLetterbox{} : m_ViewRegistry.GetViewLetterbox(viewId);
    const bool flipViewportY = !captureCamera && m_ViewRegistry.GetViewWorldPassFlipY(viewId);

    // Raster domain: contributor draws land in the same jittered raster as the
    // world pass (no-op when TAA is off).
    auto cam = frame.AllocUpload<CameraData>();
    if (cam.Valid())
        *cam.Ptr = captureCamera ? *captureCamera : m_ViewRegistry.ResolveJitteredCameraData(viewId, frame.FrameIndex(),
                                                            viewportW, viewportH);

    ResolvedPassResources resources =
        BuildPassResourcesRG(frame, viewId, passKeywords, &targets, cam.Buffer, cam.Offset);
    const DDGIProbeFeature::GatherReadsRG ddgiReads =
        ImportDdgiGatherReads(frame, GetFeature<DDGIProbeFeature>(), passKeywords);

    struct ForwardPassData
    {
        PassBindingContext Inputs;
        std::span<const DrawCommand> Commands;
        std::vector<PreparedForwardDraw> Prepared;
        size_t BaseTextureCount = 0;
        RenderGraph::RGTexture VolumetricFog{};
        SamplerHandle FogSampler{};
    };
    auto* data = frame.AllocatePassData<ForwardPassData>();
    bool* recorded = allCommandsSubmitted ? frame.AllocatePassData<bool>(false) : nullptr;
    data->Inputs.View = viewId;
    data->Inputs.PassKeywords = passKeywords;
    data->Inputs.PassResources = std::move(resources);
    data->BaseTextureCount = data->Inputs.PassResources.Textures.Size();
    data->VolumetricFog = HasKeyword(passKeywords, MaterialKeyword::VolumetricFog)
                              ? targets.VolumetricFog : RenderGraph::RGTexture{};
    data->FogSampler = m_Textures->GetSampler(Rendering::SamplerPreset::LinearClamp);
    data->Commands = CaptureForwardCommands(frame, commands);
    const ForwardPassNames names =
        KeptForwardPassNames(*view, passName && passName[0] != '\0' ? passName : "ForwardCommands");

    const RenderGraph::RGPass drawPass = frame.AddPass(
        names.Pass.c_str(), Rendering::PassPhase::kWorldRender,
        [&](RenderGraph::RGPassBuilder& p)
        {
            if (allCommandsSubmitted)
                p.OnSubmitted([recorded, allCommandsSubmitted] { *allCommandsSubmitted = *recorded; });
            if (shadowArr.IsValid())
                p.Read(shadowArr, RenderGraph::RGTextureRead::Sampled);
            // PCSS min/max pyramid: same bindless-consumer edge as the entity
            // world pass — forward contributors run the same PCSS early-out, and
            // the bindless fetch forms no edge of its own.
            if (wantsShadows && vfr.ShadowPcssPyramid.IsValid())
                p.Read(vfr.ShadowPcssPyramid, RenderGraph::RGTextureRead::Sampled);
            // Glass transmittance cascade: declare the sampled read so the RG inserts
            // the RenderTarget->ShaderRead transition + orders the tint cascade writes
            // before this world sample (the binding alone forms no producer->consumer edge).
            if (vfr.TransmittanceShadowArray.IsValid())
                p.Read(vfr.TransmittanceShadowArray, RenderGraph::RGTextureRead::Sampled);
            if (wantsShadows && vfr.MsmMoments.IsValid())
                p.Read(vfr.MsmMoments, RenderGraph::RGTextureRead::Sampled);
            // RT shadow-mask: same compute->fragment ordering edge as the
            // entity world pass — forward contributors sample the same mask.
            if (vfr.RTShadowMask.IsValid())
                p.Read(vfr.RTShadowMask, RenderGraph::RGTextureRead::Sampled);
            if (vfr.ScreenSpaceShadowMask.IsValid())
                p.Read(vfr.ScreenSpaceShadowMask, RenderGraph::RGTextureRead::Sampled);
            if (vfr.WdfLocalShadowMask.IsValid())
                p.Read(vfr.WdfLocalShadowMask, RenderGraph::RGTextureRead::Sampled);
            if (HasKeyword(passKeywords, MaterialKeyword::VirtualShadowMaps))
                ReadVirtualShadowInputs(p, vfr.VirtualShadows, passKeywords);
            if (HasKeyword(passKeywords, MaterialKeyword::VirtualMaterialTextures))
                ReadVirtualMaterialInputs(p, vfr.VirtualMaterials, passKeywords);
            if (vfr.AreaShadowMap.IsValid())
                p.Read(vfr.AreaShadowMap, RenderGraph::RGTextureRead::Sampled);
            if (vfr.SpotShadowMap.IsValid())
                p.Read(vfr.SpotShadowMap, RenderGraph::RGTextureRead::Sampled);
            if (vfr.PointShadowMap.IsValid())
                p.Read(vfr.PointShadowMap, RenderGraph::RGTextureRead::Sampled);
            if (vfr.CloudShadowMap.IsValid())
                p.Read(vfr.CloudShadowMap, RenderGraph::RGTextureRead::Sampled);
            if (vfr.IblIrradiance.IsValid())
                p.Read(vfr.IblIrradiance, RenderGraph::RGTextureRead::Sampled);
            if (vfr.IblPrefilter.IsValid())
                p.Read(vfr.IblPrefilter, RenderGraph::RGTextureRead::Sampled);
            for (uint32_t i = 0; i < ImageBasedLightingFeature::kMaxLocalProbes; ++i)
            {
                if (vfr.IblLocalIrradiance[i].IsValid())
                    p.Read(vfr.IblLocalIrradiance[i], RenderGraph::RGTextureRead::Sampled);
                if (vfr.IblLocalPrefilter[i].IsValid())
                    p.Read(vfr.IblLocalPrefilter[i], RenderGraph::RGTextureRead::Sampled);
            }
            if (vfr.IblBrdfLut.IsValid())
                p.Read(vfr.IblBrdfLut, RenderGraph::RGTextureRead::Sampled);
            for (uint32_t i = 0u; i < vfr.WaterRipplePoolTextureCount; ++i)
            {
                if (vfr.WaterRipplePoolTextures[i].IsValid())
                    p.Read(vfr.WaterRipplePoolTextures[i], RenderGraph::RGTextureRead::Sampled);
            }
            if (vfr.RainWindowFieldTex.IsValid())
                p.Read(vfr.RainWindowFieldTex, RenderGraph::RGTextureRead::Sampled);
            if (vfr.SnowTrackFieldTex.IsValid())
                p.Read(vfr.SnowTrackFieldTex, RenderGraph::RGTextureRead::SampledVertex);
            if (vfr.RuntimeVirtualTextureCache.IsValid())
                p.Read(vfr.RuntimeVirtualTextureCache, RenderGraph::RGTextureRead::Sampled);
            // ge_gtao: same compute->fragment edge + General->ShaderReadOnly
            // transition as the entity world pass (the by-name binding alone
            // forms no edge; VUID-vkCmdDraw-None-09600 otherwise). Gated
            // exactly like the ge_gtao binding in BuildPassResourcesRG.
            if (targets.GTAO.IsValid() && HasKeyword(passKeywords, MaterialKeyword::GTAO))
                p.Read(targets.GTAO, RenderGraph::RGTextureRead::Sampled);
            // The DDGI fragment samples use the textures written by the resolve compute passes.
            if (targets.DDGIResolveLobes.IsValid() &&
                targets.DDGIResolveIrradiance.IsValid() && targets.DDGIResolveGatherNormal.IsValid() &&
                HasKeyword(passKeywords, MaterialKeyword::DDGI))
            {
                p.Read(targets.DDGIResolveLobes, RenderGraph::RGTextureRead::Sampled);
                p.Read(targets.DDGIResolveIrradiance, RenderGraph::RGTextureRead::Sampled);
                p.Read(targets.DDGIResolveGatherNormal, RenderGraph::RGTextureRead::Sampled);
            }
            DeclareDdgiGatherReads(p, ddgiReads);
            // ge_sceneColor: same copy->draw RAW edge as the entity world pass
            // (see the SceneColorGrab.h contract). Gated like the binding.
            if (targets.SceneGrab.IsValid() &&
                HasKeyword(passKeywords, MaterialKeyword::SceneColorGrab))
                p.Read(targets.SceneGrab, RenderGraph::RGTextureRead::Sampled);
            // ge_sceneDepth samples the resolved depth. The id-match arm skips the declaration
            // when it aliases the depth ATTACHMENT — but the attach contributes only its own
            // scope, and a read-only one is DepthRead alone (EARLY/LATE_FRAGMENT_TESTS +
            // DEPTH_STENCIL_ATTACHMENT_READ). A contributor that texelFetches ge_sceneDepth
            // (gpu_fog_particles.glsl) needs FRAGMENT_SHADER + SHADER_READ in the same consumer
            // scope, or the prior depth write is available to it but not VISIBLE. Declaring both
            // unions the stages and access masks; the layout meet resolves to DepthReadOnly,
            // legal for sampling and for the read-only attach alike. Gated on ReadOnly on
            // purpose: a sampled read beside a ReadWrite attach is the same-pass
            // sample-what-you-write feedback loop the barrier builder asserts on.
            if (targets.DepthResolved.IsValid() &&
                (targets.DepthResolved.Id != targets.Depth.Id ||
                 depthAccess == RenderGraph::RGDepthAccess::ReadOnly))
                p.Read(targets.DepthResolved, RenderGraph::RGTextureRead::Sampled);
            // SampledVertex: caller-supplied textures can feed vertex modifiers
            // (the ocean cascades displace vertices), so the consumer scope must
            // cover the vertex stage as well as fragment. Fragment-only entries
            // just get a slightly wider dst scope.
            for (const auto& texture : sampledTextures)
            {
                if (texture.IsValid())
                    p.Read(texture, RenderGraph::RGTextureRead::SampledVertex);
            }
            // Compute-written buffers the draw consumes (GPU-driven producers like
            // CBT: indirect args + index + vertex-stage SSBOs). The declared read is
            // what orders this pass after the producing compute pass and lands the
            // buffer barrier — the bind alone forms no edge.
            for (const auto& bufferRead : sampledBuffers)
            {
                if (bufferRead.Buffer.IsValid())
                    p.Read(bufferRead.Buffer, bufferRead.Access);
            }
            if (auto* instance = m_FrameOrchestrator.PipelineInstanceForFrame(frame))
            {
                if (const auto* fr = instance->FrameResourcesFor(&frame))
                {
                    fr->ForEachBufferBinding(
                        viewId,
                        [&p](StringId nameId, const Pipeline::PipelineBufferBindingRG& b)
                        {
                            if (b.Graph.IsValid())
                            {
                                constexpr StringId kHeightFogParams =
                                    HashStringId(Pipeline::Names::Res::HeightFogParams);
                                p.Read(b.Graph, nameId == kHeightFogParams ? RenderGraph::RGBufferRead::Uniform
                                                                           : RenderGraph::RGBufferRead::Storage);
                            }
                        });
                }
            }

            if (targets.Color.IsValid())
            {
                RenderGraph::RGAttachmentOps col{};
                col.Load = RenderGraph::RGLoadOp::Load;
                col.Store = RenderGraph::RGStoreOp::Store;
                if (collapseToResolve)
                    p.AttachColor(0, targets.Resolve, col, targets.ColorRange);
                else
                    p.AttachColor(0, targets.Color, col, targets.ColorRange);
            }
            AttachExtraColors(p, targets);
            AttachVrsTargets(p, m_Device, targets);
            DeclareForwardFogReads(p, targets, passKeywords);
            if (targets.Depth.IsValid())
            {
                RenderGraph::RGAttachmentOps dops{};
                // Contributors always composite over an already-rasterized scene: never a
                // clear, so no view-level clear config reaches this pass. `dops.Store` is
                // advisory — a ReadOnly attach records RGStoreOp::None (preserve, write
                // nothing) whatever it says.
                dops.Load = RenderGraph::RGLoadOp::Load;
                dops.Store = RenderGraph::RGStoreOp::Store;
                p.AttachDepth(targets.Depth, dops, depthAccess, targets.DepthRange);
            }
            p.Prepare([this, data](RenderGraph::RGPrepareContext& ctx)
            {
                data->Prepared.clear();
                data->Inputs.PassResources.Textures.Resize(data->BaseTextureCount, {});
                BindVolumetricFogVolume(ctx, data->VolumetricFog, data->FogSampler, data->Inputs.PassResources);
                data->Inputs.SealPassResources();
                data->Prepared.reserve(data->Commands.size());
                for (const auto& command : data->Commands)
                {
                    if (auto prepared = PrepareForwardDrawCommand(
                            command, command.PipelineSetCount, *this, data->Inputs, m_FrontFace, ctx))
                        data->Prepared.push_back(*prepared);
                }
                return true;
            });
        },
        [this, data, viewportW, viewportH, letterbox, flipViewportY, recorded](RenderGraph::RGContext& ctx)
        {
            auto* cl = ctx.Cmd;
            if (!cl)
                return;

            if (viewportW != 0 && viewportH != 0)
            {
                if (letterbox.active)
                {
                    cl->SetViewport(static_cast<float>(letterbox.x),
                                    static_cast<float>(letterbox.y),
                                    static_cast<float>(letterbox.width),
                                    static_cast<float>(letterbox.height));
                    cl->SetScissor(letterbox.x, letterbox.y, letterbox.width, letterbox.height);
                }
                else if (flipViewportY)
                {
                    cl->SetViewport(0.0f, static_cast<float>(viewportH),
                                    static_cast<float>(viewportW), -static_cast<float>(viewportH));
                    cl->SetScissor(0, 0, viewportW, viewportH);
                }
                else
                {
                    cl->SetViewport(0.0f, 0.0f, static_cast<float>(viewportW),
                                    static_cast<float>(viewportH));
                    cl->SetScissor(0, 0, viewportW, viewportH);
                }
            }

            auto& binder = Materials().Binder();
            PassBindingContext pass{};
            pass.Cmd = cl;

            DrawGeometryBindings geometryBindings(*cl);

            for (const auto& prepared : data->Prepared)
                RecordForwardDrawCommand(prepared, *this, pass, geometryBindings);

            if (recorded)
                *recorded = data->Prepared.size() == data->Commands.size();
            binder.EndPass(pass);
        });
    if (canResolveColor && drawPass.IsValid())
    {
        const Rendering::Passes::MsaaResolveViewBuffers resolveView = PipelineMsaaResolveViewBuffers(
            m_FrameOrchestrator.PipelineInstanceForFrame(frame), frame, viewId, m_DefaultPlaceholderBuffer);
        Rendering::Passes::AddMsaaColorResolvePassRG(frame, targets.Color, targets.Resolve, targets.BloomSampleDelta,
                                                     resolveView, names.ColorResolve.c_str());
    }
    return drawPass;
}

void RenderServices::RequestScreenSpaceShadowPipelines()
{
    if (!GetDevice())
        return;
    if (!m_ScreenSpaceShadows)
        m_ScreenSpaceShadows = std::make_unique<ScreenSpaceShadowPasses>(GetDevice());
    m_ScreenSpaceShadows->RequestPipelines();
}

} // namespace Engine::Renderer
} // namespace GameEngine
