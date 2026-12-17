#include "Engine/Rendering/Pipeline/Nodes/SortedTransparentNode.h"

#include "Engine/Rendering/Pipeline/ForwardFogKeywords.h"
#include "Engine/Rendering/Pipeline/Nodes/WorldRenderNode.h" // ParseWorldPassKeywords
#include "Engine/Rendering/Pipeline/PipelineResourceNames.h"
#include "Engine/Rendering/RenderServices.h"
#include "Rendering/Passes/NextGenRenderOptions.h"

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{
using namespace ::GameEngine::Rendering;

bool SortedTransparentNode::Initialize(std::string nodeId, std::string nodeJson, std::string* /*outError*/)
{
    m_Id = std::move(nodeId);
    m_Json = std::move(nodeJson);
    // Same keyword source as WorldRenderNode so the drained variant matches the
    // world pass. Instanced STAYS (S2): the run draws fetch per-record data
    // through the GE_INSTANCED buffer-reference path.
    m_PassKeywords = ParseWorldPassKeywords(m_Json);
    return true;
}

void SortedTransparentNode::DeclareForView(ViewDeclare& d)
{
    if (!d.ViewColor.IsValid() && !d.ViewDepth.IsValid())
        return;

    // WorldRenderNode built the sorted set earlier in the frame (before its
    // opaque peel). If the sort did not engage for this view (no
    // order-dependent Blend in sight), Active is false and the Blend draws
    // rode the batched path — nothing to drain here. The drain itself
    // re-checks under the same frame guard.
    if (!d.Services.IsSortedTransparentActive(d.View.id))
        return;

    // Reconstruct the world targets from this node's own view-declare (same
    // pattern as ScatterBNode) so the drain writes the same MSAA colour + depth
    // and re-resolves into SceneColor. Because this node is declared after
    // HZBBuild / OcclusionCullP2 / ScatterB, the transparents blend over both
    // opaque phases (phase A + the phase-B recover) instead of before the recover.
    Engine::Renderer::RenderServices::WorldPassTargetsRG t{};
    t.Color = d.ViewColor;
    t.Depth = d.ViewDepth;
    t.Resolve = d.ViewResolve;
    t.BloomSampleDelta = d.ViewBloomSampleDelta;
    t.DepthResolved = d.ViewDepthResolved;
    t.GTAO = d.ResolveTexture(Names::View::GTAO);
    t.SkyBackdrop = d.ResolveTexture(Names::Res::SkyBackdrop);
    t.ResolveFromPipeline = d.ResolveFromPipeline;
    ResolveViewVrsTargets(d, t.ShadingRateImage, t.ShadingRateTexelWidth, t.ShadingRateTexelHeight,
                          t.RasterizationRateMap);

    const bool routeToAvboit =
        ::GameEngine::Rendering::Passes::GetTransparencyMode() ==
            ::GameEngine::Rendering::Passes::TransparencyMode::AdaptiveVoxelOit &&
        d.RenderWidth > 0u && d.RenderHeight > 0u && d.ViewColor.IsValid();
    if (routeToAvboit)
    {
        const auto& colorDesc = d.Frame.Graph().ResourceDesc(d.ViewColor.Id);
        TextureDesc layerDesc{};
        layerDesc.width = d.RenderWidth;
        layerDesc.height = d.RenderHeight;
        layerDesc.mipLevels = 1u;
        layerDesc.arrayLayers = 1u;
        layerDesc.sampleCount = 1u;
        layerDesc.format = colorDesc.Format;
        layerDesc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::ShaderResource);
        layerDesc.debugName = "AVBOIT.TransparentLayer";
        const RenderGraph::RGTexture avboitLayer =
            d.Frame.CreateTexture(d.PassName("AVBOIT.TransparentLayer").c_str(), layerDesc);
        RenderGraph::RGTexture clearTarget = avboitLayer;

        if (colorDesc.SampleCount > 1u)
        {
            TextureDesc msDesc = layerDesc;
            msDesc.sampleCount = colorDesc.SampleCount;
            msDesc.debugName = "AVBOIT.TransparentLayer.MS";
            clearTarget = d.Frame.CreateTexture(d.PassName("AVBOIT.TransparentLayer.MS").c_str(), msDesc);
            t.Color = clearTarget;
            t.Resolve = avboitLayer;
        }
        else
        {
            t.Color = avboitLayer;
            t.Resolve = {};
        }
        t.BloomSampleDelta = {};
        t.ResolveFromPipeline = false;

        RenderGraph::RGAttachmentOps clearOps{};
        clearOps.Load = RenderGraph::RGLoadOp::Clear;
        clearOps.Store = RenderGraph::RGStoreOp::Store;
        clearOps.Clear.Color = ColorLinear(0.0f, 0.0f, 0.0f, 0.0f);
        clearOps.WritesEveryPixel = true;
        d.Frame.AddPass(
            d.PassName("AVBOIT.ClearTransparentLayer").c_str(), PassPhase::kDefault,
            [clearTarget, clearOps](RenderGraph::RGPassBuilder& builder)
            { builder.AttachColor(0u, clearTarget, clearOps); },
            [](RenderGraph::RGContext&) {});

        d.Services.AddSortedTransparentDrainForView(d.Frame, d.View.id, t,
                                                    m_PassKeywords | HeightFogPassKeyword(d) |
                                                        DecideViewSkyLightKeyword(d.Services, d.View, m_PassKeywords));
        d.PublishTexture(Names::View::AvboitTransparentLayer, avboitLayer);
        return;
    }

    // These transparents draw before the volumetric fog composite, which fogs them by the opaque
    // depth behind them; the height fog they take in their own shaders.
    d.Services.AddSortedTransparentDrainForView(d.Frame, d.View.id, t,
                                                m_PassKeywords | HeightFogPassKeyword(d) |
                                                    DecideViewSkyLightKeyword(d.Services, d.View, m_PassKeywords));
}

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
