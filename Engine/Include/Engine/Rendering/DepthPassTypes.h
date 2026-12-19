#pragma once

// Shared depth/shadow pass declaration types. Promoted out of the RenderServices
// private nested scope so ShadowMapRenderFeature can build the params for a
// shadow pass and hand them to the free RecordDepthOnlyPass (DepthDrawRecorder)
// executor. Kept in its own header (not FeatureDeclareContext.h) so the ctx
// header stays light — this one drags in ResolvedPassResources + SlicePhase.

#include "Engine/Rendering/DrawCommandProducer.h" // DepthPassType
#include "Engine/Rendering/PassBindingContext.h"  // ResolvedPassResources
#include "Mathematics/RectInt.h"
#include "Rendering/Camera/CameraTypes.h"                 // ViewId
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/Core/GPUDrawStreamBuilder.h"    // GPUDrawStreamBuilder::SlicePhase

#include <cstdint>
#include <optional>

namespace GameEngine
{
namespace Engine::Renderer
{

// Which forward heads a camera prepass (DepthPassType::Prepass, phase A) draws.
enum class PrepassHeads : uint8_t
{
    // The camera prepass: the entity batches and the ForwardDrawDepth::Prepass heads, plus the
    // PrepassNonOccluding heads when no non-occluding prepass was declared for the view.
    Occluding,
    // The non-occluding prepass after DepthResolve: the PrepassNonOccluding heads alone.
    NonOccluding,
    // The late non-occluding prepass declared in WorldRenderNode after EmitFrameForwardCommandsForView
    // (packed forest draws that depend on View.ForestOcclusionHZB): LateNonOccludingPrepassHeads alone.
    LateNonOccluding,
};

inline constexpr Rendering::TextureFormat kCascadeShadowDepthFormat = Rendering::TextureFormat::D32_FLOAT;

enum class CascadeCasters : uint8_t
{
    All,
    Rigid,
    Skinned,
};

// RenderGraph depth-only pass params. All declaration-time:
// Cam is an upload-ring {buffer, offset} written at declaration; the
// resolved table arrives PRE-BUILT (Cam-patched + contributor overrides
// applied — the old path patched pass.PassResources after BeginPass).
// Keyword narrowing runs during preparation after every declaration: the world arm writes
// PerViewResources::WorldPassKeywords during declaration, AFTER the depth
// arms ran in recording order, and the recorded value is reset on every
// pipeline build — narrowing at declaration would miss Instanced for one
// frame per pipeline (re)load.
// Entity heads take kEntityDepthPassKeywords (DepthDrawRecorder.h): the pass
// reads no world-pass keywords from the view.
struct DepthOnlyPassParamsRG
{
    Rendering::ViewId ViewId{};
    uint32_t ViewportX = 0;
    uint32_t ViewportY = 0;
    uint32_t ViewportWidth = 0;
    uint32_t ViewportHeight = 0;
    // Restrict rasterization only. The viewport and attachment clear stay full size.
    std::optional<Mathematics::RectInt> Scissor;
    bool DepthBiasEnable = false;
    // Pancaking. Casters nearer the light than the shadow camera's near plane
    // rasterize CLAMPED to the near depth instead of being clipped away, so the
    // near plane bounds the depth encode without deciding which occluders exist.
    // Directional cascades only: a directional light's caster ray is infinite,
    // so its near plane is arbitrary, while a spot/point light's near plane is a
    // real bound (nothing can sit behind the light).
    bool DepthClampEnable = false;
    // 0 = inherit from render pass, 1 = single-sample (shadows).
    uint32_t RasterizationSamples = 0;
    DepthPassType PassType = DepthPassType::Prepass;
    uint32_t CascadeIndex = 0;
    // The pass's slice within its type, below 1 << 16: a cascade, a point light's (slot, face) layer,
    // an area or spot pass's cull slot. With PassType it keys the per-pass descriptor set
    // (DepthPassInstanceIndex), so two passes of one type in one view with different cameras differ here.
    uint32_t SliceIndex = 0;
    // Physical page within a virtual atlas; absent for conventional depth passes.
    std::optional<uint32_t> VirtualPageTile;
    // The caster slice a virtual page draws from: its own page slice when it renders, the
    // view's all-caster slice when it only proves a resident page.
    uint8_t VirtualCasterSlice = 0;
    Rendering::RenderGraph::RGFrameStamp VirtualFrame;
    Rendering::RenderGraph::RGBuffer VirtualCasterOrdering;
    CascadeCasters Casters = CascadeCasters::All;
    // Culling generation this pass consumes ranges from. Phase A is the
    // frame's first generation (the only one for frustum-only views); the
    // HZB recover prepass (design §5-A4) consumes phase B. Selects the
    // SlicePhase at the FindBatchDrawRange lookup so the recover pass reads
    // its own scatter generation, never phase A's.
    Rendering::GPUDrawStreamBuilder::SlicePhase Phase =
        Rendering::GPUDrawStreamBuilder::SlicePhase::A;
    // Camera prepass only (PassType Prepass, phase A); every other pass ignores it.
    PrepassHeads Heads = PrepassHeads::Occluding;
    // A kept cascade only: draw the records of this caster class (ClassSegments). Unset draws
    // Segments(), the draw list of every other pass.
    std::optional<Rendering::GPUDrawStreamBuilder::CasterClass> DrawnCasterClass;
    ResolvedPassResources Resources;
};

} // namespace Engine::Renderer
} // namespace GameEngine
