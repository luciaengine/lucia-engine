#include "Terrain/HybridTerrain.h"

#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <map>
#include <limits>
#include <tuple>

using namespace GameEngine;
using namespace GameEngine::Terrain;

namespace
{
constexpr uint32 kCellsX = 32;
constexpr uint32 kCellsY = 16;
constexpr uint32 kCellsZ = 16;
constexpr float32 kBottom = -8.0f;


std::vector<float32> FlatHeights(float32 height = 0.0f)
{
    return std::vector<float32>((kCellsX + 1) * (kCellsZ + 1), height);
}

HybridTerrainConfig Config()
{
    return {kCellsX, kCellsY, kCellsZ, 1.0f, kBottom};
}

HybridTerrainEdit Capsule(HybridTerrainOperation operation, Mathematics::Vector3 start,
                          Mathematics::Vector3 end, float32 radius)
{
    return {operation, start, end, radius};
}

using Point = std::tuple<int32, int32, int32>;
using Edge = std::pair<Point, Point>;

Point Quantize(const Mathematics::Vector3& point)
{
    return {static_cast<int32>(std::lround(point.x * 10000.0f)),
            static_cast<int32>(std::lround(point.y * 10000.0f)),
            static_cast<int32>(std::lround(point.z * 10000.0f))};
}

Edge OrderedEdge(Point a, Point b)
{
    return a < b ? Edge{a, b} : Edge{b, a};
}

std::map<Edge, uint32> EdgeIncidence(const HybridTerrain& terrain)
{
    std::map<Edge, uint32> incidence;
    for (const HybridTerrainBrick& brick : terrain.GetBricks())
    {
        for (size_t index = 0; index + 2 < brick.Indices.size(); index += 3)
        {
            const auto& a = brick.Vertices[brick.Indices[index]].Position;
            const auto& b = brick.Vertices[brick.Indices[index + 1]].Position;
            const auto& c = brick.Vertices[brick.Indices[index + 2]].Position;
            ++incidence[OrderedEdge(Quantize(a), Quantize(b))];
            ++incidence[OrderedEdge(Quantize(b), Quantize(c))];
            ++incidence[OrderedEdge(Quantize(c), Quantize(a))];
        }
    }
    return incidence;
}

// Only the outside of the overlay is open. An edge on a brick face inside it must have two owners.
bool Outer(const Edge& edge)
{
    const auto [x, y, z] = edge.first;
    const auto [u, v, w] = edge.second;
    return (x == u && (x == 0 || x == static_cast<int32>(kCellsX * 10000))) ||
           (z == w && (z == 0 || z == static_cast<int32>(kCellsZ * 10000)));
}

float CenterHeight(const HybridTerrain& terrain)
{
    for (const auto& brick : terrain.GetBricks())
        for (const auto& v : brick.Vertices)
            if (v.Position.x == 8.0f && v.Position.z == 8.0f)
                return v.Position.y;
    return std::numeric_limits<float>::quiet_NaN();
}
} // namespace

TEST(HybridTerrainTests, BuildsContinuousSurfaceWithOutwardNormalsAcrossBrickSeam)
{
    HybridTerrain terrain;
    const auto heights = FlatHeights();
    ASSERT_TRUE(terrain.Initialize(Config(), heights));
    ASSERT_TRUE(terrain.AppendEdit(Capsule(HybridTerrainOperation::Subtract, {15.5f, 0.0f, 8.0f},
                                           {17.5f, 0.0f, 8.0f}, 3.0f)));
    EXPECT_GT(terrain.RebuildDirtyBricks(), 1u);

    const auto incidence = EdgeIncidence(terrain);
    ASSERT_FALSE(incidence.empty());
    for (const auto& [edge, count] : incidence)
    {
        EXPECT_EQ(count, Outer(edge) ? 1u : 2u) << "surface has an open or non-manifold edge";
    }

    for (const HybridTerrainBrick& brick : terrain.GetBricks())
    {
        for (size_t index = 0; index + 2 < brick.Indices.size(); index += 3)
        {
            const auto& a = brick.Vertices[brick.Indices[index]];
            const auto& b = brick.Vertices[brick.Indices[index + 1]];
            const auto& c = brick.Vertices[brick.Indices[index + 2]];
            const Mathematics::Vector3 ab = b.Position - a.Position;
            const Mathematics::Vector3 ac = c.Position - a.Position;
            const Mathematics::Vector3 faceNormal = Mathematics::Vector3::Cross(ab, ac);
            const Mathematics::Vector3 averageNormal = a.Normal + b.Normal + c.Normal;
            EXPECT_GT(Mathematics::Vector3::Dot(faceNormal, averageNormal), 0.0f);
            EXPECT_NEAR(a.Normal.Length(), 1.0f, 1e-3f);
        }
    }
}

TEST(HybridTerrainTests, TunnelCrossingBricksIsConnectedAndHasNoOpenEdges)
{
    HybridTerrain terrain;
    const auto heights = FlatHeights();
    ASSERT_TRUE(terrain.Initialize(Config(), heights));
    ASSERT_TRUE(terrain.AppendEdit(Capsule(HybridTerrainOperation::Subtract, {3.0f, -4.0f, 8.0f},
                                           {29.0f, -4.0f, 8.0f}, 2.0f)));
    EXPECT_GT(terrain.RebuildDirtyBricks(), 1u);
    const auto incidence = EdgeIncidence(terrain);
    ASSERT_FALSE(incidence.empty());
    for (const auto& [edge, count] : incidence)
    {
        EXPECT_EQ(count, Outer(edge) ? 1u : 2u);
    }
}

TEST(HybridTerrainTests, RebuildOnlyChangesBricksTouchedByEdit)
{
    HybridTerrain terrain;
    const auto heights = FlatHeights();
    ASSERT_TRUE(terrain.Initialize(Config(), heights));
    ASSERT_TRUE(terrain.AppendEdit(Capsule(HybridTerrainOperation::Subtract, {3.0f, 0.0f, 8.0f},
                                           {5.0f, 0.0f, 8.0f}, 2.0f)));
    terrain.RebuildDirtyBricks();
    std::map<std::tuple<uint32, uint32, uint32>, uint64> before;
    for (const auto& brick : terrain.GetBricks())
        before[{brick.X, brick.Y, brick.Z}] = brick.Revision;

    ASSERT_TRUE(terrain.AppendEdit(Capsule(HybridTerrainOperation::Add, {4.0f, 0.0f, 8.0f},
                                           {6.0f, 0.0f, 8.0f}, 1.0f)));
    const uint32 rebuilt = terrain.RebuildDirtyBricks();
    EXPECT_GT(rebuilt, 0u);
    EXPECT_LT(rebuilt, before.size());
    for (const auto& brick : terrain.GetBricks())
    {
        const auto key = std::tuple{brick.X, brick.Y, brick.Z};
        const bool changed = brick.Revision > before[key];
        EXPECT_EQ(changed, brick.X == 0u) << "unexpected neighboring brick rebuild";
    }
    EXPECT_EQ(terrain.RebuildDirtyBricks(), 0u);
}

TEST(HybridTerrainTests, AddAndSubtractEditsChangeSurface)
{
    HybridTerrain terrain;
    const auto heights = FlatHeights();
    ASSERT_TRUE(terrain.Initialize(Config(), heights));
    ASSERT_TRUE(terrain.AppendEdit(Capsule(HybridTerrainOperation::Subtract, {8.0f, 0.0f, 8.0f},
                                           {8.0f, 0.0f, 8.0f}, 2.0f)));
    ASSERT_GT(terrain.RebuildDirtyBricks(), 0u);
    EXPECT_NEAR(CenterHeight(terrain), -2.0f, 1e-4f);
    ASSERT_TRUE(terrain.AppendEdit(Capsule(HybridTerrainOperation::Add, {8.0f, 0.0f, 8.0f},
                                           {8.0f, 0.0f, 8.0f}, 2.0f)));
    ASSERT_GT(terrain.RebuildDirtyBricks(), 0u);
    EXPECT_NEAR(CenterHeight(terrain), 2.0f, 1e-4f);
}

TEST(HybridTerrainTests, RoundsSubtractRimBelowTheUncutSurface)
{
    HybridTerrain terrain;
    const auto heights = FlatHeights();
    ASSERT_TRUE(terrain.Initialize(Config(), heights));
    ASSERT_TRUE(terrain.AppendEdit(Capsule(HybridTerrainOperation::Subtract, {8.0f, 0.0f, 8.0f},
                                           {8.0f, 0.0f, 8.0f}, 2.0f)));
    ASSERT_GT(terrain.RebuildDirtyBricks(), 0u);

    bool foundRim = false;
    bool foundUncutSurface = false;
    for (const auto& brick : terrain.GetBricks())
    {
        for (const auto& vertex : brick.Vertices)
        {
            const auto& position = vertex.Position;
            if (position.x != 8.0f)
                continue;
            if (position.z == 10.0f)
            {
                EXPECT_GT(position.y, -1.0f);
                EXPECT_LT(position.y, -0.1f);
                foundRim = true;
            }
            if (position.z == 12.0f)
            {
                EXPECT_FLOAT_EQ(position.y, 0.0f);
                foundUncutSurface = true;
            }
        }
    }
    EXPECT_TRUE(foundRim);
    EXPECT_TRUE(foundUncutSurface);
}

TEST(HybridTerrainTests, RejectsInvalidInputsWithoutReplacingTerrain)
{
    HybridTerrain terrain;
    const auto heights = FlatHeights();
    ASSERT_TRUE(terrain.Initialize(Config(), heights));
    ASSERT_TRUE(terrain.AppendEdit(Capsule(HybridTerrainOperation::Subtract, {8.0f, 0.0f, 8.0f},
                                           {8.0f, 0.0f, 8.0f}, 2.0f)));
    terrain.RebuildDirtyBricks();
    const size_t brickCount = terrain.GetBricks().size();

    auto invalidHeights = heights;
    invalidHeights[0] = kBottom;
    EXPECT_FALSE(terrain.Initialize(Config(), invalidHeights));
    EXPECT_EQ(terrain.GetBricks().size(), brickCount);
    EXPECT_FALSE(terrain.AppendEdit(Capsule(HybridTerrainOperation::Subtract, {1.0f, 0.0f, 1.0f},
                                            {1.0f, 0.0f, 1.0f}, 0.0f)));
    EXPECT_FALSE(terrain.AppendEdit(Capsule(HybridTerrainOperation::Subtract, {-9.0f, 0.0f, 1.0f},
                                            {-7.0f, 0.0f, 1.0f}, 1.0f)));
}

TEST(HybridTerrainTests, IncrementalTunnelMatchesASingleBuildIncludingSeamNormals)
{
    const HybridTerrainConfig config{64, 32, 64, 0.5f, 0.0f};
    const std::vector<float> base(65 * 65, 4.15f);
    const auto hill = Capsule(HybridTerrainOperation::Add, {10, 6.12f, 16}, {22, 6.12f, 16}, 7.29f);
    const auto tunnel = Capsule(HybridTerrainOperation::Subtract, {16, 8.52f, 5}, {16, 8.52f, 27}, 2.53f);
    HybridTerrain incremental;
    HybridTerrain together;
    ASSERT_TRUE(incremental.Initialize(config, base));
    ASSERT_TRUE(together.Initialize(config, base));
    ASSERT_TRUE(incremental.AppendEdit(hill));
    ASSERT_GT(incremental.RebuildDirtyBricks(), 0u);
    ASSERT_TRUE(incremental.AppendEdit(tunnel));
    const auto changed = incremental.RebuildDirtyBricks();
    ASSERT_GT(changed, 0u);
    EXPECT_LT(changed, incremental.GetBricks().size());
    ASSERT_TRUE(together.AppendEdit(hill));
    ASSERT_TRUE(together.AppendEdit(tunnel));
    ASSERT_GT(together.RebuildDirtyBricks(), 0u);
    const auto actual = incremental.GetBricks();
    const auto expected = together.GetBricks();
    ASSERT_EQ(actual.size(), expected.size());
    std::map<Point, Mathematics::Vector3> shared;
    size_t matches = 0;
    for (size_t i = 0; i < actual.size(); ++i)
    {
        const auto& a = actual[i];
        const auto& b = expected[i];
        ASSERT_EQ(a.Indices, b.Indices);
        ASSERT_EQ(a.Vertices.size(), b.Vertices.size());
        for (size_t j = 0; j < a.Vertices.size(); ++j)
        {
            const auto& vertex = a.Vertices[j];
            for (size_t axis = 0; axis < 3; ++axis)
            {
                ASSERT_EQ(vertex.Position[axis], b.Vertices[j].Position[axis]);
                ASSERT_EQ(vertex.Normal[axis], b.Vertices[j].Normal[axis]);
            }
            if (vertex.Position.x != 16.0f)
                continue;
            const auto [it, inserted] = shared.emplace(Quantize(vertex.Position), vertex.Normal);
            if (!inserted)
            {
                ++matches;
                EXPECT_NEAR(Mathematics::Vector3::Dot(it->second, vertex.Normal), 1.0f, 1e-5f);
            }
        }
    }
    EXPECT_GT(matches, 32u);
    EXPECT_EQ(incremental.RebuildDirtyBricks(), 0u);
}
