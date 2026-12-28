#include "CBTTerrainECS/CBTRenderNode.h"

#include "CBTTerrainECS/CBTRenderFeature.h"
#include "CBTTerrainECS/CBTTerrainMaterial.h"

#include "CBTTerrain/CBTInstance.h"
#include "CBTTerrain/CBTLayout.h"
#include "CBTTerrain/CBTResources.h"
#include "CBTTerrain/CBTUpdateNode.h"

#include "TerrainECS/TerrainRenderFeature.h"

#include "Engine/Rendering/MaterialSystem.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/SurfaceBlendFeature.h"
#include "Engine/Rendering/Pipeline/ForwardFogKeywords.h"
#include "Engine/Rendering/Pipeline/ReflectionsProvider.h"

#include "Rendering/Camera/CameraTypes.h" // ViewPurpose
#include "Rendering/Core/Device.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"

#include "Logger/Logger.h"

#include <cstdlib> // getenv (GE_CBT_DESC_DEBUG)

namespace GameEngine::CBTTerrainECS
{

using namespace GameEngine::Rendering;
using namespace GameEngine::Engine::Renderer;

namespace
{
// A live world pass records the actual view formats, including reflection targets and MSAA.
// Wait for foreground requests to drain and for the asynchronous base material to publish.
bool RequestEditorTerrainMaterial(Pipeline::ViewDeclare& d, CBTRenderFeature& feature)
{
    auto& rs = d.Services;
    const auto pending = rs.Materials().GetPrewarmProgress();
    if (pending.submitted != pending.completed || rs.Views().GetViewWorldColorSampleCount(d.View.id) == 0u)
        return false;
    auto keywords = rs.Views().GetViewDeclaredWorldPassKeywords(d.View.id);
    auto formats = rs.Views().GetViewWorldColorFormatKey(d.View.id);
    if (!keywords || formats.ColorCount == 0u)
        return false;

    // The first terrain can enable the world pass's surface id after the existing color targets.
    const auto* blend = rs.GetFeature<SurfaceBlendFeature>();
    if (blend && !HasKeyword(*keywords, MaterialKeyword::SurfaceBlendId))
    {
        const auto settings =
            blend->ResolveEffectiveSettings(rs.GetEffectivePostProcessSettings(d.View.id, d.View.worldId));
        if (settings.IsEffectivelyActive() && settings.AutoBlendPlacedAssetsOnTerrain)
        {
            const uint8_t slot = HasKeyword(*keywords, MaterialKeyword::SSSRNormalRoughness) ? 4u : 1u;
            if (formats.ColorCount > slot)
                return false;
            formats.ColorFormats[slot] = TextureFormat::R32_UINT;
            formats.ColorCount = static_cast<uint8_t>(slot + 1u);
            *keywords |= MaterialKeyword::SurfaceBlendId;
        }
    }
    feature.RequestColorPipelines(rs, keywords, formats);
    return !rs.Materials().IsBaseCompileInFlight(CBTTerrainMaterialGuid());
}

void EmitCbtForwardDraw(Pipeline::ViewDeclare& d, CBTRenderFeature& feature, TerrainCapture& capture)
{
    auto& rs = d.Services;

    static const bool kCbtViewDebug = std::getenv("GE_CBT_DESC_DEBUG") != nullptr;
    if (kCbtViewDebug)
    {
        Logger::Log::Info("CBT.View id={} purpose={} rgFrame={} graph={} instance=0",
                          static_cast<uint32_t>(d.View.id), static_cast<int>(d.View.purpose),
                          d.Frame.FrameIndex(), static_cast<const void*>(&d.Frame));
    }

    // Bisect toggle (GE_CBT_NO_DRAW=1): keep the CBT.Update compute running but skip
    // the forward DRAW. Isolates whether the entity-deletion device-lost needs CBT's
    // draw (its forward pass / descriptor-buffer usage) or just CBT's compute update
    // (GPU time / barriers). The device-lost is engine-side in frame N+1's consumption
    // of frame N's scatter/culling state (RenderDoc proved frame N healthy); this
    // narrows CBT's trigger for the engine-side fix.
    static const bool kCbtNoDraw = std::getenv("GE_CBT_NO_DRAW") != nullptr;
    if (kCbtNoDraw)
        return;
    capture.Declare(d, feature);
    // The terrain draws into this view, so an update that is not at rest can change the view's depth.
    if (feature.WritesDynamicDepth())
        rs.NotifyUnversionedMotion(d.View.id);

    const MaterialKeyword baseKeywords = rs.GetWorldPassKeywords(d.View.id).value_or(MaterialKeyword::None);
    // Key like WorldRenderNode: with SSSR the pass has a second color target, and a variant without the
    // keyword declares no output for it. Ask the providers, not the frame: CBT declares before WorldRenderNode,
    // so this frame's reflections and height fog are not yet recorded.
    const MaterialKeyword passKeywords = CBTRenderFeature::ComposeColorKeywords(
        baseKeywords,
        Engine::Renderer::Pipeline::ReflectionsProvider::WorldPassKeyword(d),
        Engine::Renderer::Pipeline::HeightFogPassKeyword(d));

    // The terrain's depth goes into the camera prepass (the draw's head), so GTAO, the screen-space shadows,
    // the light-cull depth bounds and every other reader of the prepass depth see the ground, and the world
    // pass can attach that depth read-only.
    feature.EmitForwardDraw(rs, d.Frame, d.View.id, passKeywords, /*withPrepassHead=*/true);
}

// The terrain's shadow on the directional light (TerrainShadowBake): declares this frame's bake
// when the sun or the heights changed and publishes the clearance map for this view. Planar
// terrains only; a spherical domain casts no map.
void DeclareTerrainShadow(Pipeline::ViewDeclare& d, CBTRenderFeature& feature,
                          const CBTTerrain::CBTFrameParams& params)
{
    if (feature.GetDomainConfig().DomainMode != CBTTerrain::kDomainPlanar)
        return;
    auto& rs = d.Services;
    TerrainShadowBakeInputs inputs = TerrainShadowBake::GeometryOf(params);
    inputs.Source = feature.GetTerrainShadowSource();
    // The height changes of the source the bake reads: a paged source also changes where a page is
    // assigned, released or fades, where the update re-evaluates the draw's corners too.
    const CBTTerrain::CBTClassifyDesc& classify = feature.GetClassify();
    CBTTerrain::HeightChangeCells changed = classify.TexelCells;
    if (inputs.Source.IsPaged())
        changed.Unite(classify.PageCells);
    inputs.DirtyMinU = changed.Bounds().X;
    inputs.DirtyMinV = changed.Bounds().Y;
    inputs.DirtyMaxU = changed.Bounds().Right();
    inputs.DirtyMaxV = changed.Bounds().Bottom();
    if (auto* terrainFeature = rs.GetFeature<TerrainECS::TerrainRenderFeature>())
        inputs.HeightUploadPass = terrainFeature->GetHeightmapUploadPassRG(d.Frame.FrameIndex(), &d.Frame);
    feature.GetTerrainShadowBake().DeclareForView(rs, d.Frame, d.View.id, d.View.worldId, inputs);
}
} // namespace

bool CBTRenderNode::Initialize(std::string /*nodeId*/, std::string nodeJson,
                               std::string* outError)
{
    m_DrawProducer = DrawProducerRegistry::Register("Terrain");
    return m_Capture.Initialize(nodeJson, outError);
}

void CBTRenderNode::RequestPipelinesAhead(const Pipeline::ViewPipelinesAhead& ahead)
{
    auto& rs = ahead.Services;
    if (!rs.GetDevice())
        return;
    if (!TerrainECS::TerrainRenderFeature::PurposeDrawsTerrain(ahead.View.purpose))
        return;
    auto* feature = rs.GetFeature<CBTRenderFeature>();
    if (!feature || !feature->IsActive())
        return;
    const auto* terrainRender = rs.GetFeature<TerrainECS::TerrainRenderFeature>();
    if (!terrainRender || !terrainRender->ViewDrawsActiveTerrain(ahead.View.UnpausedRenderLayerMask()))
        return;
    feature->RequestColorPipelines(rs, rs.Views().GetViewDeclaredWorldPassKeywords(ahead.View.id),
                                   ahead.WorldColorTargetsKey());
    feature->RequestShadowBakePipelinesAhead(rs);
}

void CBTRenderNode::DeclareForView(Pipeline::ViewDeclare& d)
{
    auto& rs = d.Services;
    auto* device = rs.GetDevice();
    if (!device)
        return;

    // Every view that runs this node, drawn or paused, drops the views of a retired terrain texture before
    // any return below: the terrain feature frees the texture after its quarantine whether or not a view draws.
    // A no-op when nothing retired since the last call.
    auto& feature = rs.EnsureFeature<CBTRenderFeature>();
    if (auto* terrainFeature = rs.GetFeature<TerrainECS::TerrainRenderFeature>())
        feature.ConsumeTerrainRetire(*terrainFeature);
    if (d.View.worldPaused)
        return;

    // Game / EditorScene claim CBT.Update and draw. EditorPreview may draw only as
    // a follower of an update already recorded in THIS graph this frame (bookmark
    // preview shares the window graph with EditorScene). It must not ClaimUpdate or
    // BuildFrameParams: those would overwrite the scene camera's classify UBO, and
    // a solo EditorPreview graph (thumbnails / asset preview) is the device-lost
    // that closed this gate — draw without a producer, null set-2 vertex fetch.
    // UtilityCapture stays skipped; an ocean mirror draws the terrain through
    // CBTRenderFeature's forward emit, as a follower too. Every follower draws the claiming view's
    // tessellation through its own cull view's stream (CBTRenderFeature::BuildCullViewTable).
    if (!TerrainECS::TerrainRenderFeature::PurposeDrawsTerrain(d.View.purpose))
        return;

    // Only the scene editor anticipates terrain creation. Kernels, buffers and page tables
    // still wait for a live terrain, and a view that already drew one has a warm material.
    if (!feature.IsActive())
    {
        if (d.View.purpose == ViewPurpose::EditorScene && !m_RequestedEditorMaterial &&
            !feature.IsInitialized() && device->BuildsPipelineRequestsOffCallingThread())
            m_RequestedEditorMaterial = RequestEditorTerrainMaterial(d, feature);
        return;
    }
    // A view whose layers miss the terrain's declares nothing of it: no update, draw or shadow.
    auto* terrainRender = rs.GetFeature<TerrainECS::TerrainRenderFeature>();
    if (!terrainRender || !terrainRender->ViewDrawsActiveTerrain(d.View.ActiveRenderLayerMask()))
        return;
    terrainRender->NoteTerrainDrawnRG(d.Frame.FrameIndex());
    if (!feature.EnsureInitialized(*device, rs))
        return;

    if (d.View.purpose == Rendering::ViewPurpose::EditorPreview)
    {
        if (!feature.UpdateDeclaredInGraph(&d.Frame, d.Frame.FrameIndex()))
            return;
        EmitCbtForwardDraw(d, feature, m_Capture);
        return;
    }

    if (!feature.ConsumeTerrainRetire(*terrainRender))
        return;
    // C7 planet observability (GE_CBT_PLANET_DEBUG): the falsifiable "planet is active"
    // signal for a runtime verify. The seed/re-seed already logs GE_CBT.Planet with the
    // domain + root count; this re-affirms it periodically (stall-free — no GPU readback
    // in the render path; live-bisector counts are covered by CBTTerrainTests). Idle
    // runs (env unset) pay nothing.
    static const bool kCBTPlanetDebug = std::getenv("GE_CBT_PLANET_DEBUG") != nullptr;
    if (kCBTPlanetDebug)
    {
        static uint32_t sPlanetLogThrottle = 0u;
        if ((sPlanetLogThrottle++ % 120u) == 0u)
        {
            const CBTTerrain::CBTInstance& inst = feature.GetInstance();
            Logger::Log::Info("GE_CBT.Planet domain={} roots={} baseDepth={} maxDepth={}",
                              inst.GetDomainMode() == CBTTerrain::kDomainSpherical ? "spherical"
                                                                                   : "planar",
                              inst.GetRootCount(), inst.GetBaseDepth(),
                              feature.GetClassify().TargetDepth);
        }
    }

    // The one place a device frame enters CBT: everything below (the height/atlas/coarse
    // ring binds, the params + surface + sculpt slot writes, and the push constant the GPU
    // reduces) derives its ring element from this counter, so CPU and GPU cannot disagree.
    // The device's own index is a CHANGE TOKEN, not a slot — reducing its wrapped value by
    // the ring depth strands element kCBTFrameParamsRing-1 forever, which is the whole
    // write-after-fence margin (see CBTFrameRingSlot). Per view, so idempotent within a frame.
    const uint32_t frameCounter = feature.GetInstance().AdvanceFrameCounter(device->GetFrameAdvanceToken());

    // Restart the tree from its roots when the domain changed, the drawn terrain was retired above or
    // replaced in the last BuildFrameParams, or the depth cap was lowered. Repeats within CBTTreeSeed's
    // window wait until they settle. Waits only its graphics submissions; no-op when nothing changed.
    feature.EnsureSeeded(frameCounter);

    // C4: gather this view's camera + the active terrain's heightmap/world-size (the
    // SAME data CDLOD renders) and bind the height source into this frame's ring slot.
    // Returns false when there is no active terrain -> nothing to render this frame.
    CBTTerrain::CBTFrameParams params{};
    if (!feature.BuildFrameParams(rs, d.View.id, d.RenderWidth, d.RenderHeight, frameCounter, params, d.Frame))
        return;
    // A tree restarted above draws its settled shape at this camera from this frame on.
    feature.RefineRestartedTree(params, frameCounter);

    const void* graph = &d.Frame;
    const uint64_t rgFrame = d.Frame.FrameIndex(); // monotonic, per-graph, stale-safe

    // Draw/producer INSEPARABILITY gate (the entity-deletion device-lost fix). The
    // CBT forward draw consumes the CBT.Update compute pass output, so it may be
    // emitted ONLY into the graph where that global sim ran this frame (or, at rest,
    // would have run). Declare the update once per (graph, rgFrame); if another graph
    // already claimed it this frame (an extra extraction/preview execute a deletion
    // can spin up), THIS graph has no producer -> refuse the draw rather than emit one
    // that reads buffers no pass produced here.
    if (feature.UpdateDeclaredInGraph(graph, rgFrame))
    {
        // Already declared for THIS graph this frame (an earlier view) -> draw.
        DeclareTerrainShadow(d, feature, params);
    }
    else if (feature.ClaimUpdate(graph, rgFrame))
    {
        // Cross-graph ordering tripwire (multi-graph upload/update hazard, PR #506 ledger).
        // CBT.Update samples the heightmap this graph, but the once-per-device-frame upload
        // FLUSH (TerrainUpload) may be claimed by a different graph. An ordering edge reaches
        // only inside one graph — a pass id means nothing in another — so across graphs the
        // flush stays edge-less, with no GPU sync. If that other graph submits after this one,
        // VertexEval reads pre-copy texels while CBTUpdateSystem commits the dirty rect anyway
        // -> a one-shot streamed upload freezes stale. This never fires today (the terrain-owning
        // RenderServices builds one graph per frame, co-locating upload + update, ordered by the
        // edge added below); it is a loud tripwire for a future change that splits them.
        // Warn-once, non-fatal: surfacing the assumption beats a silent stale frame.
        if (auto* terrainFeature = rs.GetFeature<TerrainECS::TerrainRenderFeature>())
        {
            if (terrainFeature->HeightmapUploadClaimedInOtherGraph(rgFrame, graph))
            {
                static bool sWarned = false;
                if (!sWarned)
                {
                    sWarned = true;
                    Logger::Log::Error(
                        "CBT.Update claimed in a different render graph than the terrain heightmap "
                        "upload flush this frame; the edge-less upload has no cross-graph ordering, "
                        "so streamed height edits can freeze stale. The single-graph-per-frame "
                        "assumption is broken — co-locate the upload flush with CBT.Update or add a "
                        "cross-graph read edge.");
                }
            }
        }

        // The views this update culls for: this view, the other views of this graph that draw the
        // terrain, and the views derived from them (an ocean mirror). The table is in the params, so a
        // changed table makes the update below run.
        feature.BuildCullViewTable(rs, d.View.id, d.DeclaredViews(), params);

        // At rest (CBTRenderFeature::IsUpdateAtRest): the inputs match the last update's and the
        // updates since they changed split and merged nothing, so the buffers the last update
        // wrote hold this frame's tree. Declare nothing and draw from them. The frame counter and
        // this frame's params ring slot advanced above, which is what the draw reads.
        feature.ConsumeUpdateActivity();
        DeclareTerrainShadow(d, feature, params);
        if (feature.IsUpdateAtRest(params))
        {
            EmitCbtForwardDraw(d, feature, m_Capture);
            return;
        }

        // Full evaluations and selected page revisions stay pending until this update submits.
        CBTTerrain::CBTClassifyDesc classify = feature.GetClassify();
        const uint64_t fullEvaluationTicket = feature.PendingForceVertexEval();
        bool fullEvaluation = fullEvaluationTicket != 0u;
        if (!fullEvaluation && feature.HasUnconsumedHeightPages())
            fullEvaluation = !feature.ApplyHeightPageDirtyRegion(classify);
        classify.GateVertexEval = fullEvaluation ? 0u : 1u;
        classify.Settle = feature.RestSettle();
        classify.Census = feature.ConsumePoolCensusRequest() ? 1u : 0u;
        // Forward the bound heightmap so the update pass declares its read edge on
        // the texture VertexEval samples (plan §8 C5 — live-edit region uploads).
        const CBTTerrain::CBTActivitySlot activitySlot =
            feature.BeginUpdateActivityReadback(d.Frame, classify.GateVertexEval == 0u);
        const CBTTerrain::CBTUpdateOutputs updateOut = CBTTerrain::CBTUpdateNode::DeclareUpdatePass(
            d.Frame, feature.GetInstance(), classify, params, frameCounter,
            feature.GetBoundHeightmap(), activitySlot, feature.BuildUpdateSubmittedCallback(fullEvaluationTicket));

        // Paged copies are graph-visible. Other bindless height uploads need an explicit edge.
        constexpr float kPagedHeightSourceMode = 2.0f;
        if (auto* terrainFeature = rs.GetFeature<TerrainECS::TerrainRenderFeature>();
            terrainFeature != nullptr && params.AtlasParams1[2] != kPagedHeightSourceMode)
        {
            const Rendering::RenderGraph::RGPassId uploadPass =
                terrainFeature->GetHeightmapUploadPassRG(rgFrame, graph);
            if (uploadPass != Rendering::RenderGraph::kInvalidId && updateOut.Update.IsValid())
                d.Frame.AddOrderingEdge(Rendering::RenderGraph::RGPass{uploadPass},
                                        updateOut.Update);
        }

        // GE_CBT_VALIDATE: log the Validate kernel's error counters (CBTValidationReadback).
        static const bool kCbtValidateDbg = std::getenv("GE_CBT_VALIDATE") != nullptr;
        if (kCbtValidateDbg)
            feature.GetValidationReadback().Tick(d.Frame, device, feature.GetInstance());

        // Falsifiable edit trace (GE_CBT_EDIT_DEBUG): log ONCE per edit frame, at the
        // point the update is recorded WITH a non-empty dirty rect. The C1 mirage
        // (ConsumeDirtyRegion always early-returning) produced an empty rect, so this
        // line would never fire on an edit; a real edit that reaches the GPU update
        // fires it. Idle frames (empty rect) stay silent. Rect only — a per-frame
        // MODIFIED-count readback would block the declare on a GPU submission mid-graph.
        static const bool kCbtEditDebug = std::getenv("GE_CBT_EDIT_DEBUG") != nullptr;
        if (kCbtEditDebug)
        {
            const CBTTerrain::CBTClassifyDesc& c = classify;
            if (c.TexelCells.HasArea())
                Logger::Log::Info("CBT.Edit texels=({},{},{},{})", c.TexelCells.Bounds().X, c.TexelCells.Bounds().Y,
                                  c.TexelCells.Bounds().Right(), c.TexelCells.Bounds().Bottom());
            if (c.PageCells.HasArea())
                Logger::Log::Info("CBT.Edit pages=({},{},{},{})", c.PageCells.Bounds().X, c.PageCells.Bounds().Y,
                                  c.PageCells.Bounds().Right(), c.PageCells.Bounds().Bottom());
            // The sphere names the cube face each face-local rect lies on.
            for (uint32_t i = 0; i < c.SphereDirty.Count; ++i)
            {
                const CBTTerrain::SphereFaceUVRect& r = c.SphereDirty.Rects[i];
                Logger::Log::Info("CBT.Edit face={} rect=({},{},{},{})", r.Face, r.MinU, r.MinV, r.MaxU, r.MaxV);
            }
        }
    }
    else
    {
        return; // the update ran in a DIFFERENT graph this frame — no producer here.
    }

    EmitCbtForwardDraw(d, feature, m_Capture);
}

} // namespace GameEngine::CBTTerrainECS
