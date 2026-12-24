#include <gtest/gtest.h>

#include "Sprite2D/IK2D.h"
#include "Sprite2D/Skeleton2D.h"
#include "Sprite2D/SpriteMesh2D.h"

#include <cmath>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::Sprite2D;

namespace
{
constexpr float32 kHalfPi = 1.57079632679f;
}

TEST(Sprite2DRigAndIK, ForwardKinematicsComputesRotatedAndScaledChain)
{
    Skeleton2D skel;
    skel.Bones = {
        {"root", -1, {1.0f, 2.0f}, kHalfPi, {1.0f, 1.0f}, 2.0f},
        {"child", 0, {2.0f, 0.0f}, 0.0f, {1.0f, 1.0f}, 3.0f},
    };
    ASSERT_TRUE(skel.Validate());

    std::vector<BoneWorldPose2D> poses;
    ASSERT_TRUE(skel.EvaluateWorldPoses(poses));
    ASSERT_EQ(poses.size(), 2u);
    EXPECT_NEAR(poses[0].TipPosition.x, 1.0f, 1e-4f);
    EXPECT_NEAR(poses[0].TipPosition.y, 4.0f, 1e-4f);
    EXPECT_NEAR(poses[1].Position.x, 1.0f, 1e-4f);
    EXPECT_NEAR(poses[1].Position.y, 4.0f, 1e-4f);
    EXPECT_NEAR(poses[1].TipPosition.x, 1.0f, 1e-4f);
    EXPECT_NEAR(poses[1].TipPosition.y, 7.0f, 1e-4f);
}

TEST(Sprite2DRigAndIK, TwoBoneIKReachesTargetFlipsBendAndClampsUnreachable)
{
    Skeleton2D skel;
    skel.Bones = {
        {"upper", -1, {0.0f, 0.0f}, 0.0f, {1.0f, 1.0f}, 2.0f},
        {"lower", 0, {2.0f, 0.0f}, 0.0f, {1.0f, 1.0f}, 2.0f},
        {"hand", 1, {2.0f, 0.0f}, 0.0f, {1.0f, 1.0f}, 0.5f},
    };

    const Mathematics::Vector2 target(2.5f, 1.5f);
    const auto rPos = SolveTwoBoneIK2D(skel, 0, 1, 2, target, 1.0f, 1.0f);
    ASSERT_TRUE(rPos.Solved);
    EXPECT_TRUE(rPos.ReachedTarget);
    EXPECT_NEAR(rPos.ResidualDistance, 0.0f, 1e-2f);
    const auto posesPos = skel.ComputeBindPoses();
    EXPECT_NEAR(posesPos[2].Position.x, target.x, 1e-2f);
    EXPECT_NEAR(posesPos[2].Position.y, target.y, 1e-2f);

    const auto rNeg = SolveTwoBoneIK2D(skel, 0, 1, 2, target, -1.0f, 1.0f);
    ASSERT_TRUE(rNeg.Solved);
    EXPECT_TRUE(rNeg.ReachedTarget);
    const auto posesNeg = skel.ComputeBindPoses();
    EXPECT_NE(std::signbit(posesPos[1].Position.y - posesPos[0].Position.y),
              std::signbit(posesNeg[1].Position.y - posesNeg[0].Position.y));

    const auto rFar = SolveTwoBoneIK2D(skel, 0, 1, 2, {10.0f, 0.0f}, 1.0f, 1.0f);
    ASSERT_TRUE(rFar.Solved);
    EXPECT_FALSE(rFar.ReachedTarget);
    const auto posesFar = skel.ComputeBindPoses();
    EXPECT_NEAR(posesFar[2].Position.x, 4.0f, 1e-2f);
}

TEST(Sprite2DRigAndIK, FabrikConvergesOnFourBoneChain)
{
    Skeleton2D skel;
    skel.Bones = {
        {"b0", -1, {0.0f, 0.0f}, 0.0f, {1.0f, 1.0f}, 1.0f},
        {"b1", 0, {1.0f, 0.0f}, 0.0f, {1.0f, 1.0f}, 1.0f},
        {"b2", 1, {1.0f, 0.0f}, 0.0f, {1.0f, 1.0f}, 1.0f},
        {"b3", 2, {1.0f, 0.0f}, 0.0f, {1.0f, 1.0f}, 1.0f},
    };
    const int32 chain[] = {0, 1, 2, 3};
    const auto res = SolveFabrik2D(skel, chain, {1.5f, 1.5f}, {}, 32, 1e-3f);
    ASSERT_TRUE(res.Solved);
    EXPECT_TRUE(res.ReachedTarget);
    EXPECT_NEAR(res.ResidualDistance, 0.0f, 2e-2f);
}

TEST(Sprite2DRigAndIK, MeshCullsTransparentCellsBindsNormalizedWeightsAndSkins)
{
    // 4x4 RGBA image with only the left half opaque.
    std::vector<uint8> rgba(4u * 4u * 4u, 0u);
    for (uint32 y = 0; y < 4; ++y)
        for (uint32 x = 0; x < 2; ++x)
            rgba[(y * 4 + x) * 4 + 3] = 255u;

    SpriteMesh2D mesh = BuildSpriteMeshGrid2D(4, 4, 4.0f, 4.0f, {0.0f, 0.0f}, rgba.data(), 4, 4, 1);
    EXPECT_EQ(mesh.Indices.size(), 8u * 6u); // 2x4 opaque cells * 2 triangles * 3 indices

    Skeleton2D skel;
    skel.Bones = {
        {"root", -1, {0.0f, 0.0f}, 0.0f, {1.0f, 1.0f}, 2.0f},
        {"top", 0, {0.0f, 2.0f}, 0.0f, {1.0f, 1.0f}, 2.0f},
    };
    BindSpriteMeshWeights2D(mesh, skel, 2.0f);
    for (const auto& v : mesh.Vertices)
    {
        const float32 sum = v.BoneWeights[0] + v.BoneWeights[1] + v.BoneWeights[2] + v.BoneWeights[3];
        EXPECT_NEAR(sum, 1.0f, 1e-4f);
    }

    const auto bindPoses = skel.ComputeBindPoses();
    std::vector<Mathematics::Vector2> skinned;
    SkinSpriteMesh2D(mesh, bindPoses, bindPoses, skinned);
    ASSERT_EQ(skinned.size(), mesh.Vertices.size());
    for (size_t i = 0; i < skinned.size(); ++i)
    {
        EXPECT_NEAR(skinned[i].x, mesh.Vertices[i].RestPosition.x, 1e-4f);
        EXPECT_NEAR(skinned[i].y, mesh.Vertices[i].RestPosition.y, 1e-4f);
    }

    // Rotate root by +90 deg and verify vertices move significantly.
    skel.Bones[0].LocalRotation = kHalfPi;
    const auto movedPoses = skel.ComputeBindPoses();
    SkinSpriteMesh2D(mesh, bindPoses, movedPoses, skinned);
    bool anyMoved = false;
    for (size_t i = 0; i < skinned.size(); ++i)
    {
        if (std::abs(skinned[i].x - mesh.Vertices[i].RestPosition.x) > 0.1f ||
            std::abs(skinned[i].y - mesh.Vertices[i].RestPosition.y) > 0.1f)
            anyMoved = true;
    }
    EXPECT_TRUE(anyMoved);
}
