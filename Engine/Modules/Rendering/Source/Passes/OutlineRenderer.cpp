#include "Rendering/Passes/OutlineRenderer.h"

#include "Logger/Logger.h"
#include "Mathematics/Interpolation.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Pipeline/PipelineDescTranslator.h"
#include "Rendering/Core/RenderGraph/RGFullscreen.h"
#include "Rendering/Core/ReverseZ.h"
#include "Rendering/Geometry/VertexLayoutBuilder.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"

#include <algorithm>
#include <cstring>
#include <string>

namespace GameEngine::Rendering::Passes
{
namespace
{
// The GPU boundary: the outline_mask shaders' push constants, whose layout pins the raw arrays.
struct MaskPush
{
    float ViewProjectionModel[16];
    float MaskParams[4];    // x alpha cutoff, yz UV scale, w skin palette offset
    float MaskExtra[4];     // xy UV offset, z time seconds, w instance seed
    float WindStrength[4];  // xyz local wind, w enabled
    float WindParams[4];    // x frequency, y spatial scale, z height, w base Y
};
static_assert(sizeof(MaskPush) == 128, "MaskPush layout must match the outline_mask shaders");

// Matches outline_plant_push.glsl. The GPU row has the grown transform,
// while the regular mask push contains a precombined rigid transform.
struct PlantPush
{
    float ViewProjection[16];
    int32_t OriginSector[3];
    uint32_t Instance;
    float Cutoff;
    float Opacity;
    float Motion;
    uint32_t Flags;
    float WindStrength[4];
    float WindParams[4];
};
static_assert(sizeof(PlantPush) == sizeof(MaskPush));

// The GPU boundary: outline_composite.frag's push constants, whose layout pins the raw arrays.
struct CompositePush
{
    float Color[4];
    float TexelSize[2];
    float Radius;
    float VisibleStrength;
    float HiddenStrength;
    float TargetSize[2];
    float BlendPlantEdges;
};
static_assert(sizeof(CompositePush) == 48, "CompositePush layout must match outline_composite.frag");

struct TileClassifyPush
{
    uint32_t MaskSize[2];
    uint32_t TargetSize[2];
    uint32_t TargetTiles[2];
    uint32_t MaskReachTexels;
    uint32_t Pad0;
};
static_assert(sizeof(TileClassifyPush) == 32, "TileClassifyPush layout must match outline_tile_classify.comp");

constexpr uint32_t kBonePaletteAtlasBinding = 12;
constexpr uint32_t kAlphaTextureBinding = 0;
constexpr uint32_t kMaskBinding = 0;
// Color write masks of the two mask channels.
constexpr uint32_t kWriteRed = 0x1u;
constexpr uint32_t kWriteGreen = 0x2u;
// The visible draw redraws the surfaces the scene pass drew, through another vertex path and maybe another level of
// detail. The bias moves it toward the near plane (positive under reverse-Z): the constant counts steps of the
// depth format at the draw's depth, so about 0.2 % of the depth for a float format, and the slope covers grazing faces
// and the jitter of a temporal scene depth.
constexpr float kVisibleDepthBiasConstant = 16384.0f;
constexpr float kVisibleDepthBiasSlope = 2.0f;
// The thinnest outline the composite draws, in pixels.
constexpr float kMinThickness = 0.5f;

DescriptorSetLayoutDesc SkinnedSetLayout()
{
    DescriptorSetLayoutDesc layout{};
    layout.debugName = "Outline_Mask_Skinned_Set0";
    layout.bindings.push_back({kBonePaletteAtlasBinding, DescriptorType::StorageBuffer, 1, kShaderStageVertex});
    return layout;
}

DescriptorSetLayoutDesc AlphaSetLayout()
{
    DescriptorSetLayoutDesc layout{};
    layout.debugName = "Outline_Mask_Alpha_Set0";
    layout.bindings.push_back({kAlphaTextureBinding, DescriptorType::CombinedImageSampler, 1, kShaderStageFragment});
    return layout;
}

DescriptorSetLayoutDesc PlantSetLayout()
{
    auto layout = AlphaSetLayout();
    layout.debugName = "Outline_Mask_Plant_Set0";
    layout.bindings.push_back({1, DescriptorType::StorageBuffer, 1, kShaderStageVertex});
    layout.bindings.push_back({2, DescriptorType::StorageBuffer, 1, kShaderStageVertex});
    layout.bindings.push_back({3, DescriptorType::StorageBuffer, 1, kShaderStageVertex});
    layout.bindings.push_back({4, DescriptorType::CombinedImageSampler, 1, kShaderStageVertex});
    layout.bindings.push_back({6, DescriptorType::UniformBuffer, 1, kShaderStageVertex});
    return layout;
}

DescriptorSetLayoutDesc CompositeSetLayout()
{
    DescriptorSetLayoutDesc layout{};
    layout.debugName = "Outline_Composite_Set0";
    layout.bindings.push_back({kMaskBinding, DescriptorType::CombinedImageSampler, 1, kShaderStageFragment});
    return layout;
}

DescriptorSetLayoutDesc TileClassifySetLayout()
{
    DescriptorSetLayoutDesc layout{};
    layout.debugName = "Outline_TileClassify_Set0";
    layout.bindings.push_back({0u, DescriptorType::CombinedImageSampler, 1u, kShaderStageCompute});
    layout.bindings.push_back({1u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute});
    layout.bindings.push_back({2u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute});
    layout.bindings.push_back({3u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute});
    return layout;
}

DescriptorSetLayoutDesc TileCompositeSetLayout()
{
    DescriptorSetLayoutDesc layout{};
    layout.debugName = "Outline_TileComposite_Set0";
    layout.bindings.push_back({kMaskBinding, DescriptorType::CombinedImageSampler, 1u, kShaderStageFragment});
    DescriptorBinding tileListBinding{1u, DescriptorType::StorageBuffer, 1u, kShaderStageVertex};
    tileListBinding.storageReadOnly = true;
    layout.bindings.push_back(tileListBinding);
    return layout;
}

void AddPositionStream(PipelineDesc& pd)
{
    // Only the position of the standard interleaved core stream (stride 32: position, normal, UV0).
    pd.vertexBindings.push_back({VertexBinding::Core, 32u, 0u});
    pd.vertexAttributes.push_back({VertexLocation::Position, VertexBinding::Core, Format::R32G32B32_FLOAT, 0u});
}

void AddSkinStreams(PipelineDesc& pd)
{
    pd.vertexBindings.push_back({VertexBinding::Joints, 4u * sizeof(uint16_t), 0u});
    pd.vertexAttributes.push_back({VertexLocation::Joints, VertexBinding::Joints, Format::R16G16B16A16_UINT, 0u});
    pd.vertexBindings.push_back({VertexBinding::Weights, 4u * sizeof(float), 0u});
    pd.vertexAttributes.push_back({VertexLocation::Weights, VertexBinding::Weights, Format::R32G32B32A32_FLOAT, 0u});
}

bool LoadStages(const char* package, IDevice& device, std::vector<uint8_t>* vertex, std::vector<uint8_t>* fragment)
{
    ShaderPackage pkg{};
    std::string error;
    if (!LoadShaderPkg(package, device.PreferredShaderSource(), pkg, &error))
    {
        Logger::Log::Warning("Outline: shader package '{}' did not load: {}", package, error);
        return false;
    }
    if (vertex)
        *vertex = std::move(pkg.stageBytes["vs"]);
    if (fragment)
        *fragment = std::move(pkg.stageBytes["fs"]);
    return (!vertex || !vertex->empty()) && (!fragment || !fragment->empty());
}

MaskPush MakeMaskPush(const OutlineMaskDraw& draw)
{
    MaskPush push{};
    std::memcpy(push.ViewProjectionModel, draw.ViewProjectionModel.Data(), sizeof(push.ViewProjectionModel));
    const OutlineMaskSurface& surface = draw.Surface;
    push.MaskParams[0] = surface.AlphaCutoff;
    push.MaskParams[1] = surface.UvScale.x;
    push.MaskParams[2] = surface.UvScale.y;
    push.MaskParams[3] = static_cast<float>(draw.PaletteOffset);
    push.MaskExtra[0] = surface.UvOffset.x;
    push.MaskExtra[1] = surface.UvOffset.y;
    push.MaskExtra[2] = draw.WindTime;
    push.MaskExtra[3] = surface.WindSeed;
    push.WindStrength[0] = surface.WindStrength.x;
    push.WindStrength[1] = surface.WindStrength.y;
    push.WindStrength[2] = surface.WindStrength.z;
    push.WindStrength[3] = surface.WindStrength.w;
    push.WindParams[0] = surface.WindParams.x;
    push.WindParams[1] = surface.WindParams.y;
    push.WindParams[2] = surface.WindParams.z;
    push.WindParams[3] = surface.WindParams.w;
    return push;
}

PlantPush MakePlantPush(const OutlineMaskDraw& draw)
{
    PlantPush push{};
    const auto common = MakeMaskPush(draw);
    std::memcpy(push.ViewProjection, common.ViewProjectionModel, sizeof(push.ViewProjection));
    std::copy(draw.OriginSector.begin(), draw.OriginSector.end(), push.OriginSector);
    push.Instance = draw.PlantInstance;
    push.Cutoff = draw.Surface.AlphaCutoff;
    push.Opacity = draw.LeafOpacity;
    push.Motion = draw.PlantMotion;
    push.Flags = draw.PlantFlags;
    std::memcpy(push.WindStrength, common.WindStrength, sizeof(push.WindStrength));
    std::memcpy(push.WindParams, common.WindParams, sizeof(push.WindParams));
    return push;
}

// The pipelines and sets one mask pass records with, resolved at declaration.
struct MaskPrograms
{
    GraphicsPipelineId Static{};
    GraphicsPipelineId Skinned{};
    GraphicsPipelineId AlphaTested{};
    GraphicsPipelineId Plant{};
    BufferHandle PlantLight{};
    DescriptorSetHandle SkinnedSet{};
};

// Records every draw with the programs of one write: the pipeline changes only between mesh kinds.
void RecordMaskDraws(RenderGraph::RGContext& ctx, const std::vector<OutlineMaskDraw>& draws,
                     const MaskPrograms& programs, SamplerHandle alphaSampler)
{
    CommandList* cl = ctx.Cmd;
    IDevice* device = ctx.GetDevice();
    const PipelineHandle pipeStatic = ctx.GetOrCreatePipelineVariant(programs.Static);
    if (!pipeStatic.IsValid())
        return;
    const PipelineHandle pipeSkinned =
        programs.Skinned.IsValid() ? ctx.GetOrCreatePipelineVariant(programs.Skinned) : PipelineHandle{};
    const PipelineHandle pipeAlpha =
        programs.AlphaTested.IsValid() ? ctx.GetOrCreatePipelineVariant(programs.AlphaTested) : PipelineHandle{};

    const PipelineHandle pipePlant =
        programs.Plant.IsValid() ? ctx.GetOrCreatePipelineVariant(programs.Plant) : PipelineHandle{};
    cl->SetPipeline(pipeStatic);
    PipelineHandle current = pipeStatic;
    const DescriptorSetLayoutDesc alphaLayout = AlphaSetLayout();
    for (const OutlineMaskDraw& draw : draws)
    {
        const bool plant = draw.PlantInstance != UINT32_MAX;
        if (plant && (!pipePlant.IsValid() || !draw.Instances.IsValid() || !programs.PlantLight.IsValid()))
            continue;
        const bool alphaTested = !plant && draw.Surface.AlphaTexture.IsValid() && pipeAlpha.IsValid() &&
                                 alphaSampler.IsValid();
        // A skinned draw with no skinned pipeline or palette draws in bind pose through the static pipeline.
        const bool skinned = !plant && !alphaTested && draw.Skinned && pipeSkinned.IsValid() && programs.SkinnedSet.IsValid();
        const PipelineHandle wanted = plant ? pipePlant : alphaTested ? pipeAlpha : skinned ? pipeSkinned : pipeStatic;
        if (wanted != current)
        {
            cl->SetPipeline(wanted);
            if (skinned)
                cl->BindDescriptorSet(0, programs.SkinnedSet, pipeSkinned);
            current = wanted;
        }
        if (alphaTested)
        {
            const DescriptorWrite write{.Binding = kAlphaTextureBinding,
                                        .Type = DescriptorType::CombinedImageSampler,
                                        .Texture = draw.Surface.AlphaTexture,
                                        .Sampler = alphaSampler};
            const DescriptorSetHandle set =
                device->GetOrCreateDescriptorSet(alphaLayout, {&write, 1}, "Outline_Mask_Alpha_Set");
            if (!set.IsValid())
                continue;
            cl->BindDescriptorSet(0, set, pipeAlpha);
        }
        if (plant)
        {
            const DescriptorWrite writes[] = {
                {.Binding = kAlphaTextureBinding, .Type = DescriptorType::CombinedImageSampler,
                 .Texture = draw.Surface.AlphaTexture, .Sampler = draw.PlantSampler},
                {.Binding = 1, .Type = DescriptorType::StorageBuffer, .Buffer = draw.Instances},
                {.Binding = 2, .Type = DescriptorType::StorageBuffer,
                 .Buffer = draw.RenderedLevels.IsValid() ? draw.RenderedLevels : draw.Instances},
                {.Binding = 3, .Type = DescriptorType::StorageBuffer,
                 .Buffer = draw.ImpostorOwners.IsValid() ? draw.ImpostorOwners : draw.Instances},
                {.Binding = 4, .Type = DescriptorType::CombinedImageSampler,
                 .Texture = draw.StripTable.IsValid() ? draw.StripTable : draw.Surface.AlphaTexture, .Sampler = draw.PlantSampler},
                {.Binding = 6, .Type = DescriptorType::UniformBuffer, .Buffer = programs.PlantLight}};
            const auto set = device->GetOrCreateDescriptorSet(PlantSetLayout(), writes, "Outline_Mask_Plant_Set");
            if (!set.IsValid())
                continue;
            cl->BindDescriptorSet(0, set, pipePlant);
            cl->SetPushConstants(MakePlantPush(draw));
            // Unused optional attributes need a valid binding. Their reads
            // are masked out, and the core stream has the largest stride.
            cl->SetVertexBuffer(draw.Colors.IsValid() ? draw.Colors : draw.CoreVertices, VertexBinding::Color);
            cl->SetVertexBuffer(draw.UV1.IsValid() ? draw.UV1 : draw.CoreVertices, VertexBinding::UV1);
        }
        else
            cl->SetPushConstants(MakeMaskPush(draw));
        cl->SetVertexBuffer(draw.CoreVertices, VertexBinding::Core);
        if (skinned)
        {
            cl->SetVertexBuffer(draw.Joints, VertexBinding::Joints);
            cl->SetVertexBuffer(draw.Weights, VertexBinding::Weights);
        }
        cl->SetIndexBuffer(draw.Indices, static_cast<IndexType>(draw.IndexType));
        cl->DrawIndexed(draw.IndexCount, 1u, draw.FirstIndex, draw.VertexOffset, 0u);
    }
}
} // namespace

bool OutlineMaskDraw::Animates() const
{
    return PlantInstance != UINT32_MAX || Skinned || Surface.WindStrength.x != 0.0f || Surface.WindStrength.y != 0.0f ||
           Surface.WindStrength.z != 0.0f || Surface.WindStrength.w != 0.0f;
}

TextureFormat OutlineRenderer::MaskFormat(const OutlineStyle& style)
{
    return style.TestsOcclusion() ? TextureFormat::R8G8_UNORM : TextureFormat::R8_UNORM;
}

bool OutlineRenderer::LoadPrograms(IDevice& device)
{
    if (m_Device != &device)
    {
        *this = OutlineRenderer{};
        m_Device = &device;
    }
    if (m_ProgramsTried)
        return m_ProgramsLoaded;
    m_ProgramsTried = true;
    m_ProgramsLoaded =
        LoadStages("Shaders/outline_mask.shaderpkg", device, &m_MaskVertex[static_cast<size_t>(MaskMesh::Static)],
                   &m_MaskFragment) &&
        LoadStages("Shaders/outline_mask_skinned.shaderpkg", device,
                   &m_MaskVertex[static_cast<size_t>(MaskMesh::Skinned)], nullptr) &&
        LoadStages("Shaders/outline_mask_alpha.shaderpkg", device,
                   &m_MaskVertex[static_cast<size_t>(MaskMesh::AlphaTested)], &m_MaskAlphaFragment) &&
        LoadStages("Shaders/outline_composite.shaderpkg", device, &m_CompositeVertex, &m_CompositeFragment);
    if (m_ProgramsLoaded)
    {
        ShaderPackage classifyPkg{};
        std::string ignoredError;
        if (LoadShaderPkg("Shaders/outline_tile_classify.shaderpkg", device.PreferredShaderSource(), classifyPkg,
                          &ignoredError))
        {
            const auto cs = classifyPkg.stageBytes.find("cs");
            if (cs != classifyPkg.stageBytes.end())
                m_TileClassifyCompute = cs->second;
        }
        LoadStages("Shaders/outline_tile_composite.shaderpkg", device, &m_TileCompositeVertex, nullptr);
    }
    return m_ProgramsLoaded;
}

GraphicsPipelineId OutlineRenderer::MaskPipeline(IDevice& device, MaskMesh mesh, MaskWrite write)
{
    if (!LoadPrograms(device))
        return {};
    GraphicsPipelineId& id =
        m_MaskPipelines[static_cast<size_t>(mesh) * static_cast<size_t>(MaskWrite::Count) + static_cast<size_t>(write)];
    if (id.IsValid())
        return id;

    if (mesh == MaskMesh::Plant && m_MaskPlantFragment.empty() &&
        !LoadStages("Shaders/outline_mask_plant.shaderpkg", device, &m_MaskVertex[static_cast<size_t>(mesh)],
                    &m_MaskPlantFragment))
        return {};
    PipelineDesc pd{};
    pd.type = PipelineType::Graphics;
    pd.vertexShader = m_MaskVertex[static_cast<size_t>(mesh)];
    pd.pixelShader = mesh == MaskMesh::AlphaTested ? m_MaskAlphaFragment : m_MaskFragment;
    pd.debugName = mesh == MaskMesh::AlphaTested ? "Outline_Mask_Alpha"
                                                 : (mesh == MaskMesh::Skinned ? "Outline_Mask_Skinned" : "Outline_Mask");
    pd.topology = PrimitiveTopology::TriangleList;
    pd.AddDynamicState(DynamicState::Viewport);
    pd.AddDynamicState(DynamicState::Scissor);
    pd.colorAttachmentFormats.push_back(0u);
    pd.depthAttachmentFormat = 0;
    pd.rasterizationSamples = 0;
    // Culling off: the mask follows material double-sidedness and needs no winding.
    pd.SetCullingMode(CullModeFlagBits::None);
    pd.EnableBlending(false);
    if (write == MaskWrite::Visible)
    {
        pd.EnableDepthTest(true, ReverseZ::kNearerOrEqual);
        pd.depthStencilState.depthWriteEnable = false;
        pd.rasterizationState.depthBiasEnable = true;
        pd.rasterizationState.depthBiasConstantFactor = kVisibleDepthBiasConstant;
        pd.rasterizationState.depthBiasSlopeFactor = kVisibleDepthBiasSlope;
        pd.colorBlendState.attachments[0].colorWriteMask = kWriteGreen;
    }
    else
    {
        // Coverage through every surface: no depth test, and the scene depth stays the scene's.
        pd.EnableDepthTest(false, CompareOp::Always);
        pd.depthStencilState.depthWriteEnable = false;
        if (write == MaskWrite::CoverageWithVisible)
            pd.colorBlendState.attachments[0].colorWriteMask = kWriteRed;
    }
    AddPositionStream(pd);
    if (mesh == MaskMesh::AlphaTested)
    {
        pd.vertexAttributes.push_back({VertexLocation::UV0, VertexBinding::Core, Format::R32G32_FLOAT, 24u});
        pd.descriptorSetLayouts.push_back(AlphaSetLayout());
    }
    if (mesh == MaskMesh::Plant)
    {
        // Repeated leaves in one fading crown must not accumulate opacity.
        pd.EnableBlending(true, BlendFactor::One, BlendFactor::One);
        pd.colorBlendState.attachments[0].colorBlendOp = BlendOp::Max;
        pd.debugName = "Outline_Mask_Plant";
        pd.pixelShader = m_MaskPlantFragment;
        pd.vertexAttributes.push_back({VertexLocation::UV0, VertexBinding::Core, Format::R32G32_FLOAT, 24u});
        pd.vertexBindings.push_back({VertexBinding::Color, 16u, 0u});
        pd.vertexAttributes.push_back({VertexLocation::Color, VertexBinding::Color, Format::R32G32B32A32_FLOAT, 0u});
        pd.vertexBindings.push_back({VertexBinding::UV1, 8u, 0u});
        pd.vertexAttributes.push_back({VertexLocation::UV1, VertexBinding::UV1, Format::R32G32_FLOAT, 0u});
        pd.descriptorSetLayouts.push_back(PlantSetLayout());
    }
    if (mesh == MaskMesh::Skinned)
    {
        AddSkinStreams(pd);
        pd.descriptorSetLayouts.push_back(SkinnedSetLayout());
    }
    pd.pushConstantRanges = {{.size = static_cast<uint32_t>(sizeof(MaskPush)),
                              .stagesMask = kShaderStageVertex | kShaderStageFragment}};
    id = PipelineDescTranslator::InternGraphics(device, pd);
    return id;
}

GraphicsPipelineId OutlineRenderer::CompositePipeline(IDevice& device)
{
    if (!LoadPrograms(device))
        return {};
    if (m_CompositePipeline.IsValid())
        return m_CompositePipeline;
    PipelineDesc pd = RenderGraph::MakeFullscreenPipelineDesc("Outline_Composite");
    pd.vertexShader = m_CompositeVertex;
    pd.pixelShader = m_CompositeFragment;
    pd.EnableBlending(true, BlendFactor::SrcAlpha, BlendFactor::OneMinusSrcAlpha);
    pd.descriptorSetLayouts.push_back(CompositeSetLayout());
    pd.pushConstantRanges = {{.size = static_cast<uint32_t>(sizeof(CompositePush)), .stagesMask = kShaderStageFragment}};
    m_CompositePipeline = PipelineDescTranslator::InternGraphics(device, pd);
    return m_CompositePipeline;
}

ComputePipelineId OutlineRenderer::TileClassifyPipeline(IDevice& device)
{
    if (!LoadPrograms(device) || m_TileClassifyCompute.empty())
        return {};
    if (m_TileClassifyPipeline.IsValid())
        return m_TileClassifyPipeline;
    PipelineDesc pd{};
    pd.type = PipelineType::Compute;
    pd.computeShader = m_TileClassifyCompute;
    pd.descriptorSetLayouts.push_back(TileClassifySetLayout());
    pd.pushConstantSize = static_cast<uint32_t>(sizeof(TileClassifyPush));
    pd.pushConstantStagesMask = kShaderStageCompute;
    pd.debugName = "Outline_TileClassify";
    m_TileClassifyPipeline = PipelineDescTranslator::InternCompute(device, pd);
    return m_TileClassifyPipeline;
}

GraphicsPipelineId OutlineRenderer::TileCompositePipeline(IDevice& device)
{
    if (!LoadPrograms(device) || m_TileCompositeVertex.empty())
        return {};
    if (m_TileCompositePipeline.IsValid())
        return m_TileCompositePipeline;
    PipelineDesc pd = RenderGraph::MakeFullscreenPipelineDesc("Outline_TileComposite");
    pd.vertexShader = m_TileCompositeVertex;
    pd.pixelShader = m_CompositeFragment;
    pd.EnableBlending(true, BlendFactor::SrcAlpha, BlendFactor::OneMinusSrcAlpha);
    pd.descriptorSetLayouts.push_back(TileCompositeSetLayout());
    pd.pushConstantRanges = {{.size = static_cast<uint32_t>(sizeof(CompositePush)),
                              .stagesMask = kShaderStageVertex | kShaderStageFragment}};
    m_TileCompositePipeline = PipelineDescTranslator::InternGraphics(device, pd);
    return m_TileCompositePipeline;
}

void OutlineRenderer::RequestMaskPipelines(IDevice& device, TextureFormat format, uint32_t samples)
{
    const RenderGraph::RGAttachmentKeyInput mask{0u, false, format, samples};
    const PipelineFormatKey key = RenderGraph::DeriveFormatKey(&mask, 1u, TextureFormat{});
    for (const MaskMesh mesh : {MaskMesh::Static, MaskMesh::Skinned})
        if (const GraphicsPipelineId id = MaskPipeline(device, mesh, MaskWrite::Coverage); id.IsValid())
            device.RequestGraphicsPipeline(id, key);
}

void OutlineRenderer::RequestPipelines(IDevice& device, const OutlineStyle& style, uint32_t samples,
                                       TextureFormat depthFormat, const PipelineFormatKey& compositeTargetKey)
{
    const bool testsOcclusion = style.TestsOcclusion() && depthFormat != TextureFormat{};
    const TextureFormat maskFormat = testsOcclusion ? TextureFormat::R8G8_UNORM : TextureFormat::R8_UNORM;
    const uint32_t maskSamples = std::max(samples, 1u);
    const std::array<RenderGraph::RGAttachmentKeyInput, 2> attachments = {{
        {0u, false, maskFormat, maskSamples},
        {0u, true, depthFormat, maskSamples},
    }};
    const PipelineFormatKey maskKey =
        RenderGraph::DeriveFormatKey(attachments.data(), testsOcclusion ? 2u : 1u, TextureFormat{});
    const MaskWrite coverageWrite = testsOcclusion ? MaskWrite::CoverageWithVisible : MaskWrite::Coverage;
    for (const MaskMesh mesh : {MaskMesh::Static, MaskMesh::Skinned, MaskMesh::AlphaTested})
    {
        if (const GraphicsPipelineId id = MaskPipeline(device, mesh, coverageWrite); id.IsValid())
            device.RequestGraphicsPipeline(id, maskKey);
        if (testsOcclusion)
            if (const GraphicsPipelineId id = MaskPipeline(device, mesh, MaskWrite::Visible); id.IsValid())
                device.RequestGraphicsPipeline(id, maskKey);
    }
    if (const GraphicsPipelineId composite = CompositePipeline(device); composite.IsValid())
        device.RequestGraphicsPipeline(composite, compositeTargetKey);
    if (const ComputePipelineId classify = TileClassifyPipeline(device); classify.IsValid())
        device.RequestComputePipeline(classify);
    if (const GraphicsPipelineId tileComposite = TileCompositePipeline(device); tileComposite.IsValid())
        device.RequestGraphicsPipeline(tileComposite, compositeTargetKey);
}

bool OutlineRenderer::DeclareMask(RenderGraph::RGFrame& frame, const OutlineMaskTargets& targets,
                                  std::vector<OutlineMaskDraw> draws, const OutlinePalette& palette,
                                  SamplerHandle alphaSampler, const char* passName, int32_t phase)
{
    IDevice* device = frame.Device();
    if (!device || draws.empty() || !targets.Mask.IsValid())
        return false;
    const bool testsOcclusion = targets.SceneDepth.IsValid();
    const MaskWrite coverageWrite = testsOcclusion ? MaskWrite::CoverageWithVisible : MaskWrite::Coverage;

    const bool anySkinned = std::any_of(draws.begin(), draws.end(), [](const OutlineMaskDraw& d) { return d.Skinned; });
    const bool anyAlphaTested = std::any_of(draws.begin(), draws.end(), [](const OutlineMaskDraw& d)
                                            { return d.PlantInstance == UINT32_MAX && d.Surface.AlphaTexture.IsValid(); });
    const auto plant = std::find_if(draws.begin(), draws.end(),
                                    [](const OutlineMaskDraw& d) { return d.PlantInstance != UINT32_MAX; });
    MaskPrograms coverage{};
    MaskPrograms visible{};
    coverage.Static = MaskPipeline(*device, MaskMesh::Static, coverageWrite);
    if (!coverage.Static.IsValid())
        return false;
    if (plant != draws.end())
    {
        coverage.Plant = MaskPipeline(*device, MaskMesh::Plant, coverageWrite);
        coverage.PlantLight = targets.PlantLight;
    }
    if (anyAlphaTested)
        coverage.AlphaTested = MaskPipeline(*device, MaskMesh::AlphaTested, coverageWrite);
    if (anySkinned && palette.Buffer.IsValid())
    {
        coverage.Skinned = MaskPipeline(*device, MaskMesh::Skinned, coverageWrite);
        const DescriptorWrite write{.Binding = kBonePaletteAtlasBinding,
                                    .Type = DescriptorType::StorageBuffer,
                                    .Buffer = palette.Buffer};
        coverage.SkinnedSet = device->GetOrCreateDescriptorSet(SkinnedSetLayout(), {&write, 1}, "Outline_Mask_Skinned_Set");
    }
    if (testsOcclusion)
    {
        visible.Static = MaskPipeline(*device, MaskMesh::Static, MaskWrite::Visible);
        if (!visible.Static.IsValid())
            return false;
        if (anyAlphaTested)
            visible.AlphaTested = MaskPipeline(*device, MaskMesh::AlphaTested, MaskWrite::Visible);
        if (coverage.Skinned.IsValid())
            visible.Skinned = MaskPipeline(*device, MaskMesh::Skinned, MaskWrite::Visible);
        visible.SkinnedSet = coverage.SkinnedSet;
        if (coverage.Plant.IsValid())
        {
            visible.Plant = MaskPipeline(*device, MaskMesh::Plant, MaskWrite::Visible);
            visible.PlantLight = coverage.PlantLight;
        }
    }

    // Anti-alias the silhouette at the requested sample count: draw into a transient multisampled mask and resolve.
    RenderGraph::RGTexture multisampled{};
    if (targets.Samples > 1u)
    {
        TextureDesc desc{};
        const RenderGraph::RGResourceDesc& mask = frame.Graph().ResourceDesc(targets.Mask.Id);
        desc.width = mask.Width;
        desc.height = mask.Height;
        desc.format = static_cast<uint32_t>(mask.Format);
        desc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget);
        desc.sampleCount = targets.Samples;
        const std::string name = std::string(passName) + ".Msaa";
        desc.debugName = name.c_str();
        multisampled = frame.CreateTexture(name.c_str(), desc);
    }

    const Mathematics::RectInt viewport = targets.Viewport;
    // The mask draws read the mesh's own vertex and index buffers: the graph transitions them
    // for the vertex fetch, because the registry leaves no layout of its own. Declared before
    // the draws move into the exec lambda.
    std::vector<std::pair<RenderGraph::RGBuffer, RenderGraph::RGBufferRead>> bufferReads;
    bufferReads.reserve(draws.size() * 4u);
    if (plant != draws.end() && targets.PlantLight.IsValid() && plant->Instances.IsValid())
    {
        bufferReads.emplace_back(frame.ImportExternalBuffer("Outline.Instances", plant->Instances),
                                 RenderGraph::RGBufferRead::Storage);
        if (plant->RenderedLevels.IsValid())
            bufferReads.emplace_back(frame.ImportExternalBuffer("Outline.RenderedLevels", plant->RenderedLevels),
                                     RenderGraph::RGBufferRead::Storage);
        if (plant->ImpostorOwners.IsValid())
            bufferReads.emplace_back(frame.ImportExternalBuffer("Outline.ImpostorOwners", plant->ImpostorOwners),
                                     RenderGraph::RGBufferRead::Storage);
        bufferReads.emplace_back(frame.ImportExternalBuffer("Outline.PlantLight", targets.PlantLight),
                                 RenderGraph::RGBufferRead::Uniform);
    }
    for (size_t i = 0; i < draws.size(); ++i)
    {
        const OutlineMaskDraw& draw = draws[i];
        const std::string suffix = std::to_string(i);
        bufferReads.emplace_back(
            frame.ImportExternalBuffer((std::string(passName) + ".Core" + suffix).c_str(), draw.CoreVertices),
            RenderGraph::RGBufferRead::Vertex);
        bufferReads.emplace_back(frame.ImportExternalBuffer((std::string(passName) + ".Index" + suffix).c_str(),
                                                            draw.Indices),
                                 RenderGraph::RGBufferRead::Index);
        if (draw.Colors.IsValid())
            bufferReads.emplace_back(frame.ImportExternalBuffer((std::string(passName) + ".Color" + suffix).c_str(),
                                                                draw.Colors), RenderGraph::RGBufferRead::Vertex);
        if (draw.UV1.IsValid())
            bufferReads.emplace_back(frame.ImportExternalBuffer((std::string(passName) + ".UV1" + suffix).c_str(),
                                                                draw.UV1), RenderGraph::RGBufferRead::Vertex);
        if (draw.Skinned)
        {
            bufferReads.emplace_back(
                frame.ImportExternalBuffer((std::string(passName) + ".Joints" + suffix).c_str(), draw.Joints),
                RenderGraph::RGBufferRead::Vertex);
            bufferReads.emplace_back(
                frame.ImportExternalBuffer((std::string(passName) + ".Weights" + suffix).c_str(), draw.Weights),
                RenderGraph::RGBufferRead::Vertex);
        }
    }
    const RenderGraph::RGPass pass = frame.AddPass(
        passName, phase,
        [&](RenderGraph::RGPassBuilder& p)
        {
            for (const MaskPrograms* programs : {&coverage, &visible})
                for (const GraphicsPipelineId id : {programs->Static, programs->Skinned, programs->AlphaTested, programs->Plant})
                    if (id.IsValid())
                        p.UsePipeline(id);
            RenderGraph::RGAttachmentOps ops{};
            ops.Load = RenderGraph::RGLoadOp::Clear;
            ops.Store = RenderGraph::RGStoreOp::Store;
            if (multisampled.IsValid())
                p.AttachColorResolve(0, multisampled, targets.Mask, ops);
            else
                p.AttachColor(0, targets.Mask, ops);
            if (testsOcclusion)
            {
                RenderGraph::RGAttachmentOps depthOps{};
                depthOps.Load = RenderGraph::RGLoadOp::Load;
                p.AttachDepth(targets.SceneDepth, depthOps, RenderGraph::RGDepthAccess::ReadOnly);
            }
            // The skinned vertex stage binds the atlas directly: this read orders the pass after the skinning.
            if (coverage.Skinned.IsValid() && palette.Graph.IsValid())
                p.Read(palette.Graph, RenderGraph::RGBufferRead::Storage);
            for (const auto& read : bufferReads)
                p.Read(read.first, read.second);
        },
        [draws = std::move(draws), coverage, visible, alphaSampler, viewport](RenderGraph::RGContext& ctx)
        {
            if (!ctx.Cmd || !ctx.GetDevice())
                return;
            ctx.Cmd->SetViewport(static_cast<float>(viewport.X), static_cast<float>(viewport.Y),
                                 static_cast<float>(viewport.Width), static_cast<float>(viewport.Height));
            ctx.Cmd->SetScissor(viewport.X, viewport.Y, viewport.Width, viewport.Height);
            RecordMaskDraws(ctx, draws, coverage, alphaSampler);
            if (visible.Static.IsValid())
                RecordMaskDraws(ctx, draws, visible, alphaSampler);
        });
    return pass.IsValid();
}

bool OutlineRenderer::DeclareComposite(RenderGraph::RGFrame& frame, RenderGraph::RGTexture target,
                                       RenderGraph::RGTexture mask, const OutlineStyle& style,
                                       SamplerHandle linearClamp, const char* passName, int32_t phase,
                                       RenderGraph::RGBuffer* outIndirectDrawArgs, bool forceFullscreen)
{
    if (outIndirectDrawArgs)
        *outIndirectDrawArgs = {};
    IDevice* device = frame.Device();
    if (!device || !target.IsValid() || !mask.IsValid() || !linearClamp.IsValid())
        return false;

    const RenderGraph::RGResourceDesc& targetDesc = frame.Graph().ResourceDesc(target.Id);
    const RenderGraph::RGResourceDesc& maskDesc = frame.Graph().ResourceDesc(mask.Id);
    const uint32_t width = std::max(targetDesc.Width, 1u);
    const uint32_t height = std::max(targetDesc.Height, 1u);
    const uint32_t maskWidth = std::max(maskDesc.Width, 1u);
    const uint32_t maskHeight = std::max(maskDesc.Height, 1u);

    CompositePush push{};
    push.Color[0] = style.Color.r;
    push.Color[1] = style.Color.g;
    push.Color[2] = style.Color.b;
    push.Color[3] = style.Color.a;
    push.TexelSize[0] = 1.0f / static_cast<float>(maskWidth);
    push.TexelSize[1] = 1.0f / static_cast<float>(maskHeight);
    // The shader searches the mask in mask texels: a mask smaller than the target takes a thinner radius.
    push.Radius = std::max(style.Thickness, kMinThickness);
    if (maskWidth != width)
        push.Radius *= static_cast<float>(maskWidth) / static_cast<float>(width);
    push.VisibleStrength = Math::Clamp01(style.VisibleStrength);
    push.HiddenStrength = Math::Clamp01(style.HiddenStrength);
    push.BlendPlantEdges = style.BlendPlantEdges ? 1.0f : 0.0f;

    const ComputePipelineId classifyPipeline = forceFullscreen ? ComputePipelineId{} : TileClassifyPipeline(*device);
    const GraphicsPipelineId tileCompositePipeline =
        forceFullscreen ? GraphicsPipelineId{} : TileCompositePipeline(*device);
    if (classifyPipeline.IsValid() && tileCompositePipeline.IsValid())
    {
        const uint32_t tilesX = (width + 7u) / 8u;
        const uint32_t tilesY = (height + 7u) / 8u;
        const uint32_t tileCount = tilesX * tilesY;
        const uint32_t maskTilesX = (maskWidth + 7u) / 8u;
        const uint32_t maskTilesY = (maskHeight + 7u) / 8u;
        const size_t tileBufferBytes = static_cast<size_t>(tileCount) * sizeof(uint32_t);
        constexpr size_t kDrawArgsBytes = 4u * sizeof(uint32_t);

        const std::string claimedName = std::string(passName) + ".TileClaimed";
        BufferDesc claimedDesc{};
        claimedDesc.size = tileBufferBytes;
        claimedDesc.usage = static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::TransferDst);
        claimedDesc.memoryUsage = BufferMemoryUsage::DeviceLocal;
        claimedDesc.debugName = claimedName.c_str();
        const RenderGraph::RGBuffer tileClaimed = frame.CreateBuffer(claimedName.c_str(), claimedDesc);

        const std::string listName = std::string(passName) + ".TileList";
        BufferDesc listDesc{};
        listDesc.size = tileBufferBytes;
        listDesc.usage = static_cast<uint32_t>(BufferUsage::Storage);
        listDesc.memoryUsage = BufferMemoryUsage::DeviceLocal;
        listDesc.debugName = listName.c_str();
        const RenderGraph::RGBuffer tileList = frame.CreateBuffer(listName.c_str(), listDesc);

        const std::string argsName = std::string(passName) + ".DrawArgs";
        BufferDesc argsDesc{};
        argsDesc.size = kDrawArgsBytes;
        argsDesc.usage = static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::Indirect |
                                               BufferUsage::TransferDst | BufferUsage::TransferSrc);
        argsDesc.memoryUsage = BufferMemoryUsage::DeviceLocal;
        argsDesc.debugName = argsName.c_str();
        const RenderGraph::RGBuffer drawArgs = frame.CreateBuffer(argsName.c_str(), argsDesc);

        const RenderGraph::RGUploadRing::Alloc initUpload = frame.AllocUpload(kDrawArgsBytes);
        if (tileClaimed.IsValid() && tileList.IsValid() && drawArgs.IsValid() && initUpload.Valid())
        {
            const std::array<uint32_t, 4> initDraw{6u, 0u, 0u, 0u};
            std::memcpy(initUpload.Ptr, initDraw.data(), kDrawArgsBytes);

            const std::string prepareName = std::string(passName) + ".PrepareTiles";
            const RenderGraph::RGPass preparePass = frame.AddPass(
                prepareName.c_str(), phase,
                [&](RenderGraph::RGPassBuilder& p)
                {
                    p.Write(tileClaimed, RenderGraph::RGBufferWrite::CopyDst);
                    p.Write(drawArgs, RenderGraph::RGBufferWrite::CopyDst);
                },
                [tileClaimed, drawArgs, tileBufferBytes, initUpload](RenderGraph::RGContext& ctx)
                {
                    if (!ctx.Cmd)
                        return;
                    const BufferHandle claimedBuf = ctx.GetBuffer(tileClaimed);
                    const BufferHandle argsBuf = ctx.GetBuffer(drawArgs);
                    if (!claimedBuf.IsValid() || !argsBuf.IsValid())
                        return;
                    ctx.Cmd->FillBuffer(claimedBuf, 0u, tileBufferBytes, 0u);
                    ctx.Cmd->CopyBuffer(initUpload.Buffer, argsBuf, 16u, initUpload.Offset, 0u);
                });

            TileClassifyPush classifyPush{};
            classifyPush.MaskSize[0] = maskWidth;
            classifyPush.MaskSize[1] = maskHeight;
            classifyPush.TargetSize[0] = width;
            classifyPush.TargetSize[1] = height;
            classifyPush.TargetTiles[0] = tilesX;
            classifyPush.TargetTiles[1] = tilesY;
            classifyPush.MaskReachTexels =
                static_cast<uint32_t>(std::min(std::ceil(std::max(push.Radius + 1.0f, 2.0f)), 16.0f)) + 1u;

            const std::string classifyName = std::string(passName) + ".ClassifyTiles";
            const RenderGraph::RGPass classifyPass = frame.AddComputePass(
                classifyName.c_str(), phase,
                [&](RenderGraph::RGPassBuilder& p)
                {
                    p.UsePipeline(classifyPipeline);
                    p.Read(mask, RenderGraph::RGTextureRead::Sampled);
                    p.Write(tileClaimed, RenderGraph::RGBufferWrite::Storage);
                    p.Write(tileList, RenderGraph::RGBufferWrite::Storage);
                    p.Write(drawArgs, RenderGraph::RGBufferWrite::Storage);
                },
                [classifyPipeline, mask, tileClaimed, tileList, drawArgs, linearClamp, classifyPush, tileBufferBytes,
                 maskTilesX, maskTilesY](RenderGraph::RGContext& ctx)
                {
                    CommandList* cl = ctx.Cmd;
                    IDevice* dev = ctx.GetDevice();
                    if (!cl || !dev)
                        return;
                    const TextureHandle maskTexture = ctx.GetTexture(mask);
                    const BufferHandle claimedBuf = ctx.GetBuffer(tileClaimed);
                    const BufferHandle listBuf = ctx.GetBuffer(tileList);
                    const BufferHandle argsBuf = ctx.GetBuffer(drawArgs);
                    const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(classifyPipeline);
                    if (!maskTexture.IsValid() || !claimedBuf.IsValid() || !listBuf.IsValid() ||
                        !argsBuf.IsValid() || !pipe.IsValid())
                        return;
                    const std::array<DescriptorWrite, 4> writes{{
                        {.Binding = 0u,
                         .Type = DescriptorType::CombinedImageSampler,
                         .Texture = maskTexture,
                         .Sampler = linearClamp},
                        {.Binding = 1u,
                         .Type = DescriptorType::StorageBuffer,
                         .Buffer = claimedBuf,
                         .Offset = 0u,
                         .Range = tileBufferBytes},
                        {.Binding = 2u,
                         .Type = DescriptorType::StorageBuffer,
                         .Buffer = listBuf,
                         .Offset = 0u,
                         .Range = tileBufferBytes},
                        {.Binding = 3u,
                         .Type = DescriptorType::StorageBuffer,
                         .Buffer = argsBuf,
                         .Offset = 0u,
                         .Range = 16u},
                    }};
                    const DescriptorSetHandle set = dev->GetOrCreateDescriptorSet(
                        TileClassifySetLayout(), writes, "Outline_TileClassify_Set");
                    if (!set.IsValid())
                        return;
                    cl->SetPipeline(pipe);
                    cl->BindDescriptorSet(0, set, pipe);
                    cl->SetPushConstants(classifyPush);
                    cl->Dispatch(maskTilesX, maskTilesY, 1u);
                });

            push.TargetSize[0] = static_cast<float>(width);
            push.TargetSize[1] = static_cast<float>(height);
            const RenderGraph::RGPass pass = frame.AddPass(
                passName, phase,
                [&](RenderGraph::RGPassBuilder& p)
                {
                    RenderGraph::RGAttachmentOps ops{};
                    ops.Load = RenderGraph::RGLoadOp::Load;
                    ops.Store = RenderGraph::RGStoreOp::Store;
                    p.UsePipeline(tileCompositePipeline);
                    p.AttachColor(0, target, ops);
                    p.Read(mask, RenderGraph::RGTextureRead::Sampled);
                    p.Read(tileList, RenderGraph::RGBufferRead::Storage);
                    p.Read(drawArgs, RenderGraph::RGBufferRead::Indirect);
                },
                [tileCompositePipeline, mask, tileList, drawArgs, push, linearClamp, width, height,
                 tileBufferBytes](RenderGraph::RGContext& ctx)
                {
                    CommandList* cl = ctx.Cmd;
                    IDevice* dev = ctx.GetDevice();
                    if (!cl || !dev)
                        return;
                    const TextureHandle maskTexture = ctx.GetTexture(mask);
                    const BufferHandle listBuf = ctx.GetBuffer(tileList);
                    const BufferHandle argsBuf = ctx.GetBuffer(drawArgs);
                    const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(tileCompositePipeline);
                    if (!maskTexture.IsValid() || !listBuf.IsValid() || !argsBuf.IsValid() || !pipe.IsValid())
                        return;
                    const std::array<DescriptorWrite, 2> writes{{
                        {.Binding = 0u,
                         .Type = DescriptorType::CombinedImageSampler,
                         .Texture = maskTexture,
                         .Sampler = linearClamp},
                        {.Binding = 1u,
                         .Type = DescriptorType::StorageBuffer,
                         .Buffer = listBuf,
                         .Offset = 0u,
                         .Range = tileBufferBytes},
                    }};
                    const DescriptorSetHandle set = dev->GetOrCreateDescriptorSet(
                        TileCompositeSetLayout(), writes, "Outline_TileComposite_Set");
                    if (!set.IsValid())
                        return;
                    cl->SetPipeline(pipe);
                    cl->BindDescriptorSet(0, set, pipe);
                    cl->SetPushConstants(push);
                    cl->SetViewport(0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height));
                    cl->SetScissor(0, 0, static_cast<int>(width), static_cast<int>(height));
                    cl->DrawIndirect(argsBuf, 1u, 16u);
                });

            if (preparePass.IsValid() && classifyPass.IsValid() && pass.IsValid())
            {
                if (outIndirectDrawArgs)
                    *outIndirectDrawArgs = drawArgs;
                return true;
            }
        }
    }

    const GraphicsPipelineId pipeline = CompositePipeline(*device);
    if (!pipeline.IsValid())
        return false;

    const RenderGraph::RGPass pass = frame.AddPass(
        passName, phase,
        [&](RenderGraph::RGPassBuilder& p)
        {
            RenderGraph::RGAttachmentOps ops{};
            ops.Load = RenderGraph::RGLoadOp::Load;
            ops.Store = RenderGraph::RGStoreOp::Store;
            p.UsePipeline(pipeline);
            p.AttachColor(0, target, ops);
            p.Read(mask, RenderGraph::RGTextureRead::Sampled);
        },
        [pipeline, mask, push, linearClamp, width, height](RenderGraph::RGContext& ctx)
        {
            CommandList* cl = ctx.Cmd;
            IDevice* dev = ctx.GetDevice();
            if (!cl || !dev)
                return;
            const TextureHandle maskTexture = ctx.GetTexture(mask);
            const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(pipeline);
            if (!maskTexture.IsValid() || !pipe.IsValid())
                return;
            const DescriptorWrite write{.Binding = kMaskBinding,
                                        .Type = DescriptorType::CombinedImageSampler,
                                        .Texture = maskTexture,
                                        .Sampler = linearClamp};
            const DescriptorSetHandle set =
                dev->GetOrCreateDescriptorSet(CompositeSetLayout(), {&write, 1}, "Outline_Composite_Set");
            if (!set.IsValid())
                return;
            cl->SetPipeline(pipe);
            cl->BindDescriptorSet(0, set, pipe);
            cl->SetPushConstants(push);
            cl->SetViewport(0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height));
            cl->SetScissor(0, 0, static_cast<int>(width), static_cast<int>(height));
            cl->Draw(3, 1);
        });
    return pass.IsValid();
}

} // namespace GameEngine::Rendering::Passes
