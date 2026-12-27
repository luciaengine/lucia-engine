#include "Engine/Rendering/Pipeline/Nodes/ComicOutlineNode.h"

#include "Components/Animation/SkeletonRef.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/SceneViewHidden.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Entity.h"
#include "ECS/World.h"
#include "ECSModules/Rendering/SkeletonStore.h"
#include "Engine/Rendering/MeshGPURegistry.h"
#include "Engine/Rendering/Pipeline/PipelineResourceNames.h"
#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/Pipeline/ViewExposureHistory.h"
#include "Engine/Rendering/PostProcessSettings.h"
#include "Engine/Rendering/RenderOrigin.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/TextureService.h"
#include "Engine/Rendering/ViewRegistry.h"
#include "Logger/Logger.h"
#include "Mathematics/Matrix4x4.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/PassPhase.h"
#include "Rendering/Core/Pipeline/PipelineDescTranslator.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/Geometry/VertexAttributeFlags.h"
#include "Rendering/Materials/Shader/ShaderLayoutShape.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"

#include <glm/glm.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{
using namespace ::GameEngine::Rendering;

namespace
{

struct ComicAnchorPush
{
    float ViewProjectionModel[16];
    uint32_t RenderLayerMask = 0xFFFFFFFFu;
    uint32_t SkinPaletteOffset = 0u;
    uint32_t ObjectId = 0u;
    uint32_t Pad1 = 0u;
};
static_assert(sizeof(ComicAnchorPush) == 80u, "ComicAnchorPush must match comic_anchor.vert push_constant");

struct ComicOutlineParamsGPU
{
    float Color[4];
    float Intensity;
    float MinWidth;
    float MaxWidth;
    float WidthVariation;
    float DepthSensitivity;
    float NormalSensitivity;
    float LumaSensitivity;
    float GapAmount;
    float GapScale;
    float GapSoftness;
    float GapSpacingRandomness;
    float GapWidthRandomness;
    int32_t GapPattern;
    int32_t GapCustomPattern;
    float Irregularity;
    float DistanceFadeStart;
    float DistanceFadeEnd;
    float SilhouettePriority;
    float ShadowWeight;
    float PencilGrain;
    float HatchIntensity;
    float HatchDensity;
    float HatchShadowThreshold;
    float HatchCrossThreshold;
    float HatchAngle;
    float HatchBreakup;
    float PaperGrain;
    int32_t BlendMode;
    int32_t AnchorSpace;
    uint32_t OutlineLayers;
    uint32_t HatchLayers;
    float LineSmoothing;
    int32_t DistanceFadeEnabled;
    float DistanceMinOpacity;
    float DistanceThinning;
    int32_t HdrInput;
    int32_t HasAnchor;
    int32_t CompareSceneDepth;
    float ObjectIdSensitivity;
    float ColorSensitivity;
    float CreaseOpacity;
    float SurfaceTint;
    float DistanceColorR;
    float DistanceColorG;
    float DistanceColorB;
    float DistanceColorBlend;
    float HatchFlatSuppress;
    int32_t Pad0;
};
static_assert(sizeof(ComicOutlineParamsGPU) % 16u == 0u, "ComicOutlineParamsGPU must be std140 aligned");
static_assert(sizeof(ComicOutlineParamsGPU) == 208u, "ComicOutlineParamsGPU must match comic_outline UBO layout");

struct AnchorDrawItem
{
    Mathematics::Matrix4x4 ViewProjectionModel{};
    uint32_t RenderLayerMask = 0xFFFFFFFFu;
    uint32_t SkinPaletteOffset = 0u;
    uint32_t ObjectId = 0u;
    bool Skinned = false;
    BufferHandle CoreVertices{};
    BufferHandle Joints{};
    BufferHandle Weights{};
    BufferHandle Indices{};
    IndexType IndexTypeVal = IndexType::Uint32;
    uint32_t IndexCount = 0u;
    uint32_t FirstIndex = 0u;
    int32_t VertexOffset = 0;
};

void FillComicOutlineParams(const PostProcessSettings& pp, bool hdrInput, bool hasAnchor, ComicOutlineParamsGPU& out)
{
    out = {};
    out.Color[0] = pp.ComicOutlineColorR;
    out.Color[1] = pp.ComicOutlineColorG;
    out.Color[2] = pp.ComicOutlineColorB;
    out.Color[3] = pp.ComicOutlineColorA;
    out.Intensity = pp.ComicOutlineIntensity;
    out.MinWidth = pp.ComicOutlineMinWidth;
    out.MaxWidth = pp.ComicOutlineMaxWidth;
    out.WidthVariation = pp.ComicOutlineWidthVariation;
    out.DepthSensitivity = pp.ComicOutlineDepthSensitivity;
    out.NormalSensitivity = pp.ComicOutlineNormalSensitivity;
    out.LumaSensitivity = pp.ComicOutlineLumaSensitivity;
    out.GapAmount = pp.ComicOutlineGapAmount;
    out.GapScale = pp.ComicOutlineGapScale;
    out.GapSoftness = pp.ComicOutlineGapSoftness;
    out.GapSpacingRandomness = pp.ComicOutlineGapSpacingRandomness;
    out.GapWidthRandomness = pp.ComicOutlineGapWidthRandomness;
    out.GapPattern = pp.ComicOutlineGapPattern;
    out.GapCustomPattern = pp.ComicOutlineGapCustomPattern;
    out.Irregularity = pp.ComicOutlineIrregularity;
    out.DistanceFadeStart = pp.ComicOutlineDistanceFadeStart;
    out.DistanceFadeEnd = pp.ComicOutlineDistanceFadeEnd;
    out.SilhouettePriority = pp.ComicOutlineSilhouettePriority;
    out.ShadowWeight = pp.ComicOutlineShadowWeight;
    out.PencilGrain = pp.ComicOutlinePencilGrain;
    out.HatchIntensity = pp.ComicOutlineHatchIntensity;
    out.HatchDensity = pp.ComicOutlineHatchDensity;
    out.HatchShadowThreshold = pp.ComicOutlineHatchShadowThreshold;
    out.HatchCrossThreshold = pp.ComicOutlineHatchCrossThreshold;
    out.HatchAngle = pp.ComicOutlineHatchAngle;
    out.HatchBreakup = pp.ComicOutlineHatchBreakup;
    out.PaperGrain = pp.ComicOutlinePaperGrain;
    out.BlendMode = pp.ComicOutlineBlendMode;
    out.AnchorSpace = pp.ComicOutlineAnchorSpace;
    out.OutlineLayers = static_cast<uint32_t>(pp.ComicOutlineOutlineLayers);
    out.HatchLayers = static_cast<uint32_t>(pp.ComicOutlineHatchLayers);
    out.LineSmoothing = pp.ComicOutlineLineSmoothing;
    out.DistanceFadeEnabled = pp.ComicOutlineDistanceFadeEnabled;
    out.DistanceMinOpacity = pp.ComicOutlineDistanceMinOpacity;
    out.DistanceThinning = pp.ComicOutlineDistanceThinning;
    out.HdrInput = hdrInput ? 1 : 0;
    out.HasAnchor = hasAnchor ? 1 : 0;
    out.ObjectIdSensitivity = pp.ComicOutlineObjectIdSensitivity;
    out.ColorSensitivity = pp.ComicOutlineColorSensitivity;
    out.CreaseOpacity = pp.ComicOutlineCreaseOpacity;
    out.SurfaceTint = pp.ComicOutlineSurfaceTint;
    out.DistanceColorR = pp.ComicOutlineDistanceColorR;
    out.DistanceColorG = pp.ComicOutlineDistanceColorG;
    out.DistanceColorB = pp.ComicOutlineDistanceColorB;
    out.DistanceColorBlend = pp.ComicOutlineDistanceColorBlend;
    out.HatchFlatSuppress = pp.ComicOutlineHatchFlatSuppress;
}

bool LoadGraphicsPkg(IDevice& device, const char* path, ShaderPackage& outPkg)
{
    std::string err;
    if (!LoadShaderPkg(path, device.PreferredShaderSource(), outPkg, &err))
    {
        Logger::Log::Warning("ComicOutlineNode: failed to load {}: {}", path, err);
        return false;
    }
    const auto vs = outPkg.stageBytes.find("vs");
    const auto fs = outPkg.stageBytes.find("fs");
    return vs != outPkg.stageBytes.end() && !vs->second.empty() &&
           fs != outPkg.stageBytes.end() && !fs->second.empty();
}

bool LoadComputePkg(IDevice& device, const char* path, ShaderPackage& outPkg)
{
    std::string err;
    if (!LoadShaderPkg(path, device.PreferredShaderSource(), outPkg, &err))
    {
        Logger::Log::Warning("ComicOutlineNode: failed to load {}: {}", path, err);
        return false;
    }
    const auto cs = outPkg.stageBytes.find("cs");
    return cs != outPkg.stageBytes.end() && !cs->second.empty();
}

void AddAnchorVertexStreams(PipelineDesc& pd, bool skinned)
{
    pd.vertexBindings.push_back({0u, 32u, 0u});
    pd.vertexAttributes.push_back({0u, 0u, Format::R32G32B32_FLOAT, 0u});
    if (skinned)
    {
        pd.vertexBindings.push_back({4u, 4u * sizeof(uint16_t), 0u});
        pd.vertexAttributes.push_back({6u, 4u, Format::R16G16B16A16_UINT, 0u});
        pd.vertexBindings.push_back({5u, 4u * sizeof(float), 0u});
        pd.vertexAttributes.push_back({7u, 5u, Format::R32G32B32A32_FLOAT, 0u});
    }
}

void CollectAnchorDraws(ECS::World& world,
                        const ViewDesc& view,
                        RenderServices& services,
                        const CameraData& camera,
                        std::vector<AnchorDrawItem>& outDraws)
{
    outDraws.clear();
    const auto& meshes = services.GetMeshGPURegistry();
    const RenderLayerMask viewMask = view.ActiveRenderLayerMask();
    const bool dropHidden = view.DropsEditorHidden();

    world.Query<ECS::Read<Components::WorldTransform>, ECS::Read<Components::MeshRenderer>>().Each(
        [&](ECS::EntityHandle entity, const Components::WorldTransform& wt, const Components::MeshRenderer& mr)
        {
            if (mr.shadowCasting == Components::ShadowCasting::ShadowsOnly)
                return;
            if (!mr.RenderLayers.Intersects(viewMask))
                return;
            if (!world.IsComponentEnabled(entity, ECS::GetComponentTypeId<Components::MeshRenderer>()))
                return;
            if (dropHidden && (world.HasComponent<Components::SceneViewHidden>(entity) ||
                               world.HasComponent<Components::SceneViewHiddenInHierarchy>(entity)))
            {
                return;
            }
            if (!ECS::Entity(&world, entity).IsEnabledInHierarchy())
                return;

            const MeshGPUHandle handle(mr.meshGpuHandleId);
            if (!handle.IsValid())
                return;
            const Rendering::MeshGPUEntry* entry = meshes.Find(handle);
            if (!entry || entry->indexCount == 0u)
                return;
            Rendering::MeshGPUEntryBindings bindings{};
            if (!meshes.TryGetDrawableBindings(*entry, bindings))
                return;

            AnchorDrawItem item{};
            item.RenderLayerMask = mr.RenderLayers.Bits;
            item.ObjectId = static_cast<uint32_t>(entity.Index) + 1u;
            item.Skinned = Rendering::IsSkinned(entry->vertexFlags) && bindings.jointsVB.IsValid() &&
                           bindings.weightsVB.IsValid();
            if (item.Skinned)
            {
                const auto* skel = world.GetComponent<Components::SkeletonRef>(entity);
                if (skel && skel->runtimeId != 0)
                    if (const auto* rt = SkeletonStore::Instance().GetRuntime(skel->runtimeId))
                        item.SkinPaletteOffset = rt->AtlasPaletteOffsetBones;
            }

            const glm::mat4 model = wt.ToMatrix4x4(ViewRelativePoint(camera, wt.GetPosition())).GetGLM();
            item.ViewProjectionModel = Mathematics::Matrix4x4(camera.viewProjRel.GetGLM() * model);
            item.CoreVertices = bindings.coreVB;
            item.Joints = bindings.jointsVB;
            item.Weights = bindings.weightsVB;
            item.Indices = bindings.indexBuffer;
            item.IndexTypeVal = static_cast<IndexType>(entry->indexType);
            item.IndexCount = entry->indexCount;
            item.FirstIndex = entry->firstIndex;
            item.VertexOffset = static_cast<int32_t>(entry->vertexOffset);
            outDraws.push_back(item);
        });
}

} // namespace

bool ComicOutlineNode::Initialize(std::string nodeId, std::string nodeJson, std::string* outError)
{
    m_Id = std::move(nodeId);
    if (nodeJson.empty())
        return true;

    try
    {
        const nlohmann::json j = nlohmann::json::parse(nodeJson);
        if (j.is_object())
        {
            if (j.contains("input") && j["input"].is_string())
                m_InputKey = j["input"].get<std::string>();
            if (j.contains("depth") && j["depth"].is_string())
                m_DepthKey = j["depth"].get<std::string>();
            if (j.contains("normalRoughness") && j["normalRoughness"].is_string())
                m_NormalKey = j["normalRoughness"].get<std::string>();
            if (j.contains("output") && j["output"].is_string())
                m_OutputKey = j["output"].get<std::string>();
            if (j.contains("hdrInput") && j["hdrInput"].is_boolean())
                m_HdrInput = j["hdrInput"].get<bool>();
        }
    }
    catch (const std::exception& e)
    {
        if (outError)
            *outError = std::string("ComicOutline node JSON parse failed: ") + e.what();
        return false;
    }
    return true;
}

bool ComicOutlineNode::EnsurePipelines(IDevice& device)
{
    if (m_PipelinesAttempted)
        return m_PipelinesReady;
    m_PipelinesAttempted = true;

    ShaderPackage anchorStaticPkg{}, anchorSkinnedPkg{}, idResolvePkg{}, edgesPkg{}, outlinePkg{};
    if (!LoadGraphicsPkg(device, "Shaders/comic_anchor.shaderpkg", anchorStaticPkg) ||
        !LoadGraphicsPkg(device, "Shaders/comic_anchor_skinned.shaderpkg", anchorSkinnedPkg) ||
        !LoadComputePkg(device, "Shaders/comic_anchor_id_resolve.shaderpkg", idResolvePkg) ||
        !LoadGraphicsPkg(device, "Shaders/comic_outline_edges.shaderpkg", edgesPkg) ||
        !LoadGraphicsPkg(device, "Shaders/comic_outline.shaderpkg", outlinePkg))
    {
        return false;
    }

    // 1. Static ComicAnchor pipeline.
    {
        PipelineDesc pd{};
        pd.type = PipelineType::Graphics;
        pd.vertexShader = anchorStaticPkg.stageBytes.at("vs");
        pd.pixelShader = anchorStaticPkg.stageBytes.at("fs");
        AddAnchorVertexStreams(pd, false);
        pd.pushConstantRanges = {{.size = static_cast<uint32_t>(sizeof(ComicAnchorPush)),
                                  .stagesMask = kShaderStageVertex}};
        pd.EnableDepthTest(true, CompareOp::GreaterOrEqual);
        pd.depthStencilState.depthWriteEnable = false;
        pd.SetCullingMode(CullModeFlagBits::Back);
        pd.AddDynamicState(DynamicState::Viewport);
        pd.AddDynamicState(DynamicState::Scissor);
        pd.debugName = "ComicAnchor.Static";
        m_AnchorStaticPipeId = PipelineDescTranslator::InternGraphics(device, pd);
    }

    // 2. Skinned ComicAnchor pipeline.
    {
        DescriptorSetLayoutDesc set0{};
        set0.bindings = {
            {12u, DescriptorType::StorageBuffer, 1u, kShaderStageVertex}, // BonePaletteAtlas
        };
        set0.debugName = "ComicAnchor.Skinned.Set0";
        m_AnchorSkinnedSet0Desc = {};
        m_AnchorSkinnedSet0Desc.layout = set0;
        m_AnchorSkinnedSet0Desc.transient = true;
        m_AnchorSkinnedSet0Desc.debugName = "ComicAnchor.Skinned.Set0.DS";

        PipelineDesc pd{};
        pd.type = PipelineType::Graphics;
        pd.vertexShader = anchorSkinnedPkg.stageBytes.at("vs");
        pd.pixelShader = anchorSkinnedPkg.stageBytes.at("fs");
        pd.descriptorSetLayouts.push_back(set0);
        AddAnchorVertexStreams(pd, true);
        pd.pushConstantRanges = {{.size = static_cast<uint32_t>(sizeof(ComicAnchorPush)),
                                  .stagesMask = kShaderStageVertex}};
        pd.EnableDepthTest(true, CompareOp::GreaterOrEqual);
        pd.depthStencilState.depthWriteEnable = false;
        pd.SetCullingMode(CullModeFlagBits::Back);
        pd.AddDynamicState(DynamicState::Viewport);
        pd.AddDynamicState(DynamicState::Scissor);
        pd.debugName = "ComicAnchor.Skinned";
        m_AnchorSkinnedPipeId = PipelineDescTranslator::InternGraphics(device, pd);
    }

    // 3. MSAA R32_UINT layer-mask resolve compute pipeline.
    {
        DescriptorSetLayoutDesc set0{};
        set0.bindings = {
            {0u, DescriptorType::CombinedImageSampler, 1u, kShaderStageCompute},
            {1u, DescriptorType::StorageImage, 1u, kShaderStageCompute},
        };
        set0.bindings[0].imageFilterableFloat = false;
        set0.debugName = "ComicAnchor.IdResolve.Set0";
        ApplyMetaImageShapeToLayout(idResolvePkg.meta, set0);
        m_IdResolveSet0Desc = {};
        m_IdResolveSet0Desc.layout = set0;
        m_IdResolveSet0Desc.transient = true;
        m_IdResolveSet0Desc.debugName = "ComicAnchor.IdResolve.Set0.DS";

        ComputePipelineDesc cd{};
        cd.ComputeShader = std::make_shared<const std::vector<uint8_t>>(idResolvePkg.stageBytes.at("cs"));
        cd.DescriptorSetLayouts.push_back(device.InternDescriptorSetLayout(set0));
        cd.PushConstants = PushConstantRange{.Offset = 0u, .Size = 8u, .StageMask = kShaderStageCompute};
        cd.DebugName = "ComicAnchor.IdResolve";
        m_IdResolvePipeId = device.InternComputePipeline(std::move(cd));
    }

    // 4. Fullscreen ComicOutline edge-detection pass.
    {
        DescriptorSetLayoutDesc set0{};
        set0.bindings = {
            {0u, DescriptorType::CombinedImageSampler, 1u, kShaderStageFragment}, // uSceneColor
            {1u, DescriptorType::CombinedImageSampler, 1u, kShaderStageFragment}, // uDepth
            {2u, DescriptorType::CombinedImageSampler, 1u, kShaderStageFragment}, // uNormalRoughness
            {3u, DescriptorType::CombinedImageSampler, 1u, kShaderStageFragment}, // uLayerMask (rg32ui)
            {4u, DescriptorType::UniformBuffer, 1u, kShaderStageFragment},        // ViewParams
            {5u, DescriptorType::UniformBuffer, 1u, kShaderStageFragment},        // ComicOutlineParams
            {6u, DescriptorType::StorageBuffer, 1u, kShaderStageFragment},        // ExposureHistory
            {7u, DescriptorType::CombinedImageSampler, 1u, kShaderStageFragment}, // uSceneDepth
        };
        set0.bindings[0].imageFilterableFloat = true;
        set0.bindings[1].imageFilterableFloat = false;
        set0.bindings[2].imageFilterableFloat = false;
        set0.bindings[3].imageFilterableFloat = false;
        set0.bindings[7].imageFilterableFloat = false;
        set0.debugName = "ComicOutline.Edges.Set0";
        ApplyMetaImageShapeToLayout(edgesPkg.meta, set0);
        m_EdgesSet0Desc = {};
        m_EdgesSet0Desc.layout = set0;
        m_EdgesSet0Desc.transient = true;
        m_EdgesSet0Desc.debugName = "ComicOutline.Edges.Set0.DS";

        PipelineDesc pd{};
        pd.type = PipelineType::Graphics;
        pd.vertexShader = edgesPkg.stageBytes.at("vs");
        pd.pixelShader = edgesPkg.stageBytes.at("fs");
        pd.descriptorSetLayouts.push_back(set0);
        pd.rasterizationSamples = 1u;
        pd.EnableDepthTest(false, CompareOp::Always);
        pd.depthStencilState.depthWriteEnable = false;
        pd.SetCullingMode(CullModeFlagBits::None);
        pd.AddDynamicState(DynamicState::Viewport);
        pd.AddDynamicState(DynamicState::Scissor);
        pd.debugName = "ComicOutline.Edges";
        m_EdgesPipeId = PipelineDescTranslator::InternGraphics(device, pd);
    }

    // 5. Fullscreen ComicOutline composite pipeline.
    {
        DescriptorSetLayoutDesc set0{};
        set0.bindings = {
            {0u, DescriptorType::CombinedImageSampler, 1u, kShaderStageFragment}, // uSceneColor
            {1u, DescriptorType::CombinedImageSampler, 1u, kShaderStageFragment}, // uDepth
            {2u, DescriptorType::CombinedImageSampler, 1u, kShaderStageFragment}, // uNormalRoughness
            {3u, DescriptorType::CombinedImageSampler, 1u, kShaderStageFragment}, // uObjectAnchor
            {4u, DescriptorType::CombinedImageSampler, 1u, kShaderStageFragment}, // uLayerMask (rg32ui)
            {5u, DescriptorType::UniformBuffer, 1u, kShaderStageFragment},        // ViewParams
            {6u, DescriptorType::UniformBuffer, 1u, kShaderStageFragment},        // ComicOutlineParams
            {7u, DescriptorType::StorageBuffer, 1u, kShaderStageFragment},        // ExposureHistory
            {8u, DescriptorType::CombinedImageSampler, 1u, kShaderStageFragment}, // uSceneDepth
            {9u, DescriptorType::CombinedImageSampler, 1u, kShaderStageFragment}, // uEdges
        };
        set0.bindings[0].imageFilterableFloat = true;
        set0.bindings[1].imageFilterableFloat = false;
        set0.bindings[2].imageFilterableFloat = false;
        set0.bindings[3].imageFilterableFloat = false;
        set0.bindings[4].imageFilterableFloat = false;
        set0.bindings[8].imageFilterableFloat = false;
        set0.bindings[9].imageFilterableFloat = true;
        set0.debugName = "ComicOutline.Set0";
        ApplyMetaImageShapeToLayout(outlinePkg.meta, set0);
        m_OutlineSet0Desc = {};
        m_OutlineSet0Desc.layout = set0;
        m_OutlineSet0Desc.transient = true;
        m_OutlineSet0Desc.debugName = "ComicOutline.Set0.DS";

        PipelineDesc pd{};
        pd.type = PipelineType::Graphics;
        pd.vertexShader = outlinePkg.stageBytes.at("vs");
        pd.pixelShader = outlinePkg.stageBytes.at("fs");
        pd.descriptorSetLayouts.push_back(set0);
        pd.rasterizationSamples = 1u;
        pd.EnableDepthTest(false, CompareOp::Always);
        pd.depthStencilState.depthWriteEnable = false;
        pd.SetCullingMode(CullModeFlagBits::None);
        pd.AddDynamicState(DynamicState::Viewport);
        pd.AddDynamicState(DynamicState::Scissor);
        pd.debugName = "ComicOutline.Fullscreen";
        m_OutlinePipeId = PipelineDescTranslator::InternGraphics(device, pd);
    }

    m_PipelinesReady = m_AnchorStaticPipeId.IsValid() && m_AnchorSkinnedPipeId.IsValid() &&
                       m_IdResolvePipeId.IsValid() && m_EdgesPipeId.IsValid() && m_OutlinePipeId.IsValid();
    return m_PipelinesReady;
}

bool ComicOutlineNode::EnsureFallbacks(RenderGraph::RGFrame& frame, IDevice& device,
                                       RenderGraph::RGTexture& outAnchorFallback,
                                       RenderGraph::RGTexture& outMaskFallback)
{
    TextureDesc anchorDesc{};
    anchorDesc.width = 1u;
    anchorDesc.height = 1u;
    anchorDesc.depth = 1u;
    anchorDesc.mipLevels = 1u;
    anchorDesc.arrayLayers = 1u;
    anchorDesc.sampleCount = 1u;
    anchorDesc.format = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
    anchorDesc.usage = static_cast<uint32_t>(TextureUsage::TransferDst | TextureUsage::ShaderResource);
    anchorDesc.persistent = true;
    anchorDesc.debugName = "ComicOutline.AnchorFallback";
    outAnchorFallback = frame.ImportPersistentTexture("ComicOutline.AnchorFallback", anchorDesc);

    TextureDesc maskDesc = anchorDesc;
    maskDesc.format = static_cast<uint32_t>(TextureFormat::R32G32_UINT);
    maskDesc.debugName = "ComicOutline.MaskFallback";
    outMaskFallback = frame.ImportPersistentTexture("ComicOutline.MaskFallback", maskDesc);
    if (!outAnchorFallback.IsValid() || !outMaskFallback.IsValid())
        return false;

    const TextureHandle physA = frame.PhysicalTexture(outAnchorFallback);
    const TextureHandle physM = frame.PhysicalTexture(outMaskFallback);
    if (!physA.IsValid() || !physM.IsValid())
        return false;

    if (!m_FallbacksUploaded || physA != m_LastAnchorFallbackHandle || physM != m_LastMaskFallbackHandle)
    {
        const size_t rowAlign = std::max<size_t>(8u, device.GetCapabilities().textureCopyRowPitchAlignment);
        const auto stA = frame.AllocUpload(rowAlign, std::max<uint64_t>(rowAlign, 16u));
        const auto stM = frame.AllocUpload(rowAlign, std::max<uint64_t>(rowAlign, 16u));
        if (stA.Valid() && stM.Valid())
        {
            std::memset(stA.Ptr, 0, rowAlign);
            std::memset(stM.Ptr, 0, rowAlign);
            const auto rgA = outAnchorFallback;
            const auto rgM = outMaskFallback;
            frame.AddPass(
                "ComicOutline.Fallbacks.Upload", PassPhase::kDefault,
                [rgA, rgM](RenderGraph::RGPassBuilder& p)
                {
                    p.Write(rgA, RenderGraph::RGTextureWrite::CopyDst);
                    p.Write(rgM, RenderGraph::RGTextureWrite::CopyDst);
                },
                [stA, stM, rgA, rgM, rowAlign](RenderGraph::RGContext& ctx)
                {
                    if (!ctx.Cmd)
                        return;
                    if (const auto tA = ctx.GetTexture(rgA); tA.IsValid())
                    {
                        ctx.Cmd->CopyBufferToTextureSubresource(stA.Buffer, tA, 0u, 0u, 1u, 1u,
                                                                stA.Offset, rowAlign, 1u, 0u, 0u, 0u,
                                                                ResourceState::CopyDest);
                    }
                    if (const auto tM = ctx.GetTexture(rgM); tM.IsValid())
                    {
                        ctx.Cmd->CopyBufferToTextureSubresource(stM.Buffer, tM, 0u, 0u, 1u, 1u,
                                                                stM.Offset, rowAlign, 1u, 0u, 0u, 0u,
                                                                ResourceState::CopyDest);
                    }
                });
            frame.MarkPersistentTextureInitialized(outAnchorFallback);
            frame.MarkPersistentTextureInitialized(outMaskFallback);
            m_LastAnchorFallbackHandle = physA;
            m_LastMaskFallbackHandle = physM;
            m_FallbacksUploaded = true;
        }
    }
    return true;
}

void ComicOutlineNode::RequestPipelinesAhead(const ViewPipelinesAhead& ahead)
{
    IDevice* device = ahead.Services.GetDevice();
    if (!device)
        return;
    const PostProcessSettings pp =
        ahead.Services.GetEffectivePostProcessSettings(ahead.View.id, ahead.View.worldId);
    if (!pp.IsComicOutlineActive())
        return;
    if (!EnsurePipelines(*device))
        return;
    if (const auto outKey = ahead.SingleColorTargetKey(m_OutputKey))
        device->RequestGraphicsPipeline(m_OutlinePipeId, *outKey);
}

void ComicOutlineNode::DeclareForView(ViewDeclare& d)
{
    const RenderGraph::RGTexture source = d.ResolveTexture(m_InputKey);
    if (!source.IsValid())
        return;

    const PostProcessSettings pp =
        d.Services.GetEffectivePostProcessSettings(d.View.id, d.View.worldId);
    if (!pp.IsComicOutlineActive())
    {
        if (m_OutputKey != m_InputKey)
            d.PublishTexture(m_OutputKey, source);
        return;
    }

    IDevice* device = d.Services.GetDevice();
    const auto viewParams = d.ResolveBuffer(Names::Res::ViewParams);
    // The ocean draws after the scene depth copy. Reuse its resolve when available, keeping
    // the earlier copy to distinguish covered geometry from the visible surface.
    RenderGraph::RGTexture sceneDepth = d.ResolveTexture(m_DepthKey);
    RenderGraph::RGTexture depthResolved = sceneDepth;
    if (m_DepthKey == Names::View::DepthResolved)
    {
        const auto postOcean = d.FindPublishedViewTexture(d.View.id, Names::View::DepthResolvedPostOcean);
        const auto beforeWater = d.FindPublishedViewTexture(d.View.id, Names::View::DepthBeforeWater);
        if (beforeWater.IsValid() && postOcean.IsValid())
        {
            sceneDepth = beforeWater;
            depthResolved = postOcean;
        }
    }
    const auto sceneDepthRead = sceneDepth.IsValid() ? sceneDepth : depthResolved;
    if (!device || !viewParams.IsValid() || !depthResolved.IsValid() || !EnsurePipelines(*device))
    {
        if (m_OutputKey != m_InputKey)
            d.PublishTexture(m_OutputKey, source);
        return;
    }

    const auto& srcDesc = d.Frame.Graph().ResourceDesc(source.Id);
    const uint32_t vpW = srcDesc.Width;
    const uint32_t vpH = srcDesc.Height;
    if (vpW == 0u || vpH == 0u)
    {
        if (m_OutputKey != m_InputKey)
            d.PublishTexture(m_OutputKey, source);
        return;
    }

    RenderGraph::RGTexture anchorFallback{}, maskFallback{};
    if (!EnsureFallbacks(d.Frame, *device, anchorFallback, maskFallback))
    {
        if (m_OutputKey != m_InputKey)
            d.PublishTexture(m_OutputKey, source);
        return;
    }

    const RenderGraph::RGTexture normalTex = d.ResolveTexture(m_NormalKey);
    const RenderGraph::RGTexture normalRead = normalTex.IsValid() ? normalTex : anchorFallback;

    const bool needAnchor = (pp.ComicOutlineAnchorSpace == 0) ||
                            (static_cast<uint32_t>(pp.ComicOutlineOutlineLayers) != 0xFFFFFFFFu) ||
                            (static_cast<uint32_t>(pp.ComicOutlineHatchLayers) != 0xFFFFFFFFu) ||
                            (pp.ComicOutlineObjectIdSensitivity > 0.001f);

    RenderGraph::RGTexture anchorRead = anchorFallback;
    RenderGraph::RGTexture maskRead = maskFallback;
    bool hasAnchor = false;

    ECS::World* world = needAnchor ? ECS::World::FindLiveWorld(d.View.worldId) : nullptr;
    const RenderGraph::RGTexture prepassDepth = d.ViewDepth.IsValid() ? d.ViewDepth : depthResolved;
    if (needAnchor && world && prepassDepth.IsValid())
    {
        const CameraData camera =
            d.Services.Views().ResolveJitteredCameraData(d.View.id, d.Frame.FrameIndex(), vpW, vpH);
        std::vector<AnchorDrawItem> draws;
        CollectAnchorDraws(*world, d.View, d.Services, camera, draws);
        if (!draws.empty())
        {
            const auto& depthDesc = d.Frame.Graph().ResourceDesc(prepassDepth.Id);
            const uint32_t samples = std::max(depthDesc.SampleCount, 1u);
            const uint32_t anchorW = std::max(depthDesc.Width, 1u);
            const uint32_t anchorH = std::max(depthDesc.Height, 1u);

            TextureDesc anchorDesc{};
            anchorDesc.width = anchorW;
            anchorDesc.height = anchorH;
            anchorDesc.format = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
            anchorDesc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::ShaderResource);
            anchorDesc.sampleCount = 1u;
            anchorDesc.debugName = "ComicOutline.ObjectAnchor";
            const RenderGraph::RGTexture anchorResolved =
                d.Frame.CreateTexture(d.ViewName("ComicOutline.ObjectAnchor").c_str(), anchorDesc);

            TextureDesc maskDesc = anchorDesc;
            maskDesc.format = static_cast<uint32_t>(TextureFormat::R32G32_UINT);
            maskDesc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::ShaderResource |
                                                   TextureUsage::UnorderedAccess);
            maskDesc.debugName = "ComicOutline.LayerMask";
            const RenderGraph::RGTexture maskResolved =
                d.Frame.CreateTexture(d.ViewName("ComicOutline.LayerMask").c_str(), maskDesc);

            RenderGraph::RGTexture anchorMsaa{};
            RenderGraph::RGTexture maskMsaa{};
            if (samples > 1u)
            {
                TextureDesc aMs = anchorDesc;
                aMs.sampleCount = samples;
                aMs.usage = static_cast<uint32_t>(TextureUsage::RenderTarget);
                aMs.debugName = "ComicOutline.ObjectAnchor.Msaa";
                anchorMsaa = d.Frame.CreateTexture(d.ViewName("ComicOutline.ObjectAnchor.Msaa").c_str(), aMs);

                TextureDesc mMs = maskDesc;
                mMs.sampleCount = samples;
                mMs.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::ShaderResource);
                mMs.debugName = "ComicOutline.LayerMask.Msaa";
                maskMsaa = d.Frame.CreateTexture(d.ViewName("ComicOutline.LayerMask.Msaa").c_str(), mMs);
            }

            std::vector<std::pair<RenderGraph::RGBuffer, RenderGraph::RGBufferRead>> bufReads;
            bufReads.reserve(draws.size() * 4u);
            for (size_t i = 0; i < draws.size(); ++i)
            {
                const auto& item = draws[i];
                const std::string idx = std::to_string(i);
                bufReads.emplace_back(
                    d.Frame.ImportExternalBuffer((m_Id + ".Core" + idx).c_str(), item.CoreVertices),
                    RenderGraph::RGBufferRead::Vertex);
                bufReads.emplace_back(
                    d.Frame.ImportExternalBuffer((m_Id + ".Idx" + idx).c_str(), item.Indices),
                    RenderGraph::RGBufferRead::Index);
                if (item.Skinned)
                {
                    bufReads.emplace_back(
                        d.Frame.ImportExternalBuffer((m_Id + ".Jnt" + idx).c_str(), item.Joints),
                        RenderGraph::RGBufferRead::Vertex);
                    bufReads.emplace_back(
                        d.Frame.ImportExternalBuffer((m_Id + ".Wgt" + idx).c_str(), item.Weights),
                        RenderGraph::RGBufferRead::Vertex);
                }
            }

            const BufferHandle paletteBuf = d.Services.GetSkinPaletteAtlas().GetBuffer();
            const RenderGraph::RGBuffer paletteGraph =
                (d.Services.FrameRG().For.Frame == &d.Frame) ? d.Services.FrameRG().SkinPaletteAtlas
                                                             : RenderGraph::RGBuffer{};
            const GraphicsPipelineId staticPipeId = m_AnchorStaticPipeId;
            const GraphicsPipelineId skinnedPipeId = m_AnchorSkinnedPipeId;
            const DescriptorSetDesc skinnedSetDesc = m_AnchorSkinnedSet0Desc;

            const auto anchorPass = d.Frame.AddPass(
                d.PassName("ComicAnchor").c_str(), PassPhase::kDefault,
                [&](RenderGraph::RGPassBuilder& p)
                {
                    p.UsePipeline(staticPipeId);
                    p.UsePipeline(skinnedPipeId);
                    RenderGraph::RGAttachmentOps ops{};
                    ops.Load = RenderGraph::RGLoadOp::Clear;
                    ops.Store = RenderGraph::RGStoreOp::Store;
                    if (samples > 1u && anchorMsaa.IsValid() && maskMsaa.IsValid())
                    {
                        p.AttachColorResolve(0u, anchorMsaa, anchorResolved, ops);
                        p.AttachColor(1u, maskMsaa, ops);
                    }
                    else
                    {
                        p.AttachColor(0u, anchorResolved, ops);
                        p.AttachColor(1u, maskResolved, ops);
                    }
                    RenderGraph::RGAttachmentOps dOps{};
                    dOps.Load = RenderGraph::RGLoadOp::Load;
                    p.AttachDepth(prepassDepth, dOps, RenderGraph::RGDepthAccess::ReadOnly);
                    if (paletteGraph.IsValid())
                        p.Read(paletteGraph, RenderGraph::RGBufferRead::Storage);
                    for (const auto& br : bufReads)
                        p.Read(br.first, br.second);
                },
                [draws = std::move(draws), staticPipeId, skinnedPipeId, skinnedSetDesc,
                 paletteBuf, anchorW, anchorH](RenderGraph::RGContext& ctx)
                {
                    auto* dev = ctx.GetDevice();
                    auto* cl = ctx.Cmd;
                    if (!dev || !cl)
                        return;
                    cl->SetViewport(0.0f, 0.0f, static_cast<float>(anchorW), static_cast<float>(anchorH));
                    cl->SetScissor(0, 0, anchorW, anchorH);

                    const auto staticPipe = ctx.GetOrCreatePipelineVariant(staticPipeId);
                    const auto skinnedPipe = ctx.GetOrCreatePipelineVariant(skinnedPipeId);
                    DescriptorSetHandle skinnedSet{};
                    if (skinnedPipe.IsValid() && paletteBuf.IsValid())
                    {
                        skinnedSet = dev->CreateDescriptorSet(skinnedSetDesc);
                        if (skinnedSet.IsValid())
                            dev->UpdateStorageBufferBinding(skinnedSet, 12u, paletteBuf, 0u, 0u);
                    }

                    bool boundStatic = false;
                    bool boundSkinned = false;
                    for (const auto& item : draws)
                    {
                        if (item.Skinned)
                        {
                            if (!skinnedPipe.IsValid() || !skinnedSet.IsValid())
                                continue;
                            if (!boundSkinned)
                            {
                                cl->SetPipeline(skinnedPipe);
                                cl->BindDescriptorSet(0u, skinnedSet, skinnedPipe);
                                boundSkinned = true;
                                boundStatic = false;
                            }
                            cl->SetVertexBuffer(item.CoreVertices, 0u);
                            cl->SetVertexBuffer(item.Joints, 4u);
                            cl->SetVertexBuffer(item.Weights, 5u);
                        }
                        else
                        {
                            if (!staticPipe.IsValid())
                                continue;
                            if (!boundStatic)
                            {
                                cl->SetPipeline(staticPipe);
                                boundStatic = true;
                                boundSkinned = false;
                            }
                            cl->SetVertexBuffer(item.CoreVertices, 0u);
                        }

                        ComicAnchorPush push{};
                        std::memcpy(push.ViewProjectionModel, item.ViewProjectionModel.Data(),
                                    sizeof(push.ViewProjectionModel));
                        push.RenderLayerMask = item.RenderLayerMask;
                        push.SkinPaletteOffset = item.SkinPaletteOffset;
                        push.ObjectId = item.ObjectId;
                        cl->SetPushConstants(push);
                        cl->SetIndexBuffer(item.Indices, item.IndexTypeVal);
                        cl->DrawIndexed(item.IndexCount, 1u, item.FirstIndex, item.VertexOffset, 0u);
                    }
                });

            if (anchorPass.IsValid())
            {
                if (samples > 1u && maskMsaa.IsValid())
                {
                    const ComputePipelineId resolvePipeId = m_IdResolvePipeId;
                    const DescriptorSetDesc resolveSetDesc = m_IdResolveSet0Desc;
                    const SamplerHandle pointClampId = d.Services.Textures().GetSampler(SamplerPreset::PointClamp);
                    d.Frame.AddComputePass(
                        d.PassName("ComicAnchor.IdResolve").c_str(), PassPhase::kDefault,
                        [resolvePipeId, maskMsaa, maskResolved](RenderGraph::RGPassBuilder& p)
                        {
                            p.UsePipeline(resolvePipeId);
                            p.Read(maskMsaa, RenderGraph::RGTextureRead::Sampled);
                            p.Write(maskResolved, RenderGraph::RGTextureWrite::Storage);
                        },
                        [maskMsaa, maskResolved, resolvePipeId, resolveSetDesc, pointClampId, anchorW, anchorH](
                            RenderGraph::RGContext& ctx)
                        {
                            auto* dev = ctx.GetDevice();
                            auto* cl = ctx.Cmd;
                            if (!dev || !cl)
                                return;
                            const auto srcTex = ctx.GetTexture(maskMsaa);
                            const auto dstTex = ctx.GetTexture(maskResolved);
                            const auto pipe = ctx.GetOrCreatePipelineVariant(resolvePipeId);
                            if (!srcTex.IsValid() || !dstTex.IsValid() || !pipe.IsValid())
                                return;
                            auto ds = dev->CreateDescriptorSet(resolveSetDesc);
                            if (!ds.IsValid())
                                return;
                            dev->UpdateCombinedImageSamplerBinding(ds, 0u, srcTex, pointClampId);
                            dev->UpdateStorageImageBinding(ds, 1u, dstTex);
                            cl->SetPipeline(pipe);
                            cl->BindDescriptorSet(0u, ds, pipe);
                            const uint32_t dims[2] = {anchorW, anchorH};
                            cl->SetPushConstants(dims);
                            cl->Dispatch((anchorW + 7u) / 8u, (anchorH + 7u) / 8u, 1u);
                        });
                }
                anchorRead = anchorResolved;
                maskRead = maskResolved;
                hasAnchor = true;
            }
        }
    }

    const auto exposureHistory = ResolveViewExposureHistory(d);
    const BufferHandle exposureBuf =
        exposureHistory.IsValid() ? exposureHistory.Buffer : d.Services.GetDefaultPlaceholderBuffer();
    const uint64_t exposureOff = exposureHistory.IsValid() ? exposureHistory.Offset : 0u;
    const uint64_t exposureSize = exposureHistory.IsValid() ? exposureHistory.Size : 0u;

    const auto paramsAlloc = d.Frame.AllocUpload(sizeof(ComicOutlineParamsGPU), 256u);
    if (!paramsAlloc.Valid())
    {
        if (m_OutputKey != m_InputKey)
            d.PublishTexture(m_OutputKey, source);
        return;
    }
    auto& params = *static_cast<ComicOutlineParamsGPU*>(paramsAlloc.Ptr);
    FillComicOutlineParams(pp, m_HdrInput, hasAnchor, params);
    params.CompareSceneDepth = sceneDepthRead.Id != depthResolved.Id ? 1 : 0;

    RenderGraph::RGTexture outTex = source;
    if (m_OutputKey != m_InputKey)
    {
        TextureDesc outDesc{};
        outDesc.width = vpW;
        outDesc.height = vpH;
        outDesc.format = srcDesc.Format;
        outDesc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::ShaderResource);
        outDesc.sampleCount = 1u;
        outDesc.debugName = m_OutputKey.c_str();
        outTex = d.Frame.CreateTexture(d.ViewName(m_OutputKey).c_str(), outDesc);
        d.PublishTexture(m_OutputKey, outTex);
    }

    TextureDesc edgesDesc{};
    edgesDesc.width = vpW;
    edgesDesc.height = vpH;
    edgesDesc.format = static_cast<uint32_t>(TextureFormat::RGBA8_UNORM);
    edgesDesc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::ShaderResource);
    edgesDesc.sampleCount = 1u;
    edgesDesc.debugName = "ComicOutline.Edges";
    const RenderGraph::RGTexture edgesTex =
        d.Frame.CreateTexture(d.ViewName("ComicOutline.Edges").c_str(), edgesDesc);

    const SamplerHandle linearClamp = d.Services.Textures().GetSampler(SamplerPreset::LinearClamp);
    const SamplerHandle pointClamp = d.Services.Textures().GetSampler(SamplerPreset::PointClamp);
    const GraphicsPipelineId edgesPipeId = m_EdgesPipeId;
    const DescriptorSetDesc edgesSetDesc = m_EdgesSet0Desc;
    const GraphicsPipelineId outlinePipeId = m_OutlinePipeId;
    const DescriptorSetDesc outlineSetDesc = m_OutlineSet0Desc;

    d.Frame.AddPass(
        d.PassName("ComicOutline.Edges").c_str(), PassPhase::kPostProcess,
        [&](RenderGraph::RGPassBuilder& p)
        {
            p.UsePipeline(edgesPipeId);
            p.Read(source, RenderGraph::RGTextureRead::Sampled);
            p.Read(depthResolved, RenderGraph::RGTextureRead::Sampled);
            if (sceneDepthRead.Id != depthResolved.Id)
                p.Read(sceneDepthRead, RenderGraph::RGTextureRead::Sampled);
            p.Read(normalRead, RenderGraph::RGTextureRead::Sampled);
            p.Read(maskRead, RenderGraph::RGTextureRead::Sampled);
            if (exposureHistory.Graph.IsValid())
                p.Read(exposureHistory.Graph, RenderGraph::RGBufferRead::Storage);
            RenderGraph::RGAttachmentOps ops{};
            ops.Load = RenderGraph::RGLoadOp::DontCare;
            ops.Store = RenderGraph::RGStoreOp::Store;
            p.AttachColor(0u, edgesTex, ops);
        },
        [source, depthResolved, sceneDepthRead, normalRead, maskRead, viewParams,
         paramsBuf = paramsAlloc.Buffer, paramsOff = paramsAlloc.Offset,
         exposureBuf, exposureOff, exposureSize,
         linearClamp, pointClamp, vpW, vpH, edgesPipeId, edgesSetDesc](RenderGraph::RGContext& ctx)
        {
            auto* dev = ctx.GetDevice();
            auto* cl = ctx.Cmd;
            if (!dev || !cl)
                return;
            const auto pipe = ctx.GetOrCreatePipelineVariant(edgesPipeId);
            if (!pipe.IsValid())
                return;
            const auto sColor = ctx.GetTexture(source);
            const auto sDepth = ctx.GetTexture(depthResolved);
            const auto sSceneDepth = ctx.GetTexture(sceneDepthRead);
            const auto sNorm = ctx.GetTexture(normalRead);
            const auto sMask = ctx.GetTexture(maskRead);
            if (!sColor.IsValid() || !sDepth.IsValid() || !sSceneDepth.IsValid() || !sNorm.IsValid() ||
                !sMask.IsValid() || !exposureBuf.IsValid())
            {
                return;
            }
            auto ds = dev->CreateDescriptorSet(edgesSetDesc);
            if (!ds.IsValid())
                return;
            dev->UpdateCombinedImageSamplerBinding(ds, 0u, sColor, linearClamp);
            dev->UpdateCombinedImageSamplerBinding(ds, 1u, sDepth, pointClamp);
            dev->UpdateCombinedImageSamplerBinding(ds, 2u, sNorm, pointClamp);
            dev->UpdateCombinedImageSamplerBinding(ds, 3u, sMask, pointClamp);
            dev->UpdateBufferBinding(ds, 4u, viewParams.Buffer, viewParams.Offset, viewParams.Size);
            dev->UpdateBufferBinding(ds, 5u, paramsBuf, paramsOff, sizeof(ComicOutlineParamsGPU));
            dev->UpdateStorageBufferBinding(ds, 6u, exposureBuf, exposureOff, exposureSize);
            dev->UpdateCombinedImageSamplerBinding(ds, 7u, sSceneDepth, pointClamp);
            cl->SetPipeline(pipe);
            cl->SetViewport(0.0f, 0.0f, static_cast<float>(vpW), static_cast<float>(vpH));
            cl->SetScissor(0, 0, vpW, vpH);
            cl->BindDescriptorSet(0u, ds, pipe);
            cl->Draw(3u, 1u, 0u, 0u);
        });

    d.Frame.AddPass(
        d.PassName("ComicOutline").c_str(), PassPhase::kPostProcess,
        [&](RenderGraph::RGPassBuilder& p)
        {
            p.UsePipeline(outlinePipeId);
            p.Read(source, RenderGraph::RGTextureRead::Sampled);
            p.Read(depthResolved, RenderGraph::RGTextureRead::Sampled);
            if (sceneDepthRead.Id != depthResolved.Id)
                p.Read(sceneDepthRead, RenderGraph::RGTextureRead::Sampled);
            p.Read(normalRead, RenderGraph::RGTextureRead::Sampled);
            p.Read(anchorRead, RenderGraph::RGTextureRead::Sampled);
            p.Read(maskRead, RenderGraph::RGTextureRead::Sampled);
            p.Read(edgesTex, RenderGraph::RGTextureRead::Sampled);
            if (exposureHistory.Graph.IsValid())
                p.Read(exposureHistory.Graph, RenderGraph::RGBufferRead::Storage);
            RenderGraph::RGAttachmentOps ops{};
            ops.Load = RenderGraph::RGLoadOp::DontCare;
            ops.Store = RenderGraph::RGStoreOp::Store;
            p.AttachColor(0u, outTex, ops);
        },
        [source, depthResolved, sceneDepthRead, normalRead, anchorRead, maskRead, edgesTex, viewParams,
         paramsBuf = paramsAlloc.Buffer, paramsOff = paramsAlloc.Offset,
         exposureBuf, exposureOff, exposureSize,
         linearClamp, pointClamp, vpW, vpH, outlinePipeId, outlineSetDesc](RenderGraph::RGContext& ctx)
        {
            auto* dev = ctx.GetDevice();
            auto* cl = ctx.Cmd;
            if (!dev || !cl)
                return;
            const auto pipe = ctx.GetOrCreatePipelineVariant(outlinePipeId);
            if (!pipe.IsValid())
                return;
            const auto sColor = ctx.GetTexture(source);
            const auto sDepth = ctx.GetTexture(depthResolved);
            const auto sSceneDepth = ctx.GetTexture(sceneDepthRead);
            const auto sNorm = ctx.GetTexture(normalRead);
            const auto sAnchor = ctx.GetTexture(anchorRead);
            const auto sMask = ctx.GetTexture(maskRead);
            const auto sEdges = ctx.GetTexture(edgesTex);
            if (!sColor.IsValid() || !sDepth.IsValid() || !sSceneDepth.IsValid() || !sNorm.IsValid() ||
                !sAnchor.IsValid() || !sMask.IsValid() || !sEdges.IsValid() || !exposureBuf.IsValid())
            {
                return;
            }
            auto ds = dev->CreateDescriptorSet(outlineSetDesc);
            if (!ds.IsValid())
                return;
            dev->UpdateCombinedImageSamplerBinding(ds, 0u, sColor, linearClamp);
            dev->UpdateCombinedImageSamplerBinding(ds, 1u, sDepth, pointClamp);
            dev->UpdateCombinedImageSamplerBinding(ds, 2u, sNorm, pointClamp);
            dev->UpdateCombinedImageSamplerBinding(ds, 3u, sAnchor, pointClamp);
            dev->UpdateCombinedImageSamplerBinding(ds, 4u, sMask, pointClamp);
            dev->UpdateBufferBinding(ds, 5u, viewParams.Buffer, viewParams.Offset, viewParams.Size);
            dev->UpdateBufferBinding(ds, 6u, paramsBuf, paramsOff, sizeof(ComicOutlineParamsGPU));
            dev->UpdateStorageBufferBinding(ds, 7u, exposureBuf, exposureOff, exposureSize);
            dev->UpdateCombinedImageSamplerBinding(ds, 8u, sSceneDepth, pointClamp);
            dev->UpdateCombinedImageSamplerBinding(ds, 9u, sEdges, pointClamp);
            cl->SetPipeline(pipe);
            cl->SetViewport(0.0f, 0.0f, static_cast<float>(vpW), static_cast<float>(vpH));
            cl->SetScissor(0, 0, vpW, vpH);
            cl->BindDescriptorSet(0u, ds, pipe);
            cl->Draw(3u, 1u, 0u, 0u);
        });
}

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
