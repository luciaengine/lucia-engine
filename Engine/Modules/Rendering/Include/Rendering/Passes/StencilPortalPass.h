#pragma once

#include "Mathematics/Matrix4x4.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/Vector4.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <unordered_map>
#include <vector>

namespace GameEngine::Rendering
{

struct PortalFrame
{
    Mathematics::Vector3 Position{};
    Mathematics::Vector3 Right{1.0f, 0.0f, 0.0f};
    Mathematics::Vector3 Up{0.0f, 1.0f, 0.0f};
    Mathematics::Vector3 Forward{0.0f, 0.0f, 1.0f};
    float HalfWidth = 1.0f;
    float HalfHeight = 1.5f;
};

/// Build the world-space transform mapping points and directions from @p source
/// onto @p destination with the standard 180-degree doorway facing flip about Up.
Mathematics::Matrix4x4 ComputePortalTeleportTransform(
    const PortalFrame& source,
    const PortalFrame& destination);

/// Teleport a point and direction across a linked portal pair.
void TeleportPointAndDirection(
    const PortalFrame& source,
    const PortalFrame& destination,
    const Mathematics::Vector3& inPoint,
    const Mathematics::Vector3& inDirection,
    Mathematics::Vector3& outPoint,
    Mathematics::Vector3& outDirection);

/// Compute the virtual camera view matrix looking out of @p destination when the
/// viewer camera looks into @p source.
Mathematics::Matrix4x4 ComputeLinkedPortalView(
    const Mathematics::Matrix4x4& viewerView,
    const PortalFrame& source,
    const PortalFrame& destination);

/// Modify a projection matrix's depth row so the near clip plane coincides with
/// @p clipPlaneViewSpace (ax + by + cz + d = 0 in view space).
Mathematics::Matrix4x4 ApplyObliqueNearPlaneClip(
    const Mathematics::Matrix4x4& projection,
    const Mathematics::Vector4& clipPlaneViewSpace,
    bool reverseZ = true);

// ---------------------------------------------------------------------------
// Stencil pass planner
// ---------------------------------------------------------------------------

enum class PortalStencilOp : uint8_t
{
    WriteStencilIncrement = 0,
    ClearPortalDepth,
    RenderInterior,
    RestoreStencilDecrement,
};

struct PortalPassStep
{
    uint32_t PortalId = 0u;
    uint32_t StencilRef = 0u;
    uint32_t DepthLevel = 0u;
    PortalStencilOp Op = PortalStencilOp::WriteStencilIncrement;
};

/// Emit a balanced sequence of stencil increment, depth-clear, interior render,
/// and stencil decrement operations for the visible portal openings.
std::vector<PortalPassStep> BuildStencilPortalPlan(
    std::span<const uint32_t> visiblePortalIds,
    uint32_t maxRecursionDepth = 2u);

// ---------------------------------------------------------------------------
// Async occlusion-query portal visibility tracker
// ---------------------------------------------------------------------------

/// Skips rendering a portal's far-side world after consecutive zero-sample GPU
/// occlusion queries while immediately re-enabling on any non-zero sample.
class PortalVisibilityTracker
{
public:
    explicit PortalVisibilityTracker(uint32_t consecutiveZeroThreshold = 3u);

    void SetOcclusionSkippingEnabled(bool enabled) noexcept { m_Enabled = enabled; }
    bool IsOcclusionSkippingEnabled() const noexcept { return m_Enabled; }

    /// Unknown portals default to visible so doorways never pop blank.
    bool ShouldRenderPortalFarSide(uint32_t portalId) const noexcept;

    void SubmitQueryResult(uint32_t portalId, uint64_t frameIndex, uint64_t passedSamples);
    void PruneStalePortals(uint64_t currentFrame, uint64_t maxAgeFrames);

private:
    struct PortalQueryState
    {
        uint32_t ConsecutiveZeroSamples = 0u;
        uint64_t LastUpdatedFrame = 0u;
        bool Occluded = false;
    };

    uint32_t m_ConsecutiveZeroThreshold = 3u;
    bool m_Enabled = true;
    std::unordered_map<uint32_t, PortalQueryState> m_States;
};

} // namespace GameEngine::Rendering
