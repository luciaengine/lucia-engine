// Slice 7e — the Scene View editor overlays as fresh per-frame RenderGraph
// declarations: gizmos (grid/tools/icons) into a transient GizmoColor, the
// selection outline (the OutlineEffect's mask and composite passes,
// Rendering::Passes::OutlineRenderer), and the gizmo composite, all attaching the
// pipeline's ACTUAL FinalColor (GetPipelineOutputRG's out.Out — never the
// caller-imported Color/Resolve, which under FinalCopy elision is a texture
// the UI never samples) with Load. Declaration order is execution order:
// overlay → mask → outline → composite, so the transform gizmo draws on top
// of outlined selections.
//
// Everything the old retained passes did at EXECUTE time against live members
// (gizmo vertex generation, the per-entity selection walk, settings reads)
// happens here at DECLARATION time and is snapshotted: RenderGraph exec lambdas are
// placement-new'd into the frame arena and run after this function returns —
// they capture by value only (the sole pointer capture, &m_GridRenderer, is
// safe because the controller strictly outlives this frame's Execute()).

#include "SceneView/SceneViewController.h"

#include "Assets/AssetManager.h"
#include "Assets/AssetRegistry.h"
#include "Components/Rendering/LocalBounds.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Transform.h"
#include "Core/Application.h"
#include "Core/ApplicationPaths.h"
#include "Core/Engine.h"
#include "ECS/Components.h"
#include "Engine/GameUI/GameUIHost.h"
#include "UI/UITextureSpace.h"
#include "Editor/Registries/EditorPluginRegistry.h"
#include "SceneView/SelectionOutlineContributors.h"
#include "Editor/Settings/SceneViewSettings.h"
#include "Engine/Rendering/Camera.h"
#include "Engine/Rendering/OutlineMaskDrawBuilder.h"
#include "Engine/Rendering/RenderServices.h"
#include "Logger/Logger.h"
#include "Markups/MarkupEditorBridge.h"
#include "Markups/MarkupRenderFeature.h"
#include "Mathematics/Matrix4x4.h"
#include "Mathematics/Vector3.h"
#include "Rendering/Camera/CameraTypes.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Pipeline/PipelineDescTranslator.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/Core/ReverseZ.h"
#include "SceneView/SceneViewGizmos.h"
#include "SceneView/SceneViewOverlayShared.h"
#include "SceneView/SceneViewTools.h"
#include "Types/Color.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>


namespace GameEngine
{

using namespace Rendering;

namespace
{

constexpr int32_t kOverlayPhase = static_cast<int32_t>(PassPhase::kOverlay);

// Gizmo vertices ride the upload ring as 16-byte (xyz + pad) entries: the
// ring's 256-byte alloc alignment is stride-divisible, so the alloc offset
// folds into firstVertex (CommandList::SetVertexBuffer has no offset param).
constexpr uint32_t kGizmoVertexStride = 16;

// The GPU boundary: editor_lines' push constants, whose layout pins the raw arrays.
struct GizmoPC
{
    float M[16];
    float color[4];
};
static_assert(sizeof(GizmoPC) == 80, "GizmoPC layout must match editor_lines shaders");

// One packed gizmo group: an absolute firstVertex into the ring buffer plus
// the per-group color. Only triangles carry layer/sort keys; depthMode
// applies to both and selects which depth pass owns the draw.
struct GizmoGroupDraw
{
    uint32_t firstVertex = 0;
    uint32_t vertexCount = 0;
    Color color{0.0f, 0.0f, 0.0f, 0.0f};
    int32_t layer = 0;
    float depthKey = 0.0f;
    bool isTransparent = false;
    Editor::SceneTools::GizmoDepthMode depthMode = Editor::SceneTools::GizmoDepthMode::SceneDepth;
};

// Pack xyz-triplet group vertices into a 16-byte-stride ring alloc. Returns
// false when there is nothing to pack (outDraws empty / no alloc made).
template <class GroupVec>
bool PackGizmoGroups(RenderGraph::RGFrame& frame, const GroupVec& groups, uint32_t minVerts,
                     BufferHandle& outBuf, std::vector<GizmoGroupDraw>& outDraws)
{
    uint64_t totalVerts = 0;
    for (const auto& group : groups)
    {
        const uint32_t vc = static_cast<uint32_t>(group.vertices.size() / 3);
        if (vc >= minVerts)
            totalVerts += vc;
    }
    if (totalVerts == 0)
        return false;

    const RenderGraph::RGUploadRing::Alloc alloc =
        frame.AllocUpload(totalVerts * kGizmoVertexStride, 256);
    if (!alloc.Valid())
        return false;
    // 256-aligned offsets are 16-divisible by construction; the fold below
    // depends on it.
    assert(alloc.Offset % kGizmoVertexStride == 0);
    const uint32_t baseVertex = static_cast<uint32_t>(alloc.Offset / kGizmoVertexStride);

    float* dst = static_cast<float*>(alloc.Ptr);
    uint32_t cursor = 0;
    outDraws.reserve(groups.size());
    for (const auto& group : groups)
    {
        const uint32_t vc = static_cast<uint32_t>(group.vertices.size() / 3);
        if (vc < minVerts)
            continue;

        GizmoGroupDraw draw{};
        draw.firstVertex = baseVertex + cursor;
        draw.vertexCount = vc;
        draw.color = group.color;
        draw.depthMode = group.depthMode;
        outDraws.push_back(draw);

        const float* src = group.vertices.data();
        float* row = dst + static_cast<size_t>(cursor) * 4u;
        for (uint32_t v = 0; v < vc; ++v)
        {
            row[0] = src[0];
            row[1] = src[1];
            row[2] = src[2];
            row[3] = 0.0f;
            row += 4;
            src += 3;
        }
        cursor += vc;
    }

    outBuf = alloc.Buffer;
    return !outDraws.empty();
}

DescriptorSetLayoutDesc GizmoCameraSet0Layout()
{
    DescriptorSetLayoutDesc set0{};
    set0.debugName = "SV_Gizmos_Set0";
    DescriptorBinding b{};
    b.binding = 5;
    b.type = DescriptorType::UniformBuffer;
    b.count = 1;
    b.shaderStages = kShaderStageVertex;
    set0.bindings.push_back(b);
    return set0;
}

DescriptorSetLayoutDesc FullscreenSamplerSet0Layout(const char* debugName)
{
    DescriptorSetLayoutDesc set0{};
    set0.debugName = debugName;
    DescriptorBinding db{};
    db.binding = 0;
    db.type = DescriptorType::CombinedImageSampler;
    db.count = 1;
    db.shaderStages = kShaderStageFragment;
    set0.bindings.push_back(db);
    return set0;
}

PipelineDesc BuildGizmoLinesPipelineDesc(const std::vector<uint8_t>& vs,
                                         const std::vector<uint8_t>& fs,
                                         const DescriptorSetLayoutDesc& set0,
                                         CompareOp depthCompare,
                                         const char* debugName)
{
    PipelineDesc pd{};
    pd.type = PipelineType::Graphics;
    pd.vertexShader = vs;
    pd.pixelShader = fs;
    pd.debugName = debugName;
    pd.topology = PrimitiveTopology::LineList;
    pd.AddDynamicState(DynamicState::Viewport);
    pd.AddDynamicState(DynamicState::Scissor);
    pd.colorAttachmentFormats.push_back(0u); // auto from the pass's format key
    pd.depthAttachmentFormat = 0;
    pd.rasterizationSamples = 0;
    // Two-pass depth split against scene depth for depth perception (reverse-Z:
    // near→1.0, so GreaterOrEqual passes where the gizmo is in FRONT of scene
    // geometry, Less where it is behind — same polarity as the grid pipeline).
    // The occluded pass redraws at reduced alpha; neither pass writes depth
    // (the overlay pass binds world depth read-only).
    // Triangle gizmos include camera-facing quads with runtime-generated
    // winding, so both the line and triangle variants must disable culling.
    pd.SetCullingMode(CullModeFlagBits::None);
    pd.EnableDepthTest(true, depthCompare);
    // EnableDepthTest also turns depth WRITES on; the overlay must not write.
    pd.depthStencilState.depthWriteEnable = false;
    // Alpha-over into the transparent gizmo target, kept premultiplied for the composite
    // (One, OneMinusSrcAlpha): color by SrcAlpha, coverage by One. EnableBlending copies the
    // color factors onto alpha; SrcAlpha on coverage would store a² and the composite would read
    // a translucent gizmo as added light.
    pd.EnableBlending(true);
    pd.colorBlendState.attachments[0].srcAlphaBlendFactor = BlendFactor::One;
    VertexInputBinding vb0{};
    vb0.binding = 0;
    vb0.stride = kGizmoVertexStride; // xyz + pad (ring-offset fold, see above)
    vb0.inputRate = 0;
    pd.vertexBindings.push_back(vb0);
    VertexInputAttribute a0{};
    a0.location = 0;
    a0.binding = 0;
    a0.format = Format::R32G32B32_FLOAT;
    a0.offset = 0;
    pd.vertexAttributes.push_back(a0);
    pd.descriptorSetLayouts.push_back(set0);
    PipelineDesc::PushConstantRangeDesc pr{};
    pr.offset = 0;
    pr.size = static_cast<uint32_t>(sizeof(GizmoPC));
    pr.stagesMask = kShaderStageVertex;
    pd.pushConstantRanges = {pr};
    return pd;
}

PipelineDesc BuildFullscreenBlendPipelineDesc(const std::vector<uint8_t>& vs,
                                              const std::vector<uint8_t>& fs,
                                              const DescriptorSetLayoutDesc& set0,
                                              const char* debugName,
                                              BlendFactor srcBlend)
{
    PipelineDesc pd{};
    pd.type = PipelineType::Graphics;
    pd.vertexShader = vs;
    pd.pixelShader = fs;
    pd.debugName = debugName;
    pd.topology = PrimitiveTopology::TriangleList;
    pd.AddDynamicState(DynamicState::Viewport);
    pd.AddDynamicState(DynamicState::Scissor);
    pd.colorAttachmentFormats.push_back(0u);
    pd.depthAttachmentFormat = 0;
    pd.rasterizationSamples = 0;
    pd.SetCullingMode(CullModeFlagBits::None);
    pd.EnableDepthTest(false, CompareOp::Always);
    pd.EnableBlending(true, srcBlend, BlendFactor::OneMinusSrcAlpha);
    pd.descriptorSetLayouts.push_back(set0);
    return pd;
}

// The editor's selection outline: the settings' color and thickness, drawn through every surface.
Rendering::Passes::OutlineStyle SelectionOutlineStyle()
{
    const auto& settings = Editor::SceneViewSettings::Get();
    const uint32_t argb = settings.GetSelectionOutlineColor();
    Rendering::Passes::OutlineStyle style{};
    style.Color = {static_cast<float>((argb >> 16) & 0xFFu) / 255.0f, static_cast<float>((argb >> 8) & 0xFFu) / 255.0f,
                   static_cast<float>(argb & 0xFFu) / 255.0f, static_cast<float>((argb >> 24) & 0xFFu) / 255.0f};
    style.Thickness = settings.GetSelectionOutlineThickness();
    return style;
}

Rendering::Passes::OutlineMaskSurface SurfaceOf(const Editor::SelectionMaskPart& part)
{
    Rendering::Passes::OutlineMaskSurface surface{};
    surface.AlphaTexture = part.AlphaTexture;
    surface.AlphaCutoff = part.AlphaCutoff;
    surface.UvScale = {part.UvScale[0], part.UvScale[1]};
    surface.UvOffset = {part.UvOffset[0], part.UvOffset[1]};
    surface.WindStrength = {part.WindStrength[0], part.WindStrength[1], part.WindStrength[2], part.WindStrength[3]};
    surface.WindParams = {part.WindParams[0], part.WindParams[1], part.WindParams[2], part.WindParams[3]};
    surface.WindSeed = part.WindSeed;
    return surface;
}

// Adds the mask draws of one selection contributor: its MeshRenderer and the parts that editor plugins give for it.
// True when a plugin gave a part: their content is not in the cache key.
bool AppendSelectionMaskDraws(ECS::World& world, Engine::Renderer::OutlineMaskDrawBuilder& builder,
                              ECS::EntityHandle entity, std::vector<Editor::SelectionMaskPart>& pluginParts)
{
    if (!world.IsValid(entity))
        return false;
    const auto* transform = world.GetComponent<Components::WorldTransform>(entity);
    if (!transform)
        return false;
    builder.AppendMeshRenderer(entity, *transform);

    // Plugin-owned runtime meshes: enabled editor plugins give mask parts as pure data (mesh handle id, alpha
    // texture, wind), resolved plugin-side against Engine.dll.
    pluginParts.clear();
    Editor::EditorPluginRegistry::Get().CollectSelectionMaskParts(world, entity, pluginParts);
    for (const Editor::SelectionMaskPart& part : pluginParts)
        builder.AppendMesh(entity, *transform, part.MeshGpuHandleId, part.AllowSkinning, SurfaceOf(part), part.PlantInstance);
    return !pluginParts.empty();
}

} // namespace

void SceneViewController::DeclareOverlaysRG(RenderGraph::RGFrame& frame, RenderGraph::RGTexture finalColor,
                                             RenderGraph::RGTexture depth,
                                             Engine::Renderer::RenderServices* rs)
{
    if (!rs || !finalColor.IsValid() || !depth.IsValid() || !m_HasFrameCameraData)
        return;
    IDevice* device = frame.Device();
    if (!device)
        return;

    const RenderGraph::RGResourceDesc outDesc = frame.Graph().ResourceDesc(finalColor.Id);
    const RenderGraph::RGResourceDesc depthDesc = frame.Graph().ResourceDesc(depth.Id);
    const uint32_t w = outDesc.Width > 0 ? outDesc.Width : 1u;
    const uint32_t h = outDesc.Height > 0 ? outDesc.Height : 1u;
    const uint32_t samples = depthDesc.SampleCount > 0 ? depthDesc.SampleCount : 1u;
    if (depthDesc.Width != outDesc.Width || depthDesc.Height != outDesc.Height)
    {
        static bool sWarnedDims = false;
        if (!sWarnedDims)
        {
            sWarnedDims = true;
            Logger::Log::Warning(
                "SceneView overlays (RenderGraph): depth {}x{} != output {}x{} — overlays skipped",
                depthDesc.Width, depthDesc.Height, outDesc.Width, outDesc.Height);
        }
        return;
    }

    const CameraData cam = m_FrameCameraData; // by-value snapshot for exec

    // The mark-up glow draws the volumes' bodies (desktop); where it declares nothing, or does not
    // exist (the compat profile), the mark-up gizmo's fill stands in. Its composite precedes the
    // selection outline and the gizmo composite, so outlines and tools draw over it.
    bool markupGlowDrawn = false;
    const Editor::MarkupRenderFeature* markupCollected = nullptr;
    if (m_ShowGizmos && m_ShowMarkupGizmos)
    {
        Editor::MarkupRenderFeature* markupGlow = Editor::MarkupRenderFeature::Ensure(*rs);
        const Editor::MarkupEditorBridge* markupBridge = Editor::MarkupEditorBridge::TryGet();
        ECS::World* markupWorld = &GetWorld();
        const Application* application = Application::Get();
        if (markupGlow && markupBridge)
        {
            markupGlowDrawn = markupGlow->DeclareView(frame, finalColor, depth,
                                                      rs->Textures().GetSampler(SamplerPreset::LinearClamp), cam,
                                                      *markupWorld, *markupBridge,
                                                      application ? application->GetFrameCount() : 0);
            markupCollected = markupGlow;
        }
    }
    m_MarkupGizmo.SetDrawsFills(!markupGlowDrawn);
    // The gizmo outlines the mark-ups the glow collected for this pane, not a second collection.
    m_MarkupGizmo.UseCollectedItems(markupCollected ? &markupCollected->CollectedItems() : nullptr,
                                    markupCollected ? markupCollected->CollectedBodies() : 0);
    // The mark-up gizmo builds a region's display only while it is in this view.
    const Editor::MarkupViewFrustum markupFrustum = Editor::MarkupViewFrustumOf(cam);
    m_MarkupGizmo.SetViewFrustum(&markupFrustum);

    const auto& svSettings = Editor::SceneViewSettings::Get();
    const Editor::SelectionHighlightStyle highlightStyle = svSettings.GetSelectionHighlightStyle();
    const bool hoverUsesWireBox =
        m_HoveredEntity.IsValid() && highlightStyle != Editor::SelectionHighlightStyle::Outline;

    // ── Gizmo vertex gathering (moved verbatim from the old exec — runs at
    // declaration now; the thread_local group store is produced and consumed
    // on this same thread within this call). ──
    m_ToolContext.SetCamera(m_CameraId);
    m_ToolContext.SetView(m_ViewId);
    Editor::SceneTools::ResetGizmoLineGroups(m_ViewId);
    Editor::SceneTools::ResetGizmoTriangleGroups(m_ViewId);

    Editor::SceneTools::GizmoCollector collector;
    collector.AddGizmo(&m_MeasureSceneGizmo);
    if (m_ShowGizmos)
    {
        collector.AddGizmo(&m_HoverGizmo);
        collector.AddGizmo(&m_SelectionGizmo);
        collector.AddGizmo(&m_NavDebugGizmo);
        collector.AddGizmo(&m_ScriptDebugDrawGizmo);
        collector.AddGizmo(&m_ComponentGizmos);
        collector.AddGizmo(&m_ReflectionProbeGizmo);
        collector.AddGizmo(&m_DDGIVolumeGizmo);
        collector.AddGizmo(&m_TerrainModifierGizmo);
        if (m_ShowLightGizmos)
            collector.AddGizmo(&m_LightGizmo);
        if (m_ShowMarkupGizmos)
            collector.AddGizmo(&m_MarkupGizmo);
        if (m_ShowCameraFrameGuide)
        {
            bool hasActiveCamera = false;
            Engine::Renderer::Camera activeCamera{};
            {
                ECS::World* frameWorld = &GetWorld();
                if (auto found = Engine::Renderer::FindActiveCamera(*frameWorld))
                {
                    activeCamera = *found;
                    hasActiveCamera = true;
                }
            }
            m_CameraFrameGizmo.SetCamera(hasActiveCamera, activeCamera.params, activeCamera.WorldTransform(),
                                         activeCamera.Eye());
            collector.AddGizmo(&m_CameraFrameGizmo);
        }
        collector.AddGizmo(&m_SplineSceneGizmo);
        if (m_ShowTransformGizmos)
        {
            SyncMeasureEndpointTransformTarget();
            m_ToolContext.GatherGizmos(collector);
        }
    }
    else if (hoverUsesWireBox)
    {
        collector.AddGizmo(&m_HoverGizmo);
    }

    {
        const float yawR = m_CamYawDeg * 3.1415926535f / 180.0f;
        const float pitR = m_CamPitchDeg * 3.1415926535f / 180.0f;
        using Mathematics::Vector3;
        const Vector3 forward =
            Vector3(std::cos(pitR) * std::cos(yawR), std::sin(pitR), std::cos(pitR) * std::sin(yawR)).NormalizeOrZero();
        Vector3 right = Vector3::Cross(Vector3(0.0f, 1.0f, 0.0f), forward);
        if (right.LengthSquared() <= 1.0e-6f)
            right = Vector3(1.0f, 0.0f, 0.0f);
        right = right.NormalizeOrZero();
        const Vector3 cameraUp = Vector3::Cross(forward, right).NormalizeOrZero();

        Editor::SceneTools::GizmoRenderContext gizmoCtx(m_ViewId, m_CameraId, cam, &m_CamPos, &cameraUp, &GetWorld());
        gizmoCtx.SetEditor2DMode(m_Is2DMode);
        if (m_Is2DMode || m_Orthographic)
        {
            gizmoCtx.SetOrthoHeight(m_CamDistance);
            if (m_TransformTool)
                m_TransformTool->SetOrthoHeight(m_CamDistance);
        }
        else if (m_TransformTool)
        {
            m_TransformTool->SetOrthoHeight(0.0f);
        }
        for (auto* gizmo : collector.GetGizmos())
        {
            if (gizmo)
                gizmo->Render(gizmoCtx);
        }
    }

    // ── Pack lines/triangles into ring allocs (exact size — the old arm's
    // capacity/grow/clamp machinery has no reason to exist here). ──
    BufferHandle lineBuf{};
    std::vector<GizmoGroupDraw> lineDraws;
    if (const auto* groups = Editor::SceneTools::GetGizmoLineGroups(m_ViewId))
        PackGizmoGroups(frame, *groups, 2u, lineBuf, lineDraws);

    BufferHandle triBuf{};
    std::vector<GizmoGroupDraw> triDraws;
    if (const auto* triGroups = Editor::SceneTools::GetGizmoTriangleGroups(m_ViewId))
    {
        if (PackGizmoGroups(frame, *triGroups, 3u, triBuf, triDraws))
        {
            // Per-group layer/transparency + view-space depth for the
            // transparent back-to-front sort (same metric as the old arm:
            // average view-space Z, larger = further in LH view space). The
            // vertices are relative to the render origin, so they go through viewRel.
            size_t di = 0;
            for (const auto& group : *triGroups)
            {
                const uint32_t vc = static_cast<uint32_t>(group.vertices.size() / 3);
                if (vc < 3u)
                    continue;
                GizmoGroupDraw& draw = triDraws[di++];
                draw.layer = group.layer;
                draw.isTransparent = (draw.color.a < 0.999f);
                if (draw.isTransparent)
                {
                    const Mathematics::Matrix4x4& view = cam.viewRel;
                    double accumZ = 0.0;
                    for (uint32_t v = 0; v < vc; ++v)
                    {
                        const float x = group.vertices[static_cast<size_t>(v) * 3u + 0u];
                        const float y = group.vertices[static_cast<size_t>(v) * 3u + 1u];
                        const float z = group.vertices[static_cast<size_t>(v) * 3u + 2u];
                        accumZ += static_cast<double>(view[0][2] * x + view[1][2] * y +
                                                      view[2][2] * z + view[3][2]);
                    }
                    draw.depthKey = static_cast<float>(accumZ / static_cast<double>(vc));
                }
            }
            std::sort(triDraws.begin(), triDraws.end(),
                      [](const GizmoGroupDraw& a, const GizmoGroupDraw& b)
                      {
                          if (a.layer != b.layer)
                              return a.layer < b.layer;
                          if (a.isTransparent != b.isTransparent)
                              return !a.isTransparent && b.isTransparent;
                          if (!a.isTransparent && !b.isTransparent)
                              return false;
                          return a.depthKey > b.depthKey;
                      });
        }
    }

    // ── Pass 1: gizmo overlay into the transient GizmoColor. Skipped
    // entirely when there is nothing to draw (no grid, no groups) — dead
    // work simply isn't declared. ──
    const bool anyGizmoContent = m_ShowGrid || !lineDraws.empty() || !triDraws.empty();
    RenderGraph::RGTexture gizmoColor{};
    if (anyGizmoContent)
    {
        std::vector<uint8_t> vs;
        std::vector<uint8_t> fs;
        GraphicsPipelineId idLinesVisible{};
        GraphicsPipelineId idLinesOccluded{};
        GraphicsPipelineId idTrisVisible{};
        GraphicsPipelineId idTrisOccluded{};
        GraphicsPipelineId idLinesAlways{};
        GraphicsPipelineId idTrisAlways{};
        if (LoadEditorLinesShaderBytes(device->PreferredShaderSource(), vs, fs))
        {
            const DescriptorSetLayoutDesc set0 = GizmoCameraSet0Layout();
            const auto internPair = [&](CompareOp depthCompare, const char* lineName,
                                        const char* triName, GraphicsPipelineId& outLines,
                                        GraphicsPipelineId& outTris)
            {
                PipelineDesc pdLines =
                    BuildGizmoLinesPipelineDesc(vs, fs, set0, depthCompare, lineName);
                outLines = PipelineDescTranslator::InternGraphics(*device, pdLines);
                PipelineDesc pdTris = pdLines;
                pdTris.debugName = triName;
                pdTris.topology = PrimitiveTopology::TriangleList;
                outTris = PipelineDescTranslator::InternGraphics(*device, pdTris);
            };
            internPair(ReverseZ::kNearerOrEqual, "SV_Gizmos_Lines", "SV_Gizmos_Triangles",
                       idLinesVisible, idTrisVisible);
            internPair(ReverseZ::kFarther, "SV_Gizmos_Lines_Occluded", "SV_Gizmos_Triangles_Occluded",
                       idLinesOccluded, idTrisOccluded);
            // Opt-in third pair for GizmoDepthMode::AlwaysOnTop and Handle: no depth test,
            // so the group draws once at full strength wherever it lands.
            internPair(CompareOp::Always, "SV_Gizmos_Lines_Always",
                       "SV_Gizmos_Triangles_Always", idLinesAlways, idTrisAlways);
        }

        const bool gizmoPipelinesValid = idLinesVisible.IsValid() && idLinesOccluded.IsValid() &&
                                         idTrisVisible.IsValid() && idTrisOccluded.IsValid() &&
                                         idLinesAlways.IsValid() && idTrisAlways.IsValid();
        auto camAlloc = frame.AllocUpload<CameraData>();
        if ((gizmoPipelinesValid && camAlloc.Valid()) || m_ShowGrid)
        {
            if (camAlloc.Valid())
                *camAlloc.Ptr = cam;

            TextureDesc td{};
            td.width = w;
            td.height = h;
            td.format = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
            td.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::ShaderResource);
            td.sampleCount = 1;
            td.debugName = "SV.GizmoColor";
            gizmoColor = frame.CreateTexture("SV.GizmoColor", td);

            RenderGraph::RGTexture gizmoColorMsaa{};
            if (samples > 1)
            {
                TextureDesc tm = td;
                tm.usage = static_cast<uint32_t>(TextureUsage::RenderTarget);
                tm.sampleCount = samples;
                tm.debugName = "SV.GizmoColorMSAA";
                gizmoColorMsaa = frame.CreateTexture("SV.GizmoColorMSAA", tm);
            }

            struct GridSnapshot
            {
                bool Show = false;
                Mathematics::WorldPosition Eye;
                bool Is2D = false;
                float CamDistance = 0.0f;
                float Opacity = 1.0f;
                uint32_t Color = 0;
                Mathematics::Vector4 Cells;
            } grid;
            grid.Show = m_ShowGrid;
            grid.Eye = m_CamPos;
            grid.Is2D = m_Is2DMode;
            grid.CamDistance = m_CamDistance;
            if (m_Grid2DCells.Valid)
            {
                grid.Cells = Mathematics::Vector4(m_Grid2DCells.OriginX, m_Grid2DCells.OriginY, m_Grid2DCells.Width,
                                                  m_Grid2DCells.Height);
            }
            grid.Opacity = m_Is2DMode ? svSettings.GetGridOpacity2D() : svSettings.GetGridOpacity3D();
            grid.Color = m_Is2DMode ? svSettings.GetGridColor2D() : svSettings.GetGridColor3D();

            PipelineHandle* gridPipeline = frame.AllocatePassData<PipelineHandle>();
            frame.AddPass(
                "SV.Gizmos_Overlay", kOverlayPhase,
                [&](RenderGraph::RGPassBuilder& p)
                {
                    p.Prepare([gridRenderer = &m_GridRenderer, grid, gridPipeline](RenderGraph::RGPrepareContext& context)
                              {
                                  if (grid.Show)
                                      *gridPipeline = gridRenderer->PrepareRG(context, grid.Is2D);
                                  return true;
                              });
                    p.UsePipeline(idLinesVisible);
                    p.UsePipeline(idLinesOccluded);
                    p.UsePipeline(idTrisVisible);
                    p.UsePipeline(idTrisOccluded);
                    p.UsePipeline(idLinesAlways);
                    p.UsePipeline(idTrisAlways);
                    RenderGraph::RGAttachmentOps colorOps{};
                    colorOps.Load = RenderGraph::RGLoadOp::Clear;
                    colorOps.Store = RenderGraph::RGStoreOp::Store;
                    if (samples > 1)
                        p.AttachColorResolve(0, gizmoColorMsaa, gizmoColor, colorOps);
                    else
                        p.AttachColor(0, gizmoColor, colorOps);

                    // World depth is read-only here: the grid and the
                    // depth-split gizmo passes test against scene geometry,
                    // the always-on-top pass ignores it, and none of them write.
                    RenderGraph::RGAttachmentOps depthOps{};
                    depthOps.Load = RenderGraph::RGLoadOp::Load;
                    p.AttachDepth(depth, depthOps, RenderGraph::RGDepthAccess::ReadOnly);
                },
                [idLinesVisible, idLinesOccluded, idTrisVisible, idTrisOccluded,
                 idLinesAlways, idTrisAlways,
                 set0 = GizmoCameraSet0Layout(), camBuf = camAlloc.Buffer,
                 camOff = camAlloc.Offset, camValid = camAlloc.Valid(), lineBuf,
                 lineDraws = std::move(lineDraws), triBuf, triDraws = std::move(triDraws), w, h,
                 cam, grid, gridRenderer = &m_GridRenderer, gridPipeline](RenderGraph::RGContext& ctx)
                {
                    auto* cl = ctx.Cmd;
                    auto* dev = ctx.GetDevice();
                    if (!cl || !dev)
                        return;

                    cl->SetViewport(0.0f, 0.0f, static_cast<float>(w), static_cast<float>(h));
                    cl->SetScissor(0, 0, static_cast<int>(w), static_cast<int>(h));

                    if (grid.Show)
                        gridRenderer->RecordRG(ctx, *gridPipeline, &cam, grid.Eye, grid.Is2D,
                                                grid.CamDistance, static_cast<float>(h),
                                                grid.Opacity, grid.Color, grid.Cells);

                    if (!camValid || (!lineDraws.size() && !triDraws.size()))
                        return;
                    const PipelineHandle pipeLinesVisible = ctx.GetOrCreatePipelineVariant(idLinesVisible);
                    const PipelineHandle pipeLinesOccluded = ctx.GetOrCreatePipelineVariant(idLinesOccluded);
                    const PipelineHandle pipeTrisVisible = ctx.GetOrCreatePipelineVariant(idTrisVisible);
                    const PipelineHandle pipeTrisOccluded = ctx.GetOrCreatePipelineVariant(idTrisOccluded);
                    const PipelineHandle pipeLinesAlways = ctx.GetOrCreatePipelineVariant(idLinesAlways);
                    const PipelineHandle pipeTrisAlways = ctx.GetOrCreatePipelineVariant(idTrisAlways);
                    if (!pipeLinesVisible.IsValid() || !pipeLinesOccluded.IsValid() ||
                        !pipeTrisVisible.IsValid() || !pipeTrisOccluded.IsValid() ||
                        !pipeLinesAlways.IsValid() || !pipeTrisAlways.IsValid())
                        return;

                    DescriptorSetDesc dsDesc{};
                    dsDesc.layout = set0;
                    dsDesc.transient = true;
                    dsDesc.debugName = "SV_Gizmos_DS";
                    const DescriptorSetHandle ds = dev->CreateDescriptorSet(dsDesc);
                    if (!ds.IsValid())
                        return;
                    dev->UpdateBufferBinding(ds, 5, camBuf, static_cast<uint32_t>(camOff),
                                             static_cast<uint32_t>(sizeof(CameraData)));

                    GizmoPC pc{};
                    std::memcpy(pc.M, Mathematics::Matrix4x4::Identity().Data(), sizeof(pc.M));

                    // Draws the subset of `draws` this pass owns. Pipeline and
                    // vertex buffer bind lazily on the first match, so a pass
                    // whose subset is empty issues no commands at all — with
                    // nothing opted in, this records exactly what the two-pass
                    // version did.
                    const auto drawSubset = [&](PipelineHandle pipe, BufferHandle buf,
                                                const std::vector<GizmoGroupDraw>& draws,
                                                Editor::SceneTools::GizmoDepthMode depthMode,
                                                float alphaScale)
                    {
                        if (draws.empty() || !buf.IsValid())
                            return;
                        bool bound = false;
                        for (const GizmoGroupDraw& draw : draws)
                        {
                            if (draw.depthMode != depthMode)
                                continue;
                            if (!bound)
                            {
                                cl->SetPipeline(pipe);
                                cl->BindDescriptorSet(0, ds, pipe);
                                cl->SetVertexBuffer(buf, 0);
                                bound = true;
                            }
                            pc.color[0] = draw.color.r;
                            pc.color[1] = draw.color.g;
                            pc.color[2] = draw.color.b;
                            pc.color[3] = draw.color.a * alphaScale;
                            cl->SetPushConstants(pc);
                            cl->Draw(draw.vertexCount, 1u, draw.firstVertex, 0u);
                        }
                    };

                    // Always-on-top first, then occluded, then visible, then the
                    // handles.
                    //
                    // Always-on-top leads because its members are backdrops: the
                    // spline's width band has to sit UNDER the curve and knots
                    // that stay depth-tested, and this pass blends in submission
                    // order.
                    //
                    // Occluded before visible within the depth split: the depth
                    // test partitions each primitive's pixels between the two,
                    // but where two DIFFERENT primitives land on the same pixel
                    // the full-strength fragment blends on top.
                    //
                    // Handles last: the transform handles the user grabs sit on
                    // top of everything, a transparent world overlay included.
                    using Editor::SceneTools::GizmoDepthMode;
                    for (const GizmoDepthMode mode : Editor::SceneTools::kGizmoDepthModeDrawOrder)
                    {
                        if (mode == GizmoDepthMode::SceneDepth)
                        {
                            drawSubset(pipeLinesOccluded, lineBuf, lineDraws, mode,
                                       Editor::SceneTools::kGizmoOccludedAlphaScale);
                            drawSubset(pipeTrisOccluded, triBuf, triDraws, mode,
                                       Editor::SceneTools::kGizmoOccludedAlphaScale);
                            drawSubset(pipeLinesVisible, lineBuf, lineDraws, mode, 1.0f);
                            drawSubset(pipeTrisVisible, triBuf, triDraws, mode, 1.0f);
                            continue;
                        }
                        // AlwaysOnTop and Handle: no depth test, full strength.
                        drawSubset(pipeLinesAlways, lineBuf, lineDraws, mode, 1.0f);
                        drawSubset(pipeTrisAlways, triBuf, triDraws, mode, 1.0f);
                    }
                });
        }
        else
        {
            gizmoColor = RenderGraph::RGTexture{}; // pipelines unavailable: no overlay this frame
        }
    }

    // ── Passes 2+3: selection mask + Sobel outline (selection OR hover, and
    // not the Box highlight style — the old EnablePass gate, as an if). ──
    const bool selectionOutlinesVisible = Editor::SceneViewSettings::Get().GetSelectionOutlinesVisible();
    const bool hasSelectionTarget = (selectionOutlinesVisible && !m_SelectedEntities.empty()) ||
                                    m_HoveredEntity.IsValid();
    const bool outlineEnabled =
        highlightStyle != Editor::SelectionHighlightStyle::Box && hasSelectionTarget;
    if (outlineEnabled)
        DeclareSelectionOutlineRG(frame, finalColor, rs, w, h, samples, selectionOutlinesVisible);

    // ── Pass 4: gizmo composite — declared LAST so the transform gizmo
    // draws on top of outlined selections (declaration order = execution
    // order on the shared finalColor chain). ──
    if (gizmoColor.IsValid())
    {
        std::vector<uint8_t> vs;
        std::vector<uint8_t> fs;
        if (!LoadGizmoCompositeShaderBytes(vs, fs))
            return;
        const SamplerHandle linearClamp = rs->Textures().GetSampler(SamplerPreset::LinearClamp);
        if (!linearClamp.IsValid())
            return;
        const DescriptorSetLayoutDesc set0 = FullscreenSamplerSet0Layout("SV_Gizmo_Composite_Set0");
        const GraphicsPipelineId idComposite = PipelineDescTranslator::InternGraphics(
            *device,
            BuildFullscreenBlendPipelineDesc(vs, fs, set0, "SV_Gizmo_Composite",
                                             BlendFactor::One));
        if (!idComposite.IsValid())
            return;

        frame.AddPass(
            "SV.Gizmos_Composite", kOverlayPhase,
            [&](RenderGraph::RGPassBuilder& p)
            {
                RenderGraph::RGAttachmentOps ops{};
                ops.Load = RenderGraph::RGLoadOp::Load; // blend over the scene (derives ColorLoad)
                ops.Store = RenderGraph::RGStoreOp::Store;
                p.UsePipeline(idComposite);
                p.AttachColor(0, finalColor, ops);
                p.Read(gizmoColor, RenderGraph::RGTextureRead::Sampled);
            },
            [idComposite, set0, gizmoColor, linearClamp, w, h](RenderGraph::RGContext& ctx)
            {
                auto* cl = ctx.Cmd;
                auto* dev = ctx.GetDevice();
                if (!cl || !dev)
                    return;
                const TextureHandle gizmoTex = ctx.GetTexture(gizmoColor);
                if (!gizmoTex.IsValid())
                    return;
                const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(idComposite);
                if (!pipe.IsValid())
                    return;

                cl->SetPipeline(pipe);
                DescriptorSetDesc dsDesc{};
                dsDesc.layout = set0;
                dsDesc.transient = true;
                dsDesc.debugName = "SV_Gizmo_Composite_DS";
                const DescriptorSetHandle ds = dev->CreateDescriptorSet(dsDesc);
                if (!ds.IsValid())
                    return;
                dev->UpdateCombinedImageSamplerBinding(ds, 0, gizmoTex, linearClamp);
                cl->BindDescriptorSet(0, ds, pipe);
                cl->SetViewport(0.0f, 0.0f, static_cast<float>(w), static_cast<float>(h));
                cl->SetScissor(0, 0, static_cast<int>(w), static_cast<int>(h));
                cl->Draw(3, 1);
            });
    }

    // Game UI overlay: composite the world's UIDocument HUDs over the editing
    // viewport so the Scene View previews the in-game UI. The GameUI pass runs at
    // phase kUI (400), so it sorts after the gizmo composite's kOverlay (300) into
    // finalColor (composited over the scene). User-toggleable via the Scene View
    // "Show Game UI" setting (default on).
    if (svSettings.GetShowGameUI())
    {
        if (!m_GameUI)
            // The Scene View overlays onto the editor's shared scene+gizmos target,
            // so a Fullscreen UIDocument must NOT clear it (neverClearTarget=true).
            m_GameUI = GameUIHost::CreateForHost(
                device, &EngineCore::GetInstance().GetAssetManager(),
                &EngineCore::GetInstance().GetJobSystem(), ApplicationPaths::GetInstallAssetsRoot(),
                /*neverClearTarget=*/true);
        m_GameUiScale.Apply(*m_GameUI->GetUIManager());
        // The HUD composites onto the scene pipeline's finalColor: its
        // declared space is the PRODUCER's stamp (#784), not the display's.
        m_GameUI->SyncAndRender(&GetWorld(), frame, finalColor,
                                UI::UITargetSpace::ForPipelineOutput(
                                    rs->GetPipelineOutputSpaceRG(),
                                    device->GetActiveHdrOutputMode()),
                                w, h);
    }
    else if (m_GameUI)
    {
        // Toggled off → free the host (its UIManager, GPU rings, and asset-pinned
        // document subtrees) instead of leaving a full game-UI stack resident and
        // frozen per pane. Re-created on demand when the toggle comes back on.
        m_GameUI.reset();
    }
}

void SceneViewController::DeclareSelectionOutlineRG(RenderGraph::RGFrame& frame,
                                                     RenderGraph::RGTexture finalColor,
                                                     Engine::Renderer::RenderServices* rs,
                                                     uint32_t w, uint32_t h, uint32_t samples,
                                                     bool includeSelectedEntities)
{
    IDevice* device = frame.Device();
    auto* world = &GetWorld();
    if (!device)
        return;

    // Ordered contributor set (selection + descendants, hover + descendants),
    // de-duped exactly as the resolve below consumes it, without the entities
    // that are not active in the hierarchy: they render nothing, so they outline
    // nothing. The cheap dirty key is built from THIS set's ids + world
    // transforms + camera VP — without the per-entity mesh/plugin resolution — so
    // a cache hit skips that resolution (the reported hover-and-hold cost), not
    // just the GPU mask pass; an entity switching off or on changes the set.
    std::vector<ECS::EntityHandle> contributors;
    Editor::CollectSelectionOutlineContributors(
        *world,
        {m_SelectedEntities, m_SelectionDescendants, m_HoveredEntity, m_HoveredDescendants, includeSelectedEntities},
        contributors);

    if (contributors.empty())
    {
        m_OutlineMaskValid = false;
        return;
    }

    // ── Cheap dirty key: dimensions + camera VP + per-contributor id, world
    // transform, and (MeshRenderer) mesh identity and on/off state.
    // Skinned/wind silhouettes animate without a transform change, and
    // plugin/procedural contributors (e.g. an EZTree with no MeshRenderer) carry
    // content not folded into the key, so the last resolve records
    // m_OutlineMaskAnimated / m_OutlineMaskHasPlugin and forces a per-frame
    // re-render while either holds. (The mask is on-top, so foreign occluders
    // never affect it.) ──
    // The key's FNV-1a start value: not the offset basis. The key lives for one run; nothing saves or sends it.
    constexpr uint64_t kOutlineMaskKeyStartValue = 1469598103934665603ull;
    const uint64_t dimensions = (static_cast<uint64_t>(w) << 32) | h;
    uint64_t key = Hashing::Fnv1a64Value(kOutlineMaskKeyStartValue, dimensions);
    key = Hashing::Fnv1a64(m_FrameCameraData.viewProjRel.Data(), sizeof(float) * 16, key);
    key = Hashing::Fnv1a64(m_FrameCameraData.renderOriginSector, sizeof(m_FrameCameraData.renderOriginSector), key);
    for (const ECS::EntityHandle e : contributors)
    {
        key = Hashing::Fnv1a64Value(key, static_cast<uint64_t>(ECS::EntityHandleHash{}(e)));
        if (const auto* xf = world->GetComponent<Components::WorldTransform>(e))
            key = Hashing::Fnv1a64(xf, Components::kTransformPoseBytes, key);
        else
            key = Hashing::Fnv1a64Value(key, uint64_t{0});
        uint64_t contentWord = 0;
        if (const auto* mr = world->GetComponent<Components::MeshRenderer>(e))
            contentWord ^= static_cast<uint64_t>(mr->meshGpuHandleId) |
                           (world->IsComponentEnabled(e, ECS::GetComponentTypeId<Components::MeshRenderer>())
                                ? (1ull << 62)
                                : 0ull);
        key = Hashing::Fnv1a64Value(key, contentWord);
    }

    Rendering::Passes::OutlineStyle style = SelectionOutlineStyle();

    // ── Retained (pool-persistent, per-view) silhouette mask. NOT a transient:
    // transients alias frame-to-frame, so a mask read on a cache-hit frame
    // (when no geometry re-renders) would sample stale/aliased memory. The
    // physical is stable across frames while imported+read every frame; a
    // physical change (resize / age-out / device rebuild) forces a re-render
    // regardless of the content key. ──
    TextureDesc md{};
    md.width = w;
    md.height = h;
    md.format = static_cast<uint32_t>(Rendering::Passes::OutlineRenderer::MaskFormat(style));
    md.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::ShaderResource);
    md.sampleCount = 1;
    md.debugName = "SV.SelectionMask";
    const std::string maskName =
        m_RenderNamePrefix + ".SelectionMask.V" + std::to_string(static_cast<uint64_t>(m_ViewId));
    const RenderGraph::RGTexture maskTex = frame.ImportPersistentTexture(maskName.c_str(), md);
    if (!maskTex.IsValid())
    {
        m_OutlineMaskValid = false;
        return;
    }
    const uint64_t maskPhysical = static_cast<uint64_t>(frame.PhysicalTexture(maskTex));
    const bool physicalChanged = maskPhysical != m_OutlineMaskPhysical || maskPhysical == 0;
    const bool needResolve = !m_OutlineMaskValid || physicalChanged || key != m_OutlineMaskKey ||
                             m_OutlineMaskAnimated || m_OutlineMaskHasPlugin;

    if (needResolve)
    {
        // Resolve the per-entity mesh and plugin draws now: the costly part (component lookups, plugin dispatch,
        // MeshGPURegistry resolves) that a cache hit skips.
        Engine::Renderer::OutlineMaskDrawBuilder builder(*world, *rs, m_FrameCameraData, m_ViewId);
        std::vector<Editor::SelectionMaskPart> pluginParts;
        bool anyPluginContributor = false;
        for (const ECS::EntityHandle e : contributors)
            anyPluginContributor = AppendSelectionMaskDraws(*world, builder, e, pluginParts) || anyPluginContributor;
        std::vector<Rendering::Passes::OutlineMaskDraw> draws = builder.TakeDraws();

        if (draws.empty())
        {
            // Nothing resolvable this frame — drop the cache so the next
            // non-empty set forces a fresh render (its physical may have aged
            // out meanwhile).
            m_OutlineMaskValid = false;
            m_OutlineMaskAnimated = false;
            m_OutlineMaskHasPlugin = false;
            if (builder.UnboundMeshCount() > 0 || builder.UnknownMeshCount() > 0)
            {
                static bool sLoggedOnce = false;
                if (!sLoggedOnce)
                {
                    sLoggedOnce = true;
                    Logger::Log::Warning(
                        "[SelectionMask] selected entity has no MeshGPU handle/entry (noHandle={}, "
                        "noEntry={}); outline will be missing for primitives whose meshGpuHandleId is 0.",
                        builder.UnboundMeshCount(), builder.UnknownMeshCount());
                }
            }
            return;
        }

        // Skinned and wind content, and any plugin contributor, re-render every frame (their silhouettes change
        // under a stable cheap key); static MeshRenderer content rides the cache next frame.
        m_OutlineMaskAnimated = std::any_of(draws.begin(), draws.end(),
                                            [](const Rendering::Passes::OutlineMaskDraw& d) { return d.Animates(); });
        m_OutlineMaskHasPlugin = anyPluginContributor;
        // Plant draws always invalidate the retained mask, including at rest.
        style.BlendPlantEdges = std::any_of(draws.begin(), draws.end(), [](const auto& draw) {
            return draw.PlantInstance != UINT32_MAX;
        });

        Rendering::Passes::OutlineMaskTargets targets{};
        targets.Mask = maskTex;
        if (const auto* view = rs->Views().FindPerView(m_ViewId))
            targets.PlantLight = view->CurrentLightBuffer();
        targets.Samples = samples;
        targets.Viewport = {0, 0, static_cast<int32_t>(w), static_cast<int32_t>(h)};
        // The mask pass reads the palette atlas only in the frame that declared the atlas.
        Rendering::Passes::OutlinePalette palette{};
        palette.Buffer = rs->GetSkinPaletteAtlas().GetBuffer();
        if (rs->FrameRG().For.Frame == &frame)
            palette.Graph = rs->FrameRG().SkinPaletteAtlas;
        if (!m_Outline.DeclareMask(frame, targets, std::move(draws), palette,
                                   rs->Textures().GetSampler(SamplerPreset::LinearRepeat), "SV.SelectionMask",
                                   kOverlayPhase))
        {
            m_OutlineMaskValid = false;
            return;
        }

        m_OutlineMaskKey = key;
        m_OutlineMaskPhysical = maskPhysical;
        m_OutlineMaskValid = true;
    }

    // A cache hit, or a resolve that made a mask: draw the outline only over a valid cached mask.
    if (!m_OutlineMaskValid)
        return;
    m_Outline.DeclareComposite(frame, finalColor, maskTex, style, rs->Textures().GetSampler(SamplerPreset::LinearClamp),
                               "SV.Selection_Outline", kOverlayPhase);
}

} // namespace GameEngine
