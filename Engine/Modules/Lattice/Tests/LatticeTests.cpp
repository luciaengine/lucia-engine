#include "Lattice/Lattice.h"

#include <gtest/gtest.h>

using namespace GameEngine::Lattice;
using GameEngine::Mathematics::Vector3;

TEST(LatticeTests, IdentityPreservesVerticesAndNormals)
{
    LatticeCage cage(3, 3, 3, Vector3(-1, -1, -1), Vector3(1, 1, 1));
    LatticeVertex v{Vector3(0.25f, -0.5f, 0.75f), Vector3(0.0f, 1.0f, 0.0f)};
    const LatticeVertex out = cage.EvaluateVertex(v);
    EXPECT_NEAR(out.Position.x, v.Position.x, 1e-4f);
    EXPECT_NEAR(out.Position.y, v.Position.y, 1e-4f);
    EXPECT_NEAR(out.Position.z, v.Position.z, 1e-4f);
    EXPECT_NEAR(out.Normal.y, 1.0f, 1e-3f);
}

TEST(LatticeTests, BendTwistBakeAndJiggle)
{
    LatticeCage cage(3, 3, 3, Vector3(-1, 0, -1), Vector3(1, 2, 1));
    cage.ApplyPreset(LatticePreset::Bend, 1.0f);
    const Vector3 top = cage.EvaluatePosition(Vector3(0.0f, 2.0f, 0.0f));
    EXPECT_GT(top.x, 0.5f);

    cage.ApplyPreset(LatticePreset::Taper, 1.0f);
    const auto baked = cage.BakeMesh({LatticeVertex{Vector3(1.0f, 2.0f, 0.0f), Vector3(1, 0, 0)}});
    ASSERT_EQ(baked.size(), 1u);
    EXPECT_LT(baked[0].Position.x, 0.6f);

    cage.SetControlPoint(2, 2, 2, Vector3(2, 2, 2));
    cage.StepJiggle(0.016f);
    EXPECT_EQ(cage.PointCount(), 27u);
}
