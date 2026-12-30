#include "Rendering/Passes/StencilPortalPass.h"

#include "Platform/Environment.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Rendering
{
namespace
{

using Mathematics::Matrix4x4;
using Mathematics::Vector3;
using Mathematics::Vector4;

Matrix4x4 PortalToWorld(const PortalFrame& f)
{
    Matrix4x4 m = Matrix4x4::Identity();
    glm::mat4& g = m.GetGLM();
    const Vector3 r = f.Right.Normalize();
    const Vector3 u = f.Up.Normalize();
    const Vector3 fwd = f.Forward.Normalize();
    g[0] = glm::vec4(r.x, r.y, r.z, 0.0f);
    g[1] = glm::vec4(u.x, u.y, u.z, 0.0f);
    g[2] = glm::vec4(fwd.x, fwd.y, fwd.z, 0.0f);
    g[3] = glm::vec4(f.Position.x, f.Position.y, f.Position.z, 1.0f);
    return m;
}

float SignNonZero(float x) noexcept
{
    return x > 0.0f ? 1.0f : (x < 0.0f ? -1.0f : 0.0f);
}

} // namespace

Matrix4x4 ComputePortalTeleportTransform(const PortalFrame& source, const PortalFrame& destination)
{
    const Matrix4x4 srcWorld = PortalToWorld(source);
    const Matrix4x4 dstWorld = PortalToWorld(destination);
    Matrix4x4 flipY = Matrix4x4::Identity();
    flipY.GetGLM()[0][0] = -1.0f;
    flipY.GetGLM()[2][2] = -1.0f;
    return Matrix4x4(dstWorld.GetGLM() * flipY.GetGLM() * glm::inverse(srcWorld.GetGLM()));
}

void TeleportPointAndDirection(
    const PortalFrame& source,
    const PortalFrame& destination,
    const Vector3& inPoint,
    const Vector3& inDirection,
    Vector3& outPoint,
    Vector3& outDirection)
{
    const Matrix4x4 xform = ComputePortalTeleportTransform(source, destination);
    outPoint = xform.TransformPoint(inPoint);
    const Vector4 dirH = xform.Transform(Vector4(inDirection.x, inDirection.y, inDirection.z, 0.0f));
    outDirection = Vector3(dirH.x, dirH.y, dirH.z).Normalize();
}

Matrix4x4 ComputeLinkedPortalView(
    const Matrix4x4& viewerView,
    const PortalFrame& source,
    const PortalFrame& destination)
{
    const glm::mat4 cameraWorld = glm::inverse(viewerView.GetGLM());
    const glm::mat4 teleport = ComputePortalTeleportTransform(source, destination).GetGLM();
    const glm::mat4 virtualCamWorld = teleport * cameraWorld;
    return Matrix4x4(glm::inverse(virtualCamWorld));
}

Matrix4x4 ApplyObliqueNearPlaneClip(
    const Matrix4x4& projection,
    const Vector4& clipPlaneViewSpace,
    bool reverseZ)
{
    // Standard Lengyel oblique view-frustum near-plane projection modification.
    Matrix4x4 result = projection;
    glm::mat4& proj = result.GetGLM();
    const glm::vec4 clipPlane(clipPlaneViewSpace.x, clipPlaneViewSpace.y, clipPlaneViewSpace.z, clipPlaneViewSpace.w);

    const glm::vec4 corner(
        (SignNonZero(clipPlane.x) + proj[2][0]) / proj[0][0],
        (SignNonZero(clipPlane.y) + proj[2][1]) / proj[1][1],
        -1.0f,
        (1.0f + proj[2][2]) / proj[3][2]);

    const float denom = glm::dot(clipPlane, corner);
    if (std::abs(denom) <= 1e-6f)
    {
        return projection;
    }

    const glm::vec4 scaled = clipPlane * (1.0f / denom);
    const glm::vec4 row3(proj[0][3], proj[1][3], proj[2][3], proj[3][3]);
    // For reverse-Z ([0,1] depth where near = 1), subtract from row3 so clipPlane maps to w_clip.
    // For standard-Z ([0,1] depth where near = 0), set row2 directly to scaled clipPlane.
    const glm::vec4 newRow2 = reverseZ ? (row3 + scaled) : scaled;
    proj[0][2] = newRow2.x;
    proj[1][2] = newRow2.y;
    proj[2][2] = newRow2.z;
    proj[3][2] = newRow2.w;
    return result;
}

std::vector<PortalPassStep> BuildStencilPortalPlan(
    std::span<const uint32_t> visiblePortalIds,
    uint32_t maxRecursionDepth)
{
    std::vector<PortalPassStep> steps;
    if (visiblePortalIds.empty() || maxRecursionDepth == 0u)
    {
        return steps;
    }

    steps.reserve(visiblePortalIds.size() * 4u);
    for (uint32_t portalId : visiblePortalIds)
    {
        steps.push_back(PortalPassStep{portalId, 1u, 1u, PortalStencilOp::WriteStencilIncrement});
        steps.push_back(PortalPassStep{portalId, 1u, 1u, PortalStencilOp::ClearPortalDepth});
        steps.push_back(PortalPassStep{portalId, 1u, 1u, PortalStencilOp::RenderInterior});
        steps.push_back(PortalPassStep{portalId, 0u, 0u, PortalStencilOp::RestoreStencilDecrement});
    }
    return steps;
}

PortalVisibilityTracker::PortalVisibilityTracker(uint32_t consecutiveZeroThreshold)
    : m_ConsecutiveZeroThreshold(std::max(1u, consecutiveZeroThreshold)),
      m_Enabled(Platform::EnvironmentSwitchEnabled("GE_PORTAL_OCCLUSION", true))
{
}

bool PortalVisibilityTracker::ShouldRenderPortalFarSide(uint32_t portalId) const noexcept
{
    if (!m_Enabled)
        return true;
    const auto it = m_States.find(portalId);
    if (it == m_States.end())
        return true;
    return !it->second.Occluded;
}

void PortalVisibilityTracker::SubmitQueryResult(uint32_t portalId, uint64_t frameIndex, uint64_t passedSamples)
{
    PortalQueryState& state = m_States[portalId];
    state.LastUpdatedFrame = frameIndex;
    if (passedSamples > 0u)
    {
        state.ConsecutiveZeroSamples = 0u;
        state.Occluded = false;
    }
    else
    {
        ++state.ConsecutiveZeroSamples;
        if (state.ConsecutiveZeroSamples >= m_ConsecutiveZeroThreshold)
        {
            state.Occluded = true;
        }
    }
}

void PortalVisibilityTracker::PruneStalePortals(uint64_t currentFrame, uint64_t maxAgeFrames)
{
    for (auto it = m_States.begin(); it != m_States.end();)
    {
        if (currentFrame > it->second.LastUpdatedFrame &&
            (currentFrame - it->second.LastUpdatedFrame) > maxAgeFrames)
        {
            it = m_States.erase(it);
        }
        else
        {
            ++it;
        }
    }
}

} // namespace GameEngine::Rendering
