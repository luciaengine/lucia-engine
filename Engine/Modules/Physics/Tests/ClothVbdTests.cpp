#include "Physics/ClothCollision.h"
#include "Physics/ClothVbdSolver.h"

#include <gtest/gtest.h>

#include <cmath>
#include <limits>
#include <vector>

using namespace GameEngine::Physics;

namespace
{

constexpr float32 kPi = 3.14159265358979323846f;

bool AllFinite(const std::vector<Vector3>& points)
{
    for (const Vector3& p : points)
    {
        if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z))
            return false;
    }
    return true;
}

} // namespace

TEST(ClothVbdTests, Symmetric3x3SolverMatchesKnownSolution)
{
    const float32 a[3][3] = {
        {4.0f, 1.0f, 0.5f},
        {1.0f, 5.0f, 1.5f},
        {0.5f, 1.5f, 6.0f}
    };
    const float32 expected[3] = {1.25f, -0.75f, 2.5f};
    const float32 b[3] = {
        a[0][0] * expected[0] + a[0][1] * expected[1] + a[0][2] * expected[2],
        a[1][0] * expected[0] + a[1][1] * expected[1] + a[1][2] * expected[2],
        a[2][0] * expected[0] + a[2][1] * expected[1] + a[2][2] * expected[2]
    };

    float32 x[3]{};
    ASSERT_TRUE(SolveSymmetric3x3(a, b, x));
    EXPECT_NEAR(x[0], expected[0], 1.0e-5f);
    EXPECT_NEAR(x[1], expected[1], 1.0e-5f);
    EXPECT_NEAR(x[2], expected[2], 1.0e-5f);
}

TEST(ClothVbdTests, GraphColoringProducesConflictFreeBatches)
{
    ClothVbdSettings settings{};
    settings.Cols = 7u;
    settings.Rows = 6u;
    ClothVbdSolver solver;
    solver.InitializeGrid(settings);
    for (uint32 c = 0; c < settings.Cols; ++c)
        solver.PinVertex(c, true);

    const ClothVbdColoring& coloring = solver.GetColoring();
    ASSERT_FALSE(coloring.Batches.empty());

    uint32 freeCovered = 0u;
    for (const auto& batch : coloring.Batches)
        freeCovered += static_cast<uint32>(batch.size());
    EXPECT_EQ(freeCovered, settings.Cols * (settings.Rows - 1u));

    // Verify no spring connects two free vertices sharing the same color.
    for (const ClothVbdSpring& spring : solver.GetSprings())
    {
        if (solver.IsVertexPinned(spring.VertexA) || solver.IsVertexPinned(spring.VertexB))
            continue;
        EXPECT_NE(coloring.VertexColors[spring.VertexA], coloring.VertexColors[spring.VertexB]);
    }
}

TEST(ClothVbdTests, OffsetBarrierIsC2SmoothAndConvexInsideRadius)
{
    const float32 radius = 0.05f;
    const float32 stiffness = 200.0f;

    const ClothBarrierEvaluation outside = EvaluateOffsetBarrier(radius, radius, stiffness);
    EXPECT_EQ(outside.Energy, 0.0f);
    EXPECT_EQ(outside.FirstDerivative, 0.0f);
    EXPECT_EQ(outside.SecondDerivative, 0.0f);

    const ClothBarrierEvaluation farOutside = EvaluateOffsetBarrier(radius * 2.0f, radius, stiffness);
    EXPECT_EQ(farOutside.Energy, 0.0f);

    const ClothBarrierEvaluation nearBoundary = EvaluateOffsetBarrier(radius * 0.999f, radius, stiffness);
    EXPECT_GT(nearBoundary.Energy, 0.0f);
    EXPECT_LT(nearBoundary.Energy, 1.0e-3f);
    EXPECT_LT(nearBoundary.FirstDerivative, 0.0f);
    EXPECT_GT(nearBoundary.SecondDerivative, 0.0f);

    const ClothBarrierEvaluation mid = EvaluateOffsetBarrier(radius * 0.5f, radius, stiffness);
    const ClothBarrierEvaluation close = EvaluateOffsetBarrier(radius * 0.2f, radius, stiffness);
    EXPECT_GT(close.Energy, mid.Energy);
    EXPECT_GT(mid.Energy, nearBoundary.Energy);
    EXPECT_LT(close.FirstDerivative, mid.FirstDerivative);
    EXPECT_GT(close.SecondDerivative, mid.SecondDerivative);

    // Numerical derivative check at d = 0.5 * r.
    const float32 d = radius * 0.5f;
    const float32 eps = 1.0e-4f;
    const ClothBarrierEvaluation plus = EvaluateOffsetBarrier(d + eps, radius, stiffness);
    const ClothBarrierEvaluation minus = EvaluateOffsetBarrier(d - eps, radius, stiffness);
    const float32 fdFirst = (plus.Energy - minus.Energy) / (2.0f * eps);
    const float32 fdSecond = (plus.FirstDerivative - minus.FirstDerivative) / (2.0f * eps);
    EXPECT_NEAR(mid.FirstDerivative, fdFirst, std::abs(mid.FirstDerivative) * 2.0e-3f);
    EXPECT_NEAR(mid.SecondDerivative, fdSecond, std::abs(mid.SecondDerivative) * 5.0e-3f);
}

TEST(ClothVbdTests, ContactDetectionFindsVertexTriangleAndEdgeEdgePairs)
{
    // Two parallel triangles separated by 0.02 along Y.
    const std::vector<Vector3> positions = {
        {0.0f, 0.0f, 0.0f},
        {1.0f, 0.0f, 0.0f},
        {0.0f, 0.0f, 1.0f},
        {0.2f, 0.02f, 0.2f},
        {1.2f, 0.02f, 0.2f},
        {0.2f, 0.02f, 1.2f}
    };
    const std::vector<uint32> indices = {0u, 1u, 2u, 3u, 4u, 5u};

    std::vector<ClothContactPair> pairs;
    uint32 vtCount = 0u;
    uint32 eeCount = 0u;
    DetectOffsetContactPairs(positions, indices, 0.05f, pairs, &vtCount, &eeCount);

    EXPECT_GT(vtCount, 0u);
    EXPECT_GT(eeCount, 0u);
    EXPECT_EQ(pairs.size(), static_cast<size_t>(vtCount + eeCount));

    for (const ClothContactPair& pair : pairs)
    {
        EXPECT_LT(pair.Distance, 0.05f);
        EXPECT_NEAR(pair.Normal.Length(), 1.0f, 1.0e-4f);
        const float32 weightSum = pair.Weights[0] + pair.Weights[1] + pair.Weights[2] + pair.Weights[3];
        EXPECT_NEAR(weightSum, 0.0f, 1.0e-4f);
    }

    const float32 ballRadius = ComputeMotionBallRadius(0.02f, 0.4f, 0.0f);
    EXPECT_NEAR(ballRadius, 0.008f, 1.0e-6f);
}

TEST(ClothVbdTests, SolverReducesEnergyAndKeepsPinnedVerticesFixed)
{
    ClothVbdSettings settings{};
    settings.Cols = 6u;
    settings.Rows = 6u;
    settings.Width = 1.0f;
    settings.Height = 1.0f;
    settings.Substeps = 2u;
    settings.IterationsPerSubstep = 10u;
    settings.RayleighDamping = 0.02f;
    settings.ContactRadius = 0.02f;

    ClothVbdSolver solver;
    solver.InitializeGrid(settings, Vector3{0.0f, 1.0f, 0.0f});
    solver.PinVertex(0u, true);
    solver.PinVertex(settings.Cols - 1u, true);

    const Vector3 pinLeft = solver.GetPositions()[0u];
    const Vector3 pinRight = solver.GetPositions()[settings.Cols - 1u];

    const Vector3 gravity{0.0f, -9.81f, 0.0f};
    for (int frame = 0; frame < 15; ++frame)
        solver.Step(1.0f / 60.0f, gravity);

    const ClothVbdTelemetry& telemetry = solver.GetLastTelemetry();
    EXPECT_TRUE(AllFinite(solver.GetPositions()));
    EXPECT_LE(telemetry.FinalEnergy, telemetry.InitialEnergy + 1.0e-3f);
    EXPECT_GT(telemetry.ColorBatchCount, 0u);
    EXPECT_EQ(telemetry.TotalIterations, settings.Substeps * settings.IterationsPerSubstep);

    // Pinned corners stay exact.
    const Vector3 leftAfter = solver.GetPositions()[0u];
    const Vector3 rightAfter = solver.GetPositions()[settings.Cols - 1u];
    EXPECT_NEAR((leftAfter - pinLeft).Length(), 0.0f, 1.0e-6f);
    EXPECT_NEAR((rightAfter - pinRight).Length(), 0.0f, 1.0e-6f);

    // Free bottom row drops under gravity.
    const uint32 bottomIdx = (settings.Rows - 1u) * settings.Cols;
    EXPECT_LT(solver.GetPositions()[bottomIdx].y, 0.0f);
}

TEST(ClothVbdTests, LaggedRayleighDampingReducesOscillation)
{
    auto runFinalSpeed = [](float32 damping) -> float32 {
        ClothVbdSettings settings{};
        settings.Cols = 4u;
        settings.Rows = 4u;
        settings.StretchStiffness = 500.0f;
        settings.RayleighDamping = damping;
        settings.Substeps = 2u;
        settings.IterationsPerSubstep = 8u;
        settings.EnableGeometricContact = false;

        ClothVbdSolver solver;
        solver.InitializeGrid(settings);
        for (uint32 c = 0; c < settings.Cols; ++c)
            solver.PinVertex(c, true);

        const Vector3 gravity{0.0f, -9.81f, 0.0f};
        for (int frame = 0; frame < 30; ++frame)
            solver.Step(1.0f / 60.0f, gravity);

        float32 speedSum = 0.0f;
        for (const Vector3& v : solver.GetVelocities())
            speedSum += v.Length();
        return speedSum;
    };

    const float32 undamped = runFinalSpeed(0.0f);
    const float32 damped = runFinalSpeed(0.08f);
    EXPECT_LT(damped, undamped);
}

TEST(ClothCollisionTests, BoneConvexHullEnforces64PlaneCapAndEntryFacePushOut)
{
    BoneConvexHull hull;
    hull.BuildCapsuleApproximation(0.25f, 0.5f, 128u);
    EXPECT_EQ(hull.GetPlaneCount(), kMaxBoneHullPlanes);
    EXPECT_FALSE(hull.AddPlane(Vector3{1.0f, 0.0f, 0.0f}, 1.0f));

    // Box hull: entry through +X face even though current point is closer to +Y face.
    BoneConvexHull box;
    box.BuildBox(Vector3{1.0f, 1.0f, 1.0f});
    const Vector3 prevOutside{1.5f, 0.92f, 0.0f};
    const Vector3 currInside{0.5f, 0.92f, 0.0f};

    const BoneHullContactResult entryResult = box.ResolveLocal(prevOutside, currInside, 0.0f);
    EXPECT_TRUE(entryResult.Collided);
    EXPECT_TRUE(entryResult.UsedEntryFace);
    EXPECT_NEAR(entryResult.PushOutNormal.x, 1.0f, 1.0e-5f);
    EXPECT_NEAR(entryResult.PushOutPosition.x, 1.0f, 1.0e-5f);

    // Fallback when previous point already starts inside: picks nearest (+Y) face.
    const Vector3 prevInside{0.5f, 0.85f, 0.0f};
    const BoneHullContactResult fallbackResult = box.ResolveLocal(prevInside, currInside, 0.0f);
    EXPECT_TRUE(fallbackResult.Collided);
    EXPECT_FALSE(fallbackResult.UsedEntryFace);
    EXPECT_NEAR(fallbackResult.PushOutNormal.y, 1.0f, 1.0e-5f);
    EXPECT_NEAR(fallbackResult.PushOutPosition.y, 1.0f, 1.0e-5f);
}

TEST(ClothCollisionTests, AnimatedColliderMeshRefitsBvhAndCarriesAttachment)
{
    // Simple 2-triangle horizontal quad at Y = 0.
    const std::vector<Vector3> startPos = {
        {-1.0f, 0.0f, -1.0f},
        {1.0f, 0.0f, -1.0f},
        {1.0f, 0.0f, 1.0f},
        {-1.0f, 0.0f, 1.0f}
    };
    const std::vector<uint32> indices = {0u, 2u, 1u, 0u, 3u, 2u};

    AnimatedColliderMesh mesh;
    mesh.Initialize(startPos, indices);
    EXPECT_EQ(mesh.GetTriangleCount(), 2u);
    EXPECT_GT(mesh.GetNodeCount(), 0u);

    const NearestTriangleQueryResult restQuery = mesh.FindNearestSurface(Vector3{0.2f, 0.05f, 0.1f});
    ASSERT_TRUE(restQuery.Found);
    EXPECT_NEAR(restQuery.ClosestPoint.y, 0.0f, 1.0e-5f);
    EXPECT_NEAR(restQuery.Distance, 0.05f, 1.0e-5f);

    TriangleSurfaceAttachment attachment{};
    attachment.TriangleIndex = restQuery.TriangleIndex;
    attachment.BaryU = restQuery.BaryU;
    attachment.BaryV = restQuery.BaryV;
    attachment.BaryW = restQuery.BaryW;
    attachment.NormalOffset = 0.05f;
    attachment.LastNormal = restQuery.FaceNormal;

    // Move and rotate the mesh for the end pose of the substep.
    const Quaternion rot = Quaternion::FromAxisAngle(Vector3{0.0f, 0.0f, 1.0f}, kPi * 0.25f);
    const Vector3 translation{2.0f, 1.0f, -0.5f};
    std::vector<Vector3> endPos(startPos.size());
    for (size_t i = 0; i < startPos.size(); ++i)
        endPos[i] = rot.Rotate(startPos[i]) + translation;

    mesh.UpdateSubstepPoses(startPos, endPos);

    // Verify BVH root bounds accurately enclose the transformed end pose.
    const CollisionAabb& endBounds = mesh.GetRootBounds();
    for (const Vector3& p : endPos)
    {
        EXPECT_GE(p.x, endBounds.Min.x - 1.0e-5f);
        EXPECT_LE(p.x, endBounds.Max.x + 1.0e-5f);
        EXPECT_GE(p.y, endBounds.Min.y - 1.0e-5f);
        EXPECT_LE(p.y, endBounds.Max.y + 1.0e-5f);
        EXPECT_GE(p.z, endBounds.Min.z - 1.0e-5f);
        EXPECT_LE(p.z, endBounds.Max.z + 1.0e-5f);
    }

    // Carried attachment matches rigidly transformed point exactly.
    const Vector3 restPoint = mesh.EvaluateAttachment(attachment, true);
    const Vector3 expectedEndPoint = rot.Rotate(restPoint) + translation;
    const Vector3 carriedEndPoint = mesh.EvaluateAttachment(attachment, false);
    EXPECT_NEAR((carriedEndPoint - expectedEndPoint).Length(), 0.0f, 1.0e-4f);

    // Substep resolution carries the attachment with the moving triangle and pushes out to skin thickness.
    const AnimatedMeshCollisionResult resolved =
        mesh.ResolveSubstepParticle(restPoint, Vector3{0.2f, 0.005f, 0.1f}, attachment, 0.03f);
    EXPECT_TRUE(resolved.Attachment.IsValid());
    EXPECT_TRUE(resolved.Collided);
    EXPECT_TRUE(AllFinite({resolved.ResolvedPosition}));
    const Vector3 planeNormalEnd = rot.Rotate(Vector3{0.0f, 1.0f, 0.0f}).NormalizeOr(Vector3{0.0f, 1.0f, 0.0f});
    const Vector3 planePointEnd = rot.Rotate(Vector3{0.2f, 0.0f, 0.1f}) + translation;
    EXPECT_NEAR(Vector3::Dot(resolved.ResolvedPosition - planePointEnd, planeNormalEnd), 0.03f, 1.0e-4f);
}
