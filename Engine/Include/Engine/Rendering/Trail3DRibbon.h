#pragma once

#include "Components/Rendering/Trail3D.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/WorldPosition.h"
#include "Types/Types.h"

#include <cstddef>
#include <deque>
#include <vector>

namespace GameEngine::Engine::Renderer
{

/// One recorded sample along a standalone Trail3D path.
struct Trail3DSample
{
    Mathematics::WorldPosition Position{};
    Mathematics::Vector3 Axis{0.0f, 1.0f, 0.0f}; ///< Captured entity axis (local Y or Z) at record time.
    double Timestamp = 0.0;
    float32 CumulativeDistance = 0.0f;
};

/// One GPU ribbon segment between consecutive trail samples (std430, 96 bytes).
/// Mirrors `Trail3DSegment` in `Shaders/trail3d.vert`.
struct Trail3DSegmentGpu
{
    float32 PosStartWidth[4] = {}; ///< xyz = start position relative to render origin, w = half-width at start
    float32 PosEndWidth[4] = {};   ///< xyz = end position relative to render origin, w = half-width at end
    float32 SideStartU[4] = {};    ///< xyz = unit side vector at start, w = U coordinate at start
    float32 SideEndU[4] = {};      ///< xyz = unit side vector at end, w = U coordinate at end
    float32 ColorStart[4] = {};    ///< linear rgba at start (RGB premultiplied by emissive intensity)
    float32 ColorEnd[4] = {};      ///< linear rgba at end (RGB premultiplied by emissive intensity)
};

static_assert(sizeof(Trail3DSegmentGpu) == 96, "Trail3DSegmentGpu must match std430 layout in trail3d.vert");

/// Per-entity trail sample history with smooth lifetime and length pruning.
class Trail3DHistory
{
  public:
    void Clear();

    /// Records the entity's current world position and ribbon axis at `now`.
    /// Moves the live head smoothly until it separates by `MinSectionLength` from the previous locked point.
    void Record(const Mathematics::WorldPosition& position,
                const Mathematics::Vector3& axis,
                double now,
                const Components::Trail3D& config);

    /// Prunes expired tail samples (by Lifetime or MaxLength), interpolating the tail vertex so fading
    /// and shortening remain smooth without segment popping.
    void Prune(double now, const Components::Trail3D& config);

    std::size_t SampleCount() const { return m_Samples.size(); }
    bool Empty() const { return m_Samples.empty(); }
    const Trail3DSample& Sample(std::size_t index) const { return m_Samples[index]; }
    const std::deque<Trail3DSample>& Samples() const { return m_Samples; }

  private:
    std::deque<Trail3DSample> m_Samples;
};

/// Builds view-space-aligned or axis-aligned GPU ribbon segments from `history`.
/// Appends segments to `outSegments` and outputs the tight render-origin-relative AABB (`outMinRel`, `outMaxRel`).
/// Returns the number of segments appended.
uint32 BuildTrail3DSegments(const Trail3DHistory& history,
                            const Components::Trail3D& config,
                            const Mathematics::WorldPosition& renderOrigin,
                            const Mathematics::Vector3& cameraPosRel,
                            const Mathematics::Vector3& cameraForward,
                            double now,
                            std::vector<Trail3DSegmentGpu>& outSegments,
                            Mathematics::Vector3* outMinRel = nullptr,
                            Mathematics::Vector3* outMaxRel = nullptr);

} // namespace GameEngine::Engine::Renderer
