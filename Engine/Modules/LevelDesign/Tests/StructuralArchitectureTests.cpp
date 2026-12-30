#include "LevelDesign/GeometryLint.h"
#include "LevelDesign/StructuralArchitecture.h"

#include <gtest/gtest.h>

namespace GameEngine::LevelDesign
{
namespace
{

using Mathematics::Vector3;

TEST(StructuralArchitecture, SolidWallProducesSingleWatertightBoxAndOccluder)
{
    StructuralWallSpec spec{};
    spec.Start = Vector3(0.0f, 0.0f, 0.0f);
    spec.End = Vector3(5.0f, 0.0f, 0.0f);
    spec.Height = 3.0f;
    spec.Thickness = 0.4f;

    const CoupledArchitectureAssembly wall = BuildCoupledWallAssembly(spec);
    EXPECT_EQ(wall.Colliders.size(), 1u);
    EXPECT_EQ(wall.OcclusionQuads.size(), 1u);
    EXPECT_TRUE(wall.OpeningPortals.empty());
    EXPECT_TRUE(VerifyCoupledAssemblyCoherence(wall));

    const auto tris = ExtractLintTriangles(wall.VisualMesh, 1u);
    EXPECT_TRUE(FindInsideOutBodies(tris).IsClean());
    EXPECT_TRUE(FindZFighting(tris).IsClean());
}

TEST(StructuralArchitecture, WallWithDoorwayAndArchedWindowStaysCoherentAndWatertight)
{
    StructuralWallSpec spec{};
    spec.Start = Vector3(0.0f, 0.0f, 0.0f);
    spec.End = Vector3(10.0f, 0.0f, 0.0f);
    spec.Height = 4.0f;
    spec.Thickness = 0.5f;
    spec.Openings = {
        WallOpeningSpec{OpeningShape::Rectangular, 2.5f, 0.0f, 1.2f, 2.2f, 0u},
        WallOpeningSpec{OpeningShape::Arch, 7.0f, 1.0f, 1.8f, 2.0f, 8u},
    };

    const CoupledArchitectureAssembly wall = BuildCoupledWallAssembly(spec);
    ASSERT_EQ(wall.OpeningPortals.size(), 2u);
    EXPECT_NEAR(wall.OpeningPortals[0].Width, 1.2f, 1e-4f);
    EXPECT_NEAR(wall.OpeningPortals[0].Height, 2.2f, 1e-4f);
    EXPECT_NEAR(wall.OpeningPortals[1].Width, 1.8f, 1e-4f);
    EXPECT_NEAR(wall.OpeningPortals[1].Height, 2.0f, 1e-4f);
    EXPECT_EQ(wall.OcclusionQuads.size(), 3u); // left, middle, right solid piers
    EXPECT_TRUE(VerifyCoupledAssemblyCoherence(wall));

    const auto tris = ExtractLintTriangles(wall.VisualMesh, 2u);
    EXPECT_TRUE(FindInsideOutBodies(tris).IsClean());
}

} // namespace
} // namespace GameEngine::LevelDesign
