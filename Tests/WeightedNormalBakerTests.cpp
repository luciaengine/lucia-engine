#include <gtest/gtest.h>

#include "Assets/ModelAsset.h"
#include "Assets/WeightedNormalBaker.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <vector>

namespace
{
using GameEngine::Mesh;
using GameEngine::Vertex;
using GameEngine::WeightedNormalBakeOptions;
using GameEngine::WeightedNormalBakeStats;

Vertex MakeVertex(float x, float y, float z)
{
    Vertex vertex{};
    vertex.Position[0] = x;
    vertex.Position[1] = y;
    vertex.Position[2] = z;
    vertex.Normal[0] = 0.0f;
    vertex.Normal[1] = 0.0f;
    vertex.Normal[2] = 0.0f;
    return vertex;
}

Mesh MakeSharedCube()
{
    Mesh mesh;
    mesh.Vertices = {
        MakeVertex(-1.0f, -1.0f, -1.0f), MakeVertex(1.0f, -1.0f, -1.0f),
        MakeVertex(1.0f, 1.0f, -1.0f),   MakeVertex(-1.0f, 1.0f, -1.0f),
        MakeVertex(-1.0f, -1.0f, 1.0f),  MakeVertex(1.0f, -1.0f, 1.0f),
        MakeVertex(1.0f, 1.0f, 1.0f),    MakeVertex(-1.0f, 1.0f, 1.0f),
    };
    mesh.Indices = {
        0, 2, 1, 0, 3, 2, // -Z
        4, 5, 6, 4, 6, 7, // +Z
        0, 1, 5, 0, 5, 4, // -Y
        3, 6, 2, 3, 7, 6, // +Y
        0, 4, 7, 0, 7, 3, // -X
        1, 2, 6, 1, 6, 5, // +X
    };
    return mesh;
}

Mesh MakeAreaBiasPair()
{
    Mesh mesh;
    mesh.Vertices = {
        MakeVertex(0.0f, 0.0f, 0.0f),
        MakeVertex(0.0f, 0.0f, 1.0f),
        MakeVertex(10.0f, 0.0f, 0.0f),
        MakeVertex(0.8660254f, -0.5f, 0.0f),
    };
    // Large face normal is +Y; small face normal is +Y rotated 30 degrees toward +X.
    mesh.Indices = {0, 1, 2, 0, 1, 3};
    return mesh;
}

float NormalDot(const Vertex& vertex, float x, float y, float z)
{
    return vertex.Normal[0] * x + vertex.Normal[1] * y + vertex.Normal[2] * z;
}

bool HasFiniteUnitNormal(const Vertex& vertex)
{
    const float lengthSquared = vertex.Normal[0] * vertex.Normal[0] +
                                vertex.Normal[1] * vertex.Normal[1] +
                                vertex.Normal[2] * vertex.Normal[2];
    return std::isfinite(lengthSquared) && std::fabs(lengthSquared - 1.0f) < 1.0e-4f;
}
} // namespace

TEST(WeightedNormalBaker, HardEdgesSplitCubeCornersAndKeepFaceNormals)
{
    Mesh cube = MakeSharedCube();
    WeightedNormalBakeOptions options;
    options.Enabled = true;
    options.AreaExponent = 2.0f;
    options.AngleThresholdDegrees = 60.0f;
    WeightedNormalBakeStats stats;

    ASSERT_TRUE(GameEngine::BakeWeightedNormals(cube, options, &stats));
    EXPECT_EQ(cube.Vertices.size(), 24u);
    EXPECT_EQ(cube.Indices.size(), 36u);
    EXPECT_EQ(stats.SplitVertices, 16u);
    EXPECT_EQ(stats.DegenerateTrianglesSkipped, 0u);
    for (const Vertex& vertex : cube.Vertices)
    {
        ASSERT_TRUE(HasFiniteUnitNormal(vertex));
        const float ax = std::fabs(vertex.Normal[0]);
        const float ay = std::fabs(vertex.Normal[1]);
        const float az = std::fabs(vertex.Normal[2]);
        EXPECT_NEAR(std::max({ax, ay, az}), 1.0f, 1.0e-5f);
        EXPECT_NEAR(ax + ay + az, 1.0f, 1.0e-5f);
    }
}

TEST(WeightedNormalBaker, SmoothCubeBlendsEqualFacesAtWideThreshold)
{
    Mesh cube = MakeSharedCube();
    WeightedNormalBakeOptions options;
    options.Enabled = true;
    options.AngleThresholdDegrees = 180.0f;

    ASSERT_TRUE(GameEngine::BakeWeightedNormals(cube, options));
    ASSERT_EQ(cube.Vertices.size(), 8u);
    for (const Vertex& vertex : cube.Vertices)
    {
        ASSERT_TRUE(HasFiniteUnitNormal(vertex));
        // Every corner receives contributions from all three incident cube sides.
        EXPECT_GT(vertex.Normal[0] * vertex.Position[0], 0.2f);
        EXPECT_GT(vertex.Normal[1] * vertex.Position[1], 0.2f);
        EXPECT_GT(vertex.Normal[2] * vertex.Position[2], 0.2f);
    }
}

TEST(WeightedNormalBaker, LargerFaceDominatesMoreAsAreaExponentGrows)
{
    const float dotLargeY = 1.0f;
    const float dotLargeX = 0.5f;
    const float dotSmallX = 0.5f;
    const float dotSmallY = 0.8660254f;
    float previous = -1.0f;
    for (const float exponent : {0.0f, 1.0f, 2.0f, 4.0f})
    {
        Mesh mesh = MakeAreaBiasPair();
        WeightedNormalBakeOptions options;
        options.Enabled = true;
        options.AreaExponent = exponent;
        options.AngleThresholdDegrees = 60.0f;
        ASSERT_TRUE(GameEngine::BakeWeightedNormals(mesh, options));
        ASSERT_GE(mesh.Vertices.size(), 2u);
        const float towardLarge = NormalDot(mesh.Vertices[0], 0.0f, dotLargeY, 0.0f);
        const float towardSmall = NormalDot(mesh.Vertices[0], dotSmallX, dotSmallY, 0.0f);
        EXPECT_GE(towardLarge, towardSmall) << "exponent " << exponent;
        if (exponent > 0.0f)
            EXPECT_GT(towardLarge, towardSmall) << "exponent " << exponent;
        EXPECT_GT(towardLarge, previous) << "exponent " << exponent;
        previous = towardLarge;
        (void)dotLargeX;
    }
}

TEST(WeightedNormalBaker, BevelFriendlyThresholdSmoothsRidgeAndSmallThresholdSplitsIt)
{
    WeightedNormalBakeOptions smoothOptions;
    smoothOptions.Enabled = true;
    smoothOptions.AreaExponent = 1.0f;
    smoothOptions.AngleThresholdDegrees = 60.0f;
    Mesh smooth = MakeAreaBiasPair();
    ASSERT_TRUE(GameEngine::BakeWeightedNormals(smooth, smoothOptions));
    ASSERT_GE(smooth.Vertices.size(), 2u);
    const float expectedY = (10.0f + 0.8660254f);
    const float expectedX = 0.5f;
    const float inverseLength = 1.0f / std::sqrt(expectedX * expectedX + expectedY * expectedY);
    EXPECT_NEAR(smooth.Vertices[0].Normal[0], expectedX * inverseLength, 1.0e-4f);
    EXPECT_NEAR(smooth.Vertices[0].Normal[1], expectedY * inverseLength, 1.0e-4f);

    WeightedNormalBakeOptions hardOptions;
    hardOptions.Enabled = true;
    hardOptions.AngleThresholdDegrees = 15.0f;
    Mesh hard = MakeAreaBiasPair();
    ASSERT_TRUE(GameEngine::BakeWeightedNormals(hard, hardOptions));
    EXPECT_EQ(hard.Vertices.size(), 6u);
    for (const Vertex& vertex : hard.Vertices)
    {
        const float dotY = NormalDot(vertex, 0.0f, 1.0f, 0.0f);
        const float dotRidge = NormalDot(vertex, 0.5f, 0.8660254f, 0.0f);
        EXPECT_TRUE(std::fabs(dotY) > 0.9999f || dotRidge > 0.9999f);
    }
}

TEST(WeightedNormalBaker, CoplanarSubdivisionKeepsOnePlaneNormal)
{
    Mesh mesh;
    mesh.Vertices = {
        MakeVertex(0.0f, 0.0f, 0.0f),
        MakeVertex(4.0f, 0.0f, 0.0f),
        MakeVertex(0.0f, 4.0f, 0.0f),
        MakeVertex(1.0f, 0.5f, 0.0f),
    };
    mesh.Indices = {0, 1, 2, 1, 2, 3};
    WeightedNormalBakeOptions options;
    options.Enabled = true;
    options.AreaExponent = 3.0f;
    options.AngleThresholdDegrees = 20.0f;
    WeightedNormalBakeStats stats;

    ASSERT_TRUE(GameEngine::BakeWeightedNormals(mesh, options, &stats));
    EXPECT_EQ(mesh.Vertices.size(), 4u);
    EXPECT_EQ(stats.SplitVertices, 0u);
    for (const Vertex& vertex : mesh.Vertices)
    {
        ASSERT_TRUE(HasFiniteUnitNormal(vertex));
        EXPECT_NEAR(vertex.Normal[0], 0.0f, 1.0e-6f);
        EXPECT_NEAR(vertex.Normal[1], 0.0f, 1.0e-6f);
        EXPECT_NEAR(vertex.Normal[2], 1.0f, 1.0e-6f);
    }
}

TEST(WeightedNormalBaker, DegenerateTrianglesAreSkippedWithoutPoisoningNormals)
{
    Mesh mesh;
    mesh.Vertices = {
        MakeVertex(0.0f, 0.0f, 0.0f),
        MakeVertex(1.0f, 0.0f, 0.0f),
        MakeVertex(0.0f, 1.0f, 0.0f),
        MakeVertex(2.0f, 0.0f, 0.0f),
        MakeVertex(3.0f, 0.0f, 0.0f),
        MakeVertex(4.0f, 0.0f, 0.0f),
    };
    mesh.Vertices[3].Normal[0] = 0.25f;
    mesh.Vertices[3].Normal[1] = 0.5f;
    mesh.Vertices[3].Normal[2] = 0.75f;
    mesh.Indices = {0, 1, 2, 3, 4, 5};
    WeightedNormalBakeOptions options;
    options.Enabled = true;
    WeightedNormalBakeStats stats;

    ASSERT_TRUE(GameEngine::BakeWeightedNormals(mesh, options, &stats));
    EXPECT_EQ(stats.DegenerateTrianglesSkipped, 1u);
    EXPECT_EQ(mesh.Vertices.size(), 6u);
    for (const Vertex& vertex : mesh.Vertices)
    {
        for (const float value : vertex.Normal)
            EXPECT_TRUE(std::isfinite(value));
    }
    EXPECT_FLOAT_EQ(mesh.Vertices[3].Normal[0], 0.25f);
    EXPECT_FLOAT_EQ(mesh.Vertices[3].Normal[1], 0.5f);
    EXPECT_FLOAT_EQ(mesh.Vertices[3].Normal[2], 0.75f);
    EXPECT_NEAR(mesh.Vertices[0].Normal[2], 1.0f, 1.0e-6f);

    Mesh allDegenerate;
    allDegenerate.Vertices = {MakeVertex(0.0f, 0.0f, 0.0f), MakeVertex(1.0f, 0.0f, 0.0f),
                              MakeVertex(2.0f, 0.0f, 0.0f)};
    allDegenerate.Indices = {0, 1, 2};
    EXPECT_FALSE(GameEngine::BakeWeightedNormals(allDegenerate, options));
}

TEST(WeightedNormalBaker, InvalidOptionsAndIndicesLeaveMeshUnchanged)
{
    Mesh original = MakeSharedCube();
    Mesh negativeExponent = original;
    WeightedNormalBakeOptions options;
    options.Enabled = true;
    options.AreaExponent = -1.0f;
    EXPECT_FALSE(GameEngine::BakeWeightedNormals(negativeExponent, options));
    EXPECT_EQ(negativeExponent.Vertices.size(), original.Vertices.size());
    EXPECT_EQ(negativeExponent.Indices, original.Indices);

    Mesh nanExponent = original;
    options.AreaExponent = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(GameEngine::BakeWeightedNormals(nanExponent, options));

    Mesh angleOutOfRange = original;
    options.AreaExponent = 2.0f;
    options.AngleThresholdDegrees = 181.0f;
    EXPECT_FALSE(GameEngine::BakeWeightedNormals(angleOutOfRange, options));

    Mesh disabled = original;
    options = {};
    EXPECT_FALSE(GameEngine::BakeWeightedNormals(disabled, options));
    EXPECT_EQ(disabled.Vertices.size(), original.Vertices.size());

    Mesh invalidIndex = original;
    invalidIndex.Indices[0] = 999u;
    options.Enabled = true;
    EXPECT_FALSE(GameEngine::BakeWeightedNormals(invalidIndex, options));
    EXPECT_EQ(invalidIndex.Vertices.size(), original.Vertices.size());
    EXPECT_EQ(invalidIndex.Indices[0], 999u);
}

TEST(WeightedNormalBaker, RepeatedBakesAreBitwiseDeterministic)
{
    WeightedNormalBakeOptions options;
    options.Enabled = true;
    options.AreaExponent = 2.5f;
    options.AngleThresholdDegrees = 75.0f;
    Mesh reference = MakeSharedCube();
    ASSERT_TRUE(GameEngine::BakeWeightedNormals(reference, options));
    for (int run = 0; run < 3; ++run)
    {
        Mesh candidate = MakeSharedCube();
        ASSERT_TRUE(GameEngine::BakeWeightedNormals(candidate, options));
        ASSERT_EQ(candidate.Vertices.size(), reference.Vertices.size());
        ASSERT_EQ(candidate.Indices, reference.Indices);
        for (size_t i = 0; i < candidate.Vertices.size(); ++i)
        {
            EXPECT_EQ(std::memcmp(&candidate.Vertices[i], &reference.Vertices[i], sizeof(Vertex)), 0)
                << "vertex " << i << " differs on run " << run;
        }
    }
}
