#include "Engine/Rendering/Pipeline/Nodes/OutlineNode.h"

#include "Components/Rendering/MeshRenderer.h"
#include "Components/Rendering/Outlined.h"
#include "Components/SceneViewHidden.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Entity.h"
#include "ECS/World.h"
#include "Engine/Rendering/CameraAspectRatio.h"
#include "Engine/Rendering/OutlineMaskDrawBuilder.h"
#include "Engine/Rendering/PostProcessSettings.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/TextureService.h"
#include "Engine/Rendering/ViewRegistry.h"
#include "Rendering/Core/PassPhase.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{
using namespace ::GameEngine::Rendering;

namespace
{
Passes::OutlineStyle StyleOf(const PostProcessSettings& settings)
{
    Passes::OutlineStyle style{};
    style.Color = {settings.OutlineColorR, settings.OutlineColorG, settings.OutlineColorB, settings.OutlineColorA};
    style.Thickness = settings.OutlineThickness;
    style.VisibleStrength = settings.OutlineVisibleStrength;
    style.HiddenStrength = settings.OutlineHiddenStrength;
    return style;
}

// The view draws the mesh: its renderer is on one of the view's layers, it is not a shadow proxy, and an editor
// view does not hide it.
bool ViewDrawsMesh(const ViewDesc& view, ECS::World& world, ECS::EntityHandle entity)
{
    const auto* renderer = world.GetComponent<Components::MeshRenderer>(entity);
    if (!renderer || renderer->shadowCasting == Components::ShadowCasting::ShadowsOnly ||
        !renderer->RenderLayers.Intersects(view.ActiveRenderLayerMask()))
        return false;
    return !view.DropsEditorHidden() || (!world.HasComponent<Components::SceneViewHidden>(entity) &&
                                          !world.HasComponent<Components::SceneViewHiddenInHierarchy>(entity));
}

// The camera's pixels in a mask of `maskWidth` by `maskHeight` that covers the view's render extent.
Mathematics::RectInt MaskViewport(const ViewDeclare& d, uint32_t maskWidth, uint32_t maskHeight)
{
    const ViewLetterbox letterbox = d.Services.Views().GetViewLetterbox(d.View.id);
    if (!letterbox.active || d.RenderWidth == 0 || d.RenderHeight == 0)
        return {0, 0, static_cast<int32_t>(maskWidth), static_cast<int32_t>(maskHeight)};
    const float scaleX = static_cast<float>(maskWidth) / static_cast<float>(d.RenderWidth);
    const float scaleY = static_cast<float>(maskHeight) / static_cast<float>(d.RenderHeight);
    return {static_cast<int32_t>(std::lround(letterbox.x * scaleX)), static_cast<int32_t>(std::lround(letterbox.y * scaleY)),
            static_cast<int32_t>(std::lround(letterbox.width * scaleX)),
            static_cast<int32_t>(std::lround(letterbox.height * scaleY))};
}
} // namespace

bool OutlineNode::Initialize(std::string nodeId, std::string nodeJson, std::string* outError)
{
    (void)nodeId;
    m_OutputRef = Names::View::Resolve;
    try
    {
        const auto json = nlohmann::json::parse(nodeJson);
        if (json.is_object() && json.contains("output") && json["output"].is_string())
            m_OutputRef = json["output"].get<std::string>();
    }
    catch (const std::exception& ex)
    {
        if (outError)
            *outError = std::string("Outline node JSON parse failed: ") + ex.what();
        return false;
    }
    return true;
}

void OutlineNode::CollectOutlinedEntities(ECS::World& world)
{
    m_Entities.clear();
    world.Query<ECS::Read<Components::Outlined>>().Each(
        [&](ECS::EntityHandle entity, const Components::Outlined& outlined)
        {
            m_Entities.push_back(entity);
            if (!outlined.IncludeDescendants)
                return;
            Components::DescendantsOf(world, entity, m_Hierarchy, m_Descendants);
            m_Entities.insert(m_Entities.end(), m_Descendants.begin(), m_Descendants.end());
        });
    std::sort(m_Entities.begin(), m_Entities.end(),
              [](ECS::EntityHandle a, ECS::EntityHandle b) { return a.Bits() < b.Bits(); });
    m_Entities.erase(std::unique(m_Entities.begin(), m_Entities.end()), m_Entities.end());
    std::erase_if(m_Entities,
                  [&](ECS::EntityHandle entity) { return !ECS::Entity(&world, entity).IsEnabledInHierarchy(); });
}

void OutlineNode::RequestPipelinesAhead(const ViewPipelinesAhead& ahead)
{
    if (ahead.View.worldPaused || !ahead.View.ActiveRenderLayerMask().Bits)
        return;
    IDevice* device = ahead.Services.GetDevice();
    if (!device)
        return;
    const PostProcessSettings& settings =
        ahead.Services.GetEffectivePostProcessSettings(ahead.View.id, ahead.View.worldId);
    if (!settings.IsOutlineActive())
        return;
    const std::optional<Rendering::PipelineFormatKey> compositeKey = ahead.SingleColorTargetKey(m_OutputRef);
    if (!compositeKey)
        return;
    const Passes::OutlineStyle style = StyleOf(settings);
    const TextureFormat depthFormat = style.TestsOcclusion() ? TextureFormat::D32_FLOAT : TextureFormat{};
    m_Renderer.RequestPipelines(*device, style, ahead.DepthSampleCount(), depthFormat, *compositeKey);
}

void OutlineNode::DeclareForView(ViewDeclare& d)
{
    if (d.View.worldPaused || !d.View.ActiveRenderLayerMask().Bits)
        return;
    ECS::World* world = ECS::World::FindLiveWorld(d.View.worldId);
    if (!world || world->Query<ECS::Read<Components::Outlined>>().Count() == 0)
        return;
    const PostProcessSettings& settings = d.Services.GetEffectivePostProcessSettings(d.View.id, d.View.worldId);
    if (!settings.IsOutlineActive())
        return;
    const CameraData* camera = d.Services.Views().FindCameraData(d.View.cameraId);
    if (!camera)
        return;

    RenderGraph::RGTexture target{};
    if (m_OutputRef == Names::View::Resolve)
        target = d.ViewResolve.IsValid() ? d.ViewResolve : d.ResolveTexture(Names::View::Resolve);
    else
        target = d.ResolveTexture(m_OutputRef);
    if (!target.IsValid())
        return;

    CollectOutlinedEntities(*world);
    OutlineMaskDrawBuilder builder(*world, d.Services, *camera);
    for (const ECS::EntityHandle entity : m_Entities)
    {
        const auto* transform = world->GetComponent<Components::WorldTransform>(entity);
        if (transform && ViewDrawsMesh(d.View, *world, entity))
            builder.AppendMeshRenderer(entity, *transform);
    }
    std::vector<Passes::OutlineMaskDraw> draws = builder.TakeDraws();
    if (draws.empty())
        return;

    const Passes::OutlineStyle style = StyleOf(settings);
    const RenderGraph::RGTexture depth = d.ViewDepth;
    const RenderGraph::RGGraph& graph = d.Frame.Graph();
    // Occlusion attaches the scene depth to the mask draw: the mask then takes the depth's size and samples.
    const bool testsOcclusion = style.TestsOcclusion() && depth.IsValid();
    const RenderGraph::RGResourceDesc& extent = graph.ResourceDesc(testsOcclusion ? depth.Id : target.Id);
    Passes::OutlineMaskTargets targets{};
    targets.Samples = depth.IsValid() ? std::max(graph.ResourceDesc(depth.Id).SampleCount, 1u) : 1u;
    targets.SceneDepth = testsOcclusion ? depth : RenderGraph::RGTexture{};
    targets.Viewport = MaskViewport(d, extent.Width, extent.Height);

    TextureDesc mask{};
    mask.width = std::max(extent.Width, 1u);
    mask.height = std::max(extent.Height, 1u);
    mask.format = static_cast<uint32_t>(Passes::OutlineRenderer::MaskFormat(style));
    mask.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::ShaderResource);
    mask.debugName = "OutlineMask";
    targets.Mask = d.Frame.CreateTexture(d.ViewName("Outline.Mask.V").c_str(), mask);

    Passes::OutlinePalette palette{};
    palette.Buffer = d.Services.GetSkinPaletteAtlas().GetBuffer();
    if (d.Services.FrameRG().For.Frame == &d.Frame)
        palette.Graph = d.Services.FrameRG().SkinPaletteAtlas;

    if (!m_Renderer.DeclareMask(d.Frame, targets, std::move(draws), palette, SamplerHandle{},
                                d.PassName("Mask").c_str(), PassPhase::kPostProcess))
        return;
    m_Renderer.DeclareComposite(d.Frame, target, targets.Mask, style,
                                d.Services.Textures().GetSampler(SamplerPreset::LinearClamp),
                                d.PassName("Composite").c_str(), PassPhase::kPostProcess);
}

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
