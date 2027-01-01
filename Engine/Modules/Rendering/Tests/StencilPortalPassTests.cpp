#include "Rendering/Passes/StencilPortalPass.h"

#include <gtest/gtest.h>

#include <cmath>

namespace GameEngine::Rendering
{
namespace
{

using Mathematics::Matrix4x4;
using Mathematics::Vector3;
using Mathematics::Vector4;

TEST(StencilPortalPass, TeleportAndLinkedViewPreservePortalPairing)
{
    const PortalFrame src{Vector3(0.0f, 1.5f, -3.0f), Vector3(1, 0, 0), Vector3(0, 1, 0), Vector3(0, 0, 1), 1.0f, 1.5f};
    const PortalFrame dst{Vector3(10.0f, 2.0f, 4.0f), Vector3(1, 0, 0), Vector3(0, 1, 0), Vector3(0, 0, -1), 1.0f, 1.5f};

    Vector3 outPos{};
    Vector3 outDir{};
    TeleportPointAndDirection(src, dst, src.Position, src.Forward, outPos, outDir);
    EXPECT_NEAR(outPos.x, dst.Position.x, 1e-4f);
    EXPECT_NEAR(outPos.y, dst.Position.y, 1e-4f);
    EXPECT_NEAR(outPos.z, dst.Position.z, 1e-4f);
    EXPECT_NEAR(Vector3::Dot(outDir, dst.Forward * -1.0f), 1.0f, 1e-4f);

    // Round-trip back through dst -> src returns original point and direction.
    Vector3 roundPos{};
    Vector3 roundDir{};
    TeleportPointAndDirection(dst, src, outPos, outDir, roundPos, roundDir);
    EXPECT_NEAR((roundPos - src.Position).Length(), 0.0f, 1e-4f);
    EXPECT_NEAR(Vector3::Dot(roundDir, src.Forward), 1.0f, 1e-4f);

    const Matrix4x4 viewerView = Matrix4x4::LookAt(Vector3(0.0f, 1.5f, 0.0f), src.Position, Vector3(0, 1, 0));
    const Matrix4x4 linkedView = ComputeLinkedPortalView(viewerView, src, dst);
    const glm::vec4 camWorldPos = glm::inverse(linkedView.GetGLM())[3];
    EXPECT_TRUE(std::isfinite(camWorldPos.x) && std::isfinite(camWorldPos.y) && std::isfinite(camWorldPos.z));
    EXPECT_NEAR(camWorldPos.x, 10.0f, 1e-3f);
    EXPECT_NEAR(camWorldPos.y, 2.0f, 1e-3f);
}

TEST(StencilPortalPass, ObliqueNearPlaneMapsPortalPlaneToNearDepth)
{
    const Matrix4x4 proj = Matrix4x4::PerspectiveReverseZ(1.0f, 16.0f / 9.0f, 0.1f, 100.0f);
    const Vector4 clipPlane(0.0f, 0.0f, 1.0f, 5.0f); // z = -5 in view space
    const Matrix4x4 oblique = ApplyObliqueNearPlaneClip(proj, clipPlane, /*reverseZ=*/false);
    const Vector4 pOnPlane = oblique.Transform(Vector4(0.0f, 0.0f, -5.0f, 1.0f));
    EXPECT_NEAR(pOnPlane.z / pOnPlane.w, 0.0f, 1e-4f);

    const Matrix4x4 obliqueRev = ApplyObliqueNearPlaneClip(proj, clipPlane, /*reverseZ=*/true);
    const Vector4 pOnPlaneRev = obliqueRev.Transform(Vector4(0.0f, 0.0f, -5.0f, 1.0f));
    EXPECT_NEAR(pOnPlaneRev.z / pOnPlaneRev.w, 1.0f, 1e-4f);
}

TEST(StencilPortalPass, StencilPlanBalancesIncrementsAndDecrements)
{
    const uint32_t portals[] = {10u, 20u};
    const std::vector<PortalPassStep> plan = BuildStencilPortalPlan(portals, 2u);
    ASSERT_EQ(plan.size(), 8u);
    int balance = 0;
    for (const PortalPassStep& step : plan)
    {
        if (step.Op == PortalStencilOp::WriteStencilIncrement)
            ++balance;
        if (step.Op == PortalStencilOp::RestoreStencilDecrement)
            --balance;
    }
    EXPECT_EQ(balance, 0);
}

TEST(StencilPortalPass, OcclusionTrackerRequiresThresholdAndRecoversImmediately)
{
    PortalVisibilityTracker tracker(3u);
    tracker.SetOcclusionSkippingEnabled(true);
    EXPECT_TRUE(tracker.ShouldRenderPortalFarSide(42u));

    tracker.SubmitQueryResult(42u, 1u, 0u);
    tracker.SubmitQueryResult(42u, 2u, 0u);
    EXPECT_TRUE(tracker.ShouldRenderPortalFarSide(42u));

    tracker.SubmitQueryResult(42u, 3u, 0u);
    EXPECT_FALSE(tracker.ShouldRenderPortalFarSide(42u));

    tracker.SetOcclusionSkippingEnabled(false);
    EXPECT_TRUE(tracker.ShouldRenderPortalFarSide(42u));

    tracker.SetOcclusionSkippingEnabled(true);
    EXPECT_FALSE(tracker.ShouldRenderPortalFarSide(42u));

    tracker.SubmitQueryResult(42u, 4u, 12u);
    EXPECT_TRUE(tracker.ShouldRenderPortalFarSide(42u));

    tracker.PruneStalePortals(100u, 10u);
    EXPECT_TRUE(tracker.ShouldRenderPortalFarSide(42u));
}

} // namespace
} // namespace GameEngine::Rendering
