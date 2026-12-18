#include "Engine/LevelDesign/LevelMeshConversion.h"
#include "LevelDesign/SdfModel.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3F64.h"
#include "Types/Types.h"

#include <gtest/gtest.h>

#include <cmath>
#include <limits>

namespace GameEngine::LevelDesign
{
namespace
{

using Mathematics::Vector3;
using Mathematics::Vector3F64;

void ExpectClosedMesh(const SdfMeshResult& result)
{
    ASSERT_EQ(result.Status, SdfMeshStatus::Success);
    const auto& mesh = result.Mesh;
    ASSERT_FALSE(mesh.Empty());
    ASSERT_EQ(result.Normals.size(), mesh.Positions.size());

    struct EdgeIncidence
    {
        int DirectionSum = 0;
        uint32 Count = 0;
    };
    FastHashMap<uint64, EdgeIncidence> edges;
    for (const auto& face : mesh.Faces)
    {
        ASSERT_EQ(face.CornerCount, 3u);
        ASSERT_LE(static_cast<size_t>(face.FirstCorner) + 3u, mesh.Corners.size());
        for (uint32 corner = 0; corner < 3u; ++corner)
        {
            const uint32 a = mesh.Corners[face.FirstCorner + corner];
            const uint32 b = mesh.Corners[face.FirstCorner + ((corner + 1u) % 3u)];
            ASSERT_LT(a, mesh.Positions.size());
            ASSERT_LT(b, mesh.Positions.size());
            ASSERT_NE(a, b);
            const uint64 key = (static_cast<uint64>(std::min(a, b)) << 32u) | std::max(a, b);
            auto& incidence = edges[key];
            incidence.DirectionSum += a < b ? 1 : -1;
            ++incidence.Count;
        }
        const auto a = Vector3F64(mesh.Positions[mesh.Corners[face.FirstCorner]]);
        const auto b = Vector3F64(mesh.Positions[mesh.Corners[face.FirstCorner + 1u]]);
        const auto c = Vector3F64(mesh.Positions[mesh.Corners[face.FirstCorner + 2u]]);
        ASSERT_GT(Vector3F64::Cross(b - a, c - a).LengthSquared(), 0.0);
    }
    for (const auto& [edge, incidence] : edges)
    {
        EXPECT_EQ(incidence.Count, 2u) << edge;
        EXPECT_EQ(incidence.DirectionSum, 0) << edge;
    }
    for (const Vector3& normal : result.Normals)
        EXPECT_NEAR(normal.Length(), 1.0f, 1e-5f);
}

TEST(SdfModel, SphereAndGridAlignedBoxProduceClosedIndexedMeshes)
{
    const SdfMeshOptions options{.CellsAlongLongestAxis = 20};
    const auto sphere = ExtractSdfMesh(SdfField::Sphere({}, 1.0f), options);
    ExpectClosedMesh(sphere);
    ASSERT_EQ(sphere.Status, SdfMeshStatus::Success);
    for (size_t i = 0; i < sphere.Normals.size(); ++i)
        EXPECT_GT(Vector3::Dot(sphere.Mesh.Positions[i], sphere.Normals[i]), 0.75f);

    const auto box = ExtractSdfMesh(SdfField::Box({}, {1, 1, 1}), options);
    ExpectClosedMesh(box);
    ASSERT_EQ(box.Status, SdfMeshStatus::Success);
    const auto engineParts = SplitBuiltLevelMeshByMaterial(BuildLevelMesh(box.Mesh));
    ASSERT_EQ(engineParts.size(), 1u);
    EXPECT_EQ(engineParts[0].Indices.size(), box.Mesh.Corners.size());
}

TEST(SdfModel, BooleanOperationsKeepClosedSurfacesAndOrientCavityNormalsInward)
{
    const auto outer = SdfField::Sphere({}, 1.0f);
    const auto inner = SdfField::Sphere({}, 0.5f);
    const auto arm = SdfField::Box({0.75f, 0, 0}, {0.6f, 0.45f, 0.45f});
    const SdfMeshOptions options{.CellsAlongLongestAxis = 24};
    const auto unionField = outer.Union(arm);
    const auto overlap = outer.Intersection(arm);
    const auto hollow = outer.Difference(inner);
    EXPECT_LT(unionField.Sample({1.2f, 0, 0}), 0.0f);
    EXPECT_GT(overlap.Sample({1.2f, 0, 0}), 0.0f);
    EXPECT_GT(hollow.Sample({}), 0.0f);
    EXPECT_LT(hollow.Sample({0.7f, 0, 0}), 0.0f);

    ExpectClosedMesh(ExtractSdfMesh(unionField, options));
    ExpectClosedMesh(ExtractSdfMesh(overlap, options));
    const auto shell = ExtractSdfMesh(hollow, options);
    ExpectClosedMesh(shell);
    ASSERT_EQ(shell.Status, SdfMeshStatus::Success);
    size_t cavityVertices = 0;
    for (size_t i = 0; i < shell.Normals.size(); ++i)
        if (shell.Mesh.Positions[i].Length() < 0.6f)
        {
            ++cavityVertices;
            EXPECT_LT(Vector3::Dot(shell.Mesh.Positions[i], shell.Normals[i]), -0.3f);
        }
    EXPECT_GT(cavityVertices, 0u);
}

TEST(SdfModel, ComposesPrimitiveTransformsAndPreservesTheTorusHole)
{
    const auto capsule = SdfField::Capsule({0, -1, 0}, {0, 1, 0}, 0.25f)
        .Rotated(Mathematics::Quaternion::FromAxisAngle({0, 0, 1}, 1.57079632679f))
        .Scaled(2.0f).Translated({1, 2, 3});
    EXPECT_LT(capsule.Sample({2, 2, 3}), 0.0f);
    EXPECT_GT(capsule.Sample({1, 3, 3}), 0.0f);

    const auto torus = SdfField::Torus({}, 1.0f, 0.3f);
    EXPECT_GT(torus.Sample({}), 0.0f);
    EXPECT_LT(torus.Sample({1, 0, 0}), 0.0f);
    ExpectClosedMesh(ExtractSdfMesh(torus, {.CellsAlongLongestAxis = 24}));
}

TEST(SdfModel, EmptyAndRefusedFieldsPublishNoPartialMesh)
{
    const auto sphere = SdfField::Sphere({}, 1.0f);
    const SdfMeshOptions options{.CellsAlongLongestAxis = 12};
    EXPECT_EQ(ExtractSdfMesh(sphere.Difference(sphere), options).Status, SdfMeshStatus::Empty);
    EXPECT_EQ(ExtractSdfMesh(sphere.Intersection(sphere.Translated({2, 0, 0})).Translated({2, 0, 0}), options).Status,
              SdfMeshStatus::Empty);
    EXPECT_EQ(ExtractSdfMesh(SdfField::Sphere({}, 0), options).Status, SdfMeshStatus::InvalidField);
    EXPECT_EQ(ExtractSdfMesh(sphere, {.CellsAlongLongestAxis = 129}).Status, SdfMeshStatus::InvalidOptions);

    const auto budget = ExtractSdfMesh(sphere, {.CellsAlongLongestAxis = 12, .MaximumTriangles = 1});
    EXPECT_EQ(budget.Status, SdfMeshStatus::TriangleBudgetExceeded);
    EXPECT_TRUE(budget.Mesh.Positions.empty());
    EXPECT_TRUE(budget.Mesh.Corners.empty());
    EXPECT_TRUE(budget.Normals.empty());

    const Mathematics::AABB bound{{-1, -1, -1}, {1, 1, 1}};
    const auto unbounded = SdfField::Custom(bound, [](const Vector3&) { return -1.0f; });
    EXPECT_EQ(ExtractSdfMesh(unbounded, options).Status, SdfMeshStatus::BoundaryContact);
    const auto invalid = SdfField::Custom(bound, [](const Vector3&) {
        return std::numeric_limits<float32>::quiet_NaN();
    });
    EXPECT_EQ(ExtractSdfMesh(invalid.Union(sphere), options).Status, SdfMeshStatus::NonFiniteSample);

    const auto gridCannotMove = SdfField::Sphere({1e8f, 0, 0}, 16.0f);
    EXPECT_EQ(ExtractSdfMesh(gridCannotMove, options).Status, SdfMeshStatus::DegenerateSurface);
}

} // namespace
} // namespace GameEngine::LevelDesign
