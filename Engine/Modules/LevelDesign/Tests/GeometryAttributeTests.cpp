#include "Engine/LevelDesign/LevelMeshConversion.h"
#include "LevelDesign/MeshOps.h"
#include "LevelDesign/RockGeometry.h"
#include "Mathematics/Octahedral.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>

using namespace GameEngine;
using namespace GameEngine::LevelDesign;

TEST(GeometryAttributeTest, MeasuresDistanceAlongOpenMeshEdges)
{
    const PolyMesh plane = MakePlane(4.0f, 4.0f, 4u, 4u);
    GeometryAttributeOptions options;
    options.EdgeRadius = 4.0f;
    const auto distance = ComputeGeometryAttribute(plane, GeometryAttribute::EdgeDistance, options);
    ASSERT_EQ(distance.size(), 25u);
    EXPECT_FLOAT_EQ(distance[0], 0.0f);
    EXPECT_FLOAT_EQ(distance[6], 0.25f);
    EXPECT_FLOAT_EQ(distance[12], 0.5f);

    const auto closed = ComputeGeometryAttribute(MakeBox(), GeometryAttribute::EdgeDistance, options);
    EXPECT_TRUE(std::ranges::all_of(closed, [](float32 value) { return value == 1.0f; }));
}

TEST(GeometryAttributeTest, SeparatesConvexAndConcaveDihedrals)
{
    PolyMesh box = MakeBox();
    const auto convex = ComputeGeometryAttribute(box, GeometryAttribute::Curvature);
    ASSERT_EQ(convex.size(), box.Positions.size());
    EXPECT_NEAR(convex.front(), 0.5f, 1e-6f);
    EXPECT_FLOAT_EQ(ComputeGeometryAttribute(box, GeometryAttribute::Cavity).front(), 0.0f);

    for (const PolyFace& face : box.Faces)
        std::reverse(box.Corners.begin() + face.FirstCorner, box.Corners.begin() + face.FirstCorner + face.CornerCount);
    EXPECT_NEAR(ComputeGeometryAttribute(box, GeometryAttribute::Curvature).front(), -0.5f, 1e-6f);
    EXPECT_NEAR(ComputeGeometryAttribute(box, GeometryAttribute::Cavity).front(), 0.5f, 1e-6f);

    const auto flat = ComputeGeometryAttribute(MakePlane(2.0f, 2.0f, 2u, 2u), GeometryAttribute::Curvature);
    EXPECT_TRUE(std::ranges::all_of(flat, [](float32 value) { return value == 0.0f; }));
}

TEST(GeometryAttributeTest, ThicknessRequiresAnOppositeSurface)
{
    GeometryAttributeOptions options;
    options.ThicknessRadius = 4.0f;
    const auto solid = ComputeGeometryAttribute(MakeBox(), GeometryAttribute::Thickness, options);
    ASSERT_EQ(solid.size(), 8u);
    for (float32 value : solid)
        EXPECT_NEAR(value, std::sqrt(3.0f) / 4.0f, 1e-5f);

    const auto open = ComputeGeometryAttribute(MakePlane(2.0f, 2.0f, 2u, 2u), GeometryAttribute::Thickness, options);
    EXPECT_TRUE(std::ranges::all_of(open, [](float32 value) { return value == 0.0f; }));
}

TEST(GeometryAttributeTest, BakesRockHeightThroughMaterialSplit)
{
    RockDesc desc;
    EXPECT_TRUE(BuildProceduralRock(desc).VertexColors.empty());
    desc.VertexAttributes.push_back({GeometryAttribute::Height, 2u});
    const PolyMesh rock = BuildProceduralRock(desc);
    ASSERT_EQ(rock.VertexColors.size(), rock.Positions.size());
    const auto parts = SplitBuiltLevelMeshByMaterial(BuildLevelMesh(rock));
    ASSERT_EQ(parts.size(), 1u);
    ASSERT_EQ(parts.front().Color0.size(), 4u * parts.front().Vertices.size());
    bool hasLow = false;
    bool hasHigh = false;
    for (size_t color = 0; color < parts.front().Color0.size(); color += 4)
    {
        EXPECT_FLOAT_EQ(parts.front().Color0[color], 1.0f);
        EXPECT_FLOAT_EQ(parts.front().Color0[color + 1], 1.0f);
        EXPECT_FLOAT_EQ(parts.front().Color0[color + 3], 1.0f);
        hasLow |= parts.front().Color0[color + 2] == 0.0f;
        hasHigh |= parts.front().Color0[color + 2] == 1.0f;
    }
    EXPECT_TRUE(hasLow);
    EXPECT_TRUE(hasHigh);
}

TEST(GeometryAttributeTest, BakesSignedCurvatureBeforeVertexSplitting)
{
    PolyMesh plane = MakePlane(2.0f, 2.0f, 1u, 1u);
    plane.VertexColors.assign(plane.Positions.size(), 0xA1B2C3D4u);
    const std::array channels{GeometryAttributeChannel{GeometryAttribute::Curvature, 1u}};
    const BuiltLevelMesh built = BuildLevelMesh(plane, channels);
    ASSERT_FALSE(built.Vertices.empty());
    for (const LevelMeshVertex& vertex : built.Vertices)
        EXPECT_EQ(vertex.Color, 0xA1B280D4u);
    EXPECT_EQ(plane.VertexColors.front(), 0xA1B2C3D4u);
    EXPECT_FALSE(WriteGeometryAttribute(plane, GeometryAttribute::Height, 4u));
}

TEST(GeometryAttributeTest, GroundProximityUsesTheAuthoredGroundPlaneAndFalloff)
{
    const PolyMesh box = MakeBox({2.0f, 4.0f, 6.0f});
    GeometryAttributeOptions options;
    options.Up = {2.0f, 0.0f, 0.0f};
    options.GroundHeight = -1.0f;
    options.GroundFadeDistance = 4.0f;
    const auto proximity = ComputeGeometryAttribute(box, GeometryAttribute::GroundProximity, options);
    ASSERT_EQ(proximity.size(), box.Positions.size());
    EXPECT_FLOAT_EQ(proximity[0], 1.0f);
    EXPECT_FLOAT_EQ(proximity[1], 0.5f);

    options.GroundFadeDistance = 1.0f;
    EXPECT_FLOAT_EQ(ComputeGeometryAttribute(box, GeometryAttribute::GroundProximity, options)[1], 0.0f);
}

TEST(GeometryAttributeTest, BentNormalPointsAwayFromAnOccludingWall)
{
    PolyMesh plane = MakePlane(4.0f, 4.0f, 2u, 2u);
    constexpr size_t center = 4u;
    const auto open = ComputeBentNormals(plane);
    ASSERT_EQ(open.size(), plane.Positions.size());
    EXPECT_NEAR(open[center].y, 1.0f, 1e-6f);

    const uint32 firstWallVertex = static_cast<uint32>(plane.Positions.size());
    const uint32 firstWallCorner = static_cast<uint32>(plane.Corners.size());
    plane.Positions.insert(plane.Positions.end(), {
        {0.25f, 0.0f, -2.0f}, {0.25f, 2.0f, -2.0f}, {0.25f, 2.0f, 2.0f}, {0.25f, 0.0f, 2.0f}});
    plane.Corners.insert(plane.Corners.end(),
                         {firstWallVertex, firstWallVertex + 1u, firstWallVertex + 2u, firstWallVertex + 3u});
    plane.Faces.push_back({.FirstCorner = firstWallCorner, .CornerCount = 4u});

    const auto bent = ComputeBentNormals(plane);
    ASSERT_EQ(bent.size(), plane.Positions.size());
    EXPECT_LT(bent[center].x, -0.15f);
    EXPECT_GT(bent[center].y, 0.0f);
    EXPECT_NEAR(bent[center].Length(), 1.0f, 1e-5f);

    GeometryAttributeOptions shortRange;
    shortRange.BentNormalRadius = 0.1f;
    EXPECT_NEAR(ComputeBentNormals(plane, shortRange)[center].x, 0.0f, 1e-6f);

    plane.VertexColors.assign(plane.Positions.size(), 0xA1B2C3D4u);
    EXPECT_FALSE(WriteGeometryAttribute(plane, GeometryAttribute::BentNormal, 3u));
    EXPECT_EQ(plane.VertexColors[center], 0xA1B2C3D4u);
    ASSERT_TRUE(WriteGeometryAttribute(plane, GeometryAttribute::BentNormal, 1u));
    const uint32 color = plane.VertexColors[center];
    EXPECT_EQ(color & 0xFF0000FFu, 0xA10000D4u);
    const auto decoded = Mathematics::OctahedralDecode({static_cast<float32>((color >> 8u) & 0xFFu) / 255.0f,
                                                         static_cast<float32>((color >> 16u) & 0xFFu) / 255.0f});
    EXPECT_GT(Mathematics::Vector3::Dot(decoded, bent[center]), 0.999f);
}
