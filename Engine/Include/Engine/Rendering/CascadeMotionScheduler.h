#pragma once

// CascadeMotionScheduler — round-robin render budget for camera-motion cascade
// shadow updates (GE_SHADOW_MOTION_CAP; ShadowMapRenderFeature defaults the
// cap to 1, env-overridable, 0 = off).
//
// The CascadeShadowCache already classifies WHY a cascade slot would re-render.
// Two of those causes — CameraChanged and CascadeFitChanged — are pure
// camera-motion churn: the retained layer still shows the correct world-space
// shadows, just fit to a slightly older frustum slice. During continuous
// motion all cascades carry a motion cause every frame, and re-rendering all
// of them is the single largest steady-state GPU cost of the shadow pipeline.
//
// This scheduler bounds that cost: given each cascade's update class and its
// content staleness (frames since the retained layer was committed or proven
// byte-identical to the current fit), at most `motionCap` motion-class
// cascades render per frame; the rest are DEFERRED — their passes are not
// declared, the retained (settled) layer stays, and receivers keep sampling
// it through its content-matching fit (the ShadowMapRenderFeature content-fit
// invariant). Selection is nearest-first (cascade 0 has the highest texel
// density and the most visible staleness), with a hard staleness bound: a
// cascade whose content would exceed `maxAge` frames of drift is
// force-rendered, displacing nearer cascades from the budget. If more
// cascades hit the bound than the budget allows, ALL of them render: the
// cap yields to the staleness bound and to a protected near fit pair. With 4
// cascades, cap 2 and maxAge 2 the steady cycle is {0,1}, {0,1}, {2,3}: 2.00
// renders per frame.
//
// Staleness is caller-computed from the content-fit commit stamps (ground
// truth), not from internal counters — a hidden view, a cascade-count regrow,
// or any tracking lapse shows up as large staleness and forces a render
// instead of silently deferring against arbitrarily old content.
//
// Under CascadeMotionSource::CasterDeformation (vegetation sway at a still
// camera) the budget keeps the near cascades fresh, and the slots outside it
// render on top of the budget in deadline order, one per frame where the
// staleness bound allows, so they never all render in one frame: cap 2 /
// maxAge 2 gives {0,1,2}, {0,1,3}, {0,1}; cap 1 / maxAge 3 gives {0,1},
// {0,2}, {0,3}, {0}.
//
// Correctness classes (caster content, contributor, under-draw, physical,
// config, first render, cull-settle) NEVER defer and NEVER consume budget:
// they render immediately, all of them, every frame they occur.
//
// Pure CPU: the only state is per-view instrumentation. The caller
// (ShadowMapRenderFeature) owns cause classification, the enable knobs, and
// applies DeferMask to both the depth cascade and its glass-tint twin so the
// pair stays coherent with the single sampling fit.

#include <array>
#include <cstdint>
#include <unordered_map>

namespace GameEngine
{
namespace Engine::Renderer
{

enum class CascadeCacheDirtyCause : uint8_t;

// What drives a view's Motion-class cascades this frame.
enum class CascadeMotionSource : uint8_t
{
    Camera,            // a Camera or Fit cause on at least one Motion pair
    CasterDeformation, // CasterDeformed is the only motion cause (static camera)
};

// Per-frame update class of one cascade PAIR (depth slot + tint twin).
enum class CascadeUpdateClass : uint8_t
{
    Cached = 0,  // content matches every current input — skips via the cache
    Motion,      // dirty ONLY through motion: the camera (Camera / Fit) or caster vertex
                 // deformation (CasterDeformed) — stale by a bounded drift, deferrable
    Correctness, // any other dirty cause — must render this frame, no budget
};

// Cause → class mapping. Kept as a free function so the correctness-class
// bypass is unit-testable against the full cause enum.
CascadeUpdateClass ClassifyCascadeDirtyCause(CascadeCacheDirtyCause cause);

// Pair classification: a cascade's depth slot and its glass-tint twin defer
// or render as a unit, and BOTH retained layers are sampled through the ONE
// depth-content fit. When the tint family declares (`tintCause` non-null)
// the pair takes the more severe class — and a Motion pair is
// deferral-eligible only when the two families' retained content was
// rasterized under the SAME fit (`contentFitsLockstep`: byte-equal
// content-fit LightVPs). A transmission-visibility gap desyncs them (tint
// declares bail while depth keeps rendering), and the depth family's fresh
// content stamp then says nothing about the tint layer's age — the maxAge
// bound would not hold for it. A desynced Motion pair therefore promotes to
// Correctness and renders both families this frame. Cached pairs are exempt:
// both records byte-equal the same current inputs, which implies lockstep by
// construction.
CascadeUpdateClass ClassifyCascadePair(CascadeCacheDirtyCause depthCause,
                                       const CascadeCacheDirtyCause* tintCause,
                                       bool contentFitsLockstep);

// True when a Motion pair moves with the camera: CameraChanged or
// CascadeFitChanged on the depth slot or on the tint twin (`tintCause`
// non-null). One such pair makes the view's source CascadeMotionSource::Camera.
bool IsCameraMotionPair(CascadeUpdateClass pairClass, CascadeCacheDirtyCause depthCause,
                        const CascadeCacheDirtyCause* tintCause);

/// The round-robin budget of one view's frame (CascadeMotionScheduler::PlanFrame).
struct CascadeMotionBudget
{
    uint32_t Cap = 0;    // motion-class renders per frame; 0 = no deferral
    uint32_t MaxAge = 0; // frames a deferred cascade may hold its content
};

/// The budget of a view whose sun takes its visibility from virtual shadow pages. Its cascades
/// are only the fallback, so at most 1 motion render per frame and up to 3 frames of drift.
/// A disabled budget (cap 0) stays disabled.
CascadeMotionBudget FallbackCascadeMotionBudget(CascadeMotionBudget configured);

/// Bitmask deferring all settled Motion-class cascades (those already holding committed content)
/// while leaving kStalenessUnknown, Cached, and Correctness cascades active.
uint32_t DeferSettledMotionCascades(uint32_t numCascades,
                                    const std::array<CascadeUpdateClass, 4>& classes,
                                    const std::array<uint64_t, 4>& staleness);

/// Rebases `staleness` by subtracting frames deferred while virtual shadows stayed resident,
/// keeping unknown staleness untouched so fallback scheduling resumes without a multi-cascade spike.
void RebaseDeformationStaleness(uint32_t numCascades,
                                const std::array<uint64_t, 4>& residentDeferFrames,
                                std::array<uint64_t, 4>& staleness);

class CascadeMotionScheduler
{
  public:
    static constexpr uint32_t kMaxCascades = 4;
    // Staleness for a slot with no committed content — never deferrable.
    static constexpr uint64_t kStalenessUnknown = ~0ull;

    struct FramePlan
    {
        // Bit c set => cascade c's depth + tint passes must NOT be declared
        // this frame; the retained layer is kept and sampled via its content
        // fit. Never set for Cached or Correctness classes.
        uint32_t DeferMask = 0;
    };

    // Plan one view's frame. `staleness[c]` = declaring frame index minus the
    // frame the retained content was last rendered OR last proven
    // byte-identical to the current fit (a Cached skip refreshes the stamp) —
    // i.e. how many frames of camera-motion drift receivers sample if the
    // slot defers this frame. Deferral requires staleness <= maxAge;
    // `motionCap` == 0 disables deferral entirely. `source` selects whether a
    // forced render takes budget (Camera) or goes on top of it
    // (CasterDeformation). A one-slot camera budget keeps the fitted cascades
    // named by protectedFitMask together.
    FramePlan PlanFrame(uint32_t viewId, uint32_t numCascades,
                        const std::array<CascadeUpdateClass, kMaxCascades>& classes,
                        const std::array<uint64_t, kMaxCascades>& staleness,
                        uint32_t motionCap, uint32_t maxAge, CascadeMotionSource source,
                        uint32_t protectedFitMask = 0u);

    /// Erases a released view's stats.
    void ReleaseView(uint32_t viewId);
    void Reset();

    struct Stats
    {
        uint64_t Deferred = 0;        // slot-frames deferred
        uint64_t ForcedByAge = 0;     // renders forced by the staleness bound
        uint64_t ForcedBeyondCap = 0; // renders past the budget for age or fit
    };
    // Per-view aggregate. Returns a zero Stats for an unknown view.
    const Stats& GetStats(uint32_t viewId) const;

  private:
    std::unordered_map<uint32_t, Stats> m_Views;
};

} // namespace Engine::Renderer
} // namespace GameEngine
