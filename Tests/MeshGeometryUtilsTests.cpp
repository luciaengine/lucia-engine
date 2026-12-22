#include "Assets/MeshGeometryUtils.h"
#include "Engine/Rendering/PrimitiveGenerator.h"

#include <cmath>
#include <limits>
#include <vector>

#include <gtest/gtest.h>

using namespace GameEngine;
using namespace GameEngine::Engine::Renderer;
using Mathematics::Matrix4x4;
using Mathematics::Vector2;
using Mathematics::Vector3;

namespace
{
void VerifyValidOutwardMesh(const Mesh& mesh, bool checkWinding = true)
{
    ASSERT_FALSE(mesh.Vertices.empty()) << mesh.Name;
    ASSERT_GE(mesh.Indices.size(), 3u) << mesh.Name;
    EXPECT_EQ(mesh.Indices.size() % 3u, 0u) << mesh.Name;

    for (const Vertex& v : mesh.Vertices)
    {
        for (int i = 0; i < 3; ++i)
        {
            EXPECT_TRUE(std::isfinite(v.Position[i])) << mesh.Name;
            EXPECT_TRUE(std::isfinite(v.Normal[i])) << mesh.Name;
        }
        const Vector3 n{v.Normal[0], v.Normal[1], v.Normal[2]};
        EXPECT_NEAR(n.Length(), 1.0f, 1.0e-2f) << mesh.Name;
    }

    for (size_t i = 0; i + 2 < mesh.Indices.size(); i += 3)
    {
        const uint32 i0 = mesh.Indices[i];
        const uint32 i1 = mesh.Indices[i + 1];
        const uint32 i2 = mesh.Indices[i + 2];
        ASSERT_LT(i0, mesh.Vertices.size());
        ASSERT_LT(i1, mesh.Vertices.size());
        ASSERT_LT(i2, mesh.Vertices.size());

        if (checkWinding)
        {
            const Vector3 p0{mesh.Vertices[i0].Position[0], mesh.Vertices[i0].Position[1], mesh.Vertices[i0].Position[2]};
            const Vector3 p1{mesh.Vertices[i1].Position[0], mesh.Vertices[i1].Position[1], mesh.Vertices[i1].Position[2]};
            const Vector3 p2{mesh.Vertices[i2].Position[0], mesh.Vertices[i2].Position[1], mesh.Vertices[i2].Position[2]};
            const Vector3 faceCross = Vector3::Cross(p1 - p0, p2 - p0);
            if (faceCross.LengthSquared() > 1.0e-10f)
            {
                const Vector3 avgN{
                    mesh.Vertices[i0].Normal[0] + mesh.Vertices[i1].Normal[0] + mesh.Vertices[i2].Normal[0],
                    mesh.Vertices[i0].Normal[1] + mesh.Vertices[i1].Normal[1] + mesh.Vertices[i2].Normal[1],
                    mesh.Vertices[i0].Normal[2] + mesh.Vertices[i1].Normal[2] + mesh.Vertices[i2].Normal[2]};
                EXPECT_GT(Vector3::Dot(faceCross, avgN), 0.0f) << mesh.Name;
            }
        }
    }
}

TEST(MeshGeometryUtilsTests, MergeAndWeldDeduplicateSharedVertices)
{
    const Mesh a = PrimitiveGenerator::GenerateCube(0.5f);
    Mesh b = PrimitiveGenerator::GenerateCube(0.5f);
    for (Vertex& v : b.Vertices)
        v.Position[0] += 2.0f;

    const std::vector<Mesh> pair = {a, b};
    const Mesh merged = MeshGeometryUtils::MergeMeshes(pair);
    EXPECT_EQ(merged.Vertices.size(), a.Vertices.size() + b.Vertices.size());
    EXPECT_EQ(merged.Indices.size(), a.Indices.size() + b.Indices.size());
    EXPECT_NEAR(merged.MaxBounds[0], 2.5f, 1.0e-4f);

    const Mesh welded = MeshGeometryUtils::WeldVertices(a, 1.0e-4f, true);
    EXPECT_EQ(welded.Vertices.size(), 8u);
    EXPECT_EQ(welded.Indices.size(), a.Indices.size());
}

TEST(MeshGeometryUtilsTests, RecomputeNormalsAndTangentsProduceUnitFrames)
{
    Mesh sphere = PrimitiveGenerator::GenerateSphere(1.0f, 12, 8);
    for (Vertex& v : sphere.Vertices)
    {
        v.Normal[0] = v.Normal[1] = v.Normal[2] = 0.0f;
        v.Tangent[0] = v.Tangent[1] = v.Tangent[2] = 0.0f;
    }
    MeshGeometryUtils::RecomputeNormals(sphere);
    MeshGeometryUtils::ComputeTangents(sphere);
    VerifyValidOutwardMesh(sphere, true);
}

TEST(MeshGeometryUtilsTests, TriangulatePolygon2DHandlesConcaveAndHoles)
{
    const std::vector<Vector2> outer = {
        {-2.0f, -2.0f}, {2.0f, -2.0f}, {2.0f, 2.0f}, {0.0f, 1.0f}, {-2.0f, 2.0f}};
    const std::vector<std::vector<Vector2>> holes = {
        {{-0.5f, -0.5f}, {0.5f, -0.5f}, {0.5f, 0.5f}, {-0.5f, 0.5f}}};

    std::vector<Vector2> allPts = outer;
    allPts.insert(allPts.end(), holes[0].begin(), holes[0].end());

    const std::vector<uint32> tris = MeshGeometryUtils::TriangulatePolygon2D(outer, holes);
    ASSERT_FALSE(tris.empty());
    ASSERT_EQ(tris.size() % 3u, 0u);

    double area = 0.0;
    for (size_t i = 0; i + 2 < tris.size(); i += 3)
    {
        const Vector2& a = allPts[tris[i]];
        const Vector2& b = allPts[tris[i + 1]];
        const Vector2& c = allPts[tris[i + 2]];
        area += 0.5 * std::abs((b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x));
    }
    // Outer concave pentagon area = 4*4 - 0.5*4*1 = 14.0; hole = 1*1 = 1.0 => 13.0
    EXPECT_NEAR(area, 13.0, 1.0e-3);
}

TEST(MeshGeometryUtilsTests, BuildConvexHull3DExcludesInteriorPointsAndIsOutward)
{
    const std::vector<Vector3> pts = {
        {-1, -1, -1}, {1, -1, -1}, {1, 1, -1}, {-1, 1, -1},
        {-1, -1, 1},  {1, -1, 1},  {1, 1, 1},  {-1, 1, 1},
        {0, 0, 0},    {0.2f, -0.3f, 0.1f}};
    const Mesh hull = MeshGeometryUtils::BuildConvexHull3D(pts);
    VerifyValidOutwardMesh(hull, true);
    EXPECT_EQ(hull.Indices.size(), 36u); // 12 triangles on a cube
    EXPECT_NEAR(hull.MinBounds[0], -1.0f, 1.0e-4f);
    EXPECT_NEAR(hull.MaxBounds[0], 1.0f, 1.0e-4f);
}

TEST(MeshGeometryUtilsTests, ClipMeshDecalClipsToProjectorOBB)
{
    const Mesh plane = PrimitiveGenerator::GeneratePlane(5.0f);
    const Matrix4x4 worldToLocal = Matrix4x4::Translation(Vector3{0.0f, 0.0f, 0.0f});
    const Vector3 halfExtents{1.0f, 1.0f, 1.0f};

    const Mesh decal = MeshGeometryUtils::ClipMeshDecal(plane, worldToLocal, halfExtents);
    VerifyValidOutwardMesh(decal, true);
    EXPECT_GE(decal.MinBounds[0], -1.001f);
    EXPECT_LE(decal.MaxBounds[0], 1.001f);
    EXPECT_GE(decal.MinBounds[2], -1.001f);
    EXPECT_LE(decal.MaxBounds[2], 1.001f);
    for (const Vertex& v : decal.Vertices)
    {
        EXPECT_GE(v.TexCoords[0], -1.0e-4f);
        EXPECT_LE(v.TexCoords[0], 1.0001f);
    }
}

TEST(MeshGeometryUtilsTests, ClipMeshDecalUsesProjectorXZPlaneAndRejectsInvalidInputs)
{
    Mesh triangle{};
    triangle.Vertices = {
        Vertex{{-2.0f, 0.0f, -2.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
        Vertex{{2.0f, 0.0f, -2.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
        Vertex{{-2.0f, 0.0f, 2.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
    };
    triangle.Indices = {0u, 1u, 2u};
    const Matrix4x4 identity = Matrix4x4::Identity();
    const Vector3 halfExtents{1.0f, 1.0f, 1.0f};
    const Mesh decal = MeshGeometryUtils::ClipMeshDecal(triangle, identity, halfExtents);
    ASSERT_FALSE(decal.Vertices.empty());
    for (const Vertex& vertex : decal.Vertices)
    {
        EXPECT_NEAR(vertex.TexCoords[0], vertex.Position[0] * 0.5f + 0.5f, 1.0e-4f);
        EXPECT_NEAR(vertex.TexCoords[1], -vertex.Position[2] * 0.5f + 0.5f, 1.0e-4f);
        EXPECT_NEAR(vertex.Normal[1], 1.0f, 1.0e-4f);
    }

    EXPECT_TRUE(MeshGeometryUtils::ClipMeshDecal(Mesh{}, identity, halfExtents).Vertices.empty());
    EXPECT_TRUE(MeshGeometryUtils::ClipMeshDecal(triangle, Matrix4x4(glm::mat4(0.0f)), halfExtents).Vertices.empty());
    EXPECT_TRUE(MeshGeometryUtils::ClipMeshDecal(triangle, identity, Vector3{0.0f, 1.0f, 1.0f}).Vertices.empty());
    EXPECT_TRUE(MeshGeometryUtils::ClipMeshDecal(triangle, identity, Vector3{-1.0f, 1.0f, 1.0f}).Vertices.empty());
    EXPECT_TRUE(MeshGeometryUtils::ClipMeshDecal(triangle, identity,
                                                Vector3{std::numeric_limits<float>::quiet_NaN(), 1.0f, 1.0f})
                    .Vertices.empty());

    Mesh invalidIndices = triangle;
    invalidIndices.Indices = {0u, 1u, 9u};
    EXPECT_TRUE(MeshGeometryUtils::ClipMeshDecal(invalidIndices, identity, halfExtents).Vertices.empty());
}

TEST(MeshGeometryUtilsTests, ClipMeshDecalInterpolatesAndNormalizesSkinInfluences)
{
    Mesh triangle{};
    triangle.Vertices = {
        Vertex{{-2.0f, 0.0f, -2.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f}, {0.0f, 0.0f, 0.0f, 1.0f}},
        Vertex{{2.0f, 0.0f, -2.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f}, {0.0f, 0.0f, 0.0f, 1.0f}},
        Vertex{{-2.0f, 0.0f, 2.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f}, {0.0f, 0.0f, 0.0f, 1.0f}},
    };
    triangle.Indices = {0u, 1u, 2u};
    triangle.Skinned = true;
    triangle.Joints0 = {1u, 0u, 0u, 0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u};
    triangle.Weights0 = {1.0f, 0.0f, 0.0f, 0.0f,
                         0.5f, 0.2f, 0.2f, 0.1f,
                         0.4f, 0.3f, 0.2f, 0.1f};
    triangle.Joints1 = {0u, 0u, 0u, 0u, 9u, 10u, 11u, 12u, 13u, 14u, 15u, 16u};
    triangle.Weights1 = {0.0f, 0.0f, 0.0f, 0.0f,
                         0.0f, 0.0f, 0.0f, 0.0f,
                         0.0f, 0.0f, 0.0f, 0.0f};

    const Mesh decal = MeshGeometryUtils::ClipMeshDecal(triangle, Matrix4x4::Identity(), Vector3{1.0f, 1.0f, 1.0f});
    ASSERT_FALSE(decal.Vertices.empty());
    EXPECT_TRUE(decal.IsSkinned());
    EXPECT_TRUE(decal.HasSkinning1());
    ASSERT_EQ(decal.Joints0.size(), decal.Vertices.size() * 4u);
    ASSERT_EQ(decal.Weights0.size(), decal.Vertices.size() * 4u);
    ASSERT_EQ(decal.Joints1.size(), decal.Vertices.size() * 4u);
    ASSERT_EQ(decal.Weights1.size(), decal.Vertices.size() * 4u);

    bool sawInterpolatedInfluence = false;
    for (size_t vertexIndex = 0; vertexIndex < decal.Vertices.size(); ++vertexIndex)
    {
        float totalWeight = 0.0f;
        bool hasJoint1 = false;
        bool hasJoint2 = false;
        for (size_t k = 0; k < 4; ++k)
        {
            totalWeight += decal.Weights0[vertexIndex * 4u + k] + decal.Weights1[vertexIndex * 4u + k];
            hasJoint1 = hasJoint1 || (decal.Joints0[vertexIndex * 4u + k] == 1u && decal.Weights0[vertexIndex * 4u + k] > 0.0f);
            hasJoint2 = hasJoint2 || (decal.Joints0[vertexIndex * 4u + k] == 2u && decal.Weights0[vertexIndex * 4u + k] > 0.0f);
        }
        EXPECT_NEAR(totalWeight, 1.0f, 1.0e-4f);
        sawInterpolatedInfluence = sawInterpolatedInfluence || (hasJoint1 && hasJoint2);
    }
    EXPECT_TRUE(sawInterpolatedInfluence);
}

TEST(MeshGeometryUtilsTests, ExtractCreaseAndWireframeEdgesOnCube)
{
    const Mesh cube = PrimitiveGenerator::GenerateCube(0.5f);
    const std::vector<Vector3> creases = MeshGeometryUtils::ExtractCreaseEdges(cube, 15.0f);
    EXPECT_EQ(creases.size(), 24u); // 12 cube edges * 2 endpoints

    const std::vector<Vector3> wire = MeshGeometryUtils::ExtractWireframeEdges(cube);
    EXPECT_GE(wire.size(), 24u);
}

TEST(MeshGeometryUtilsTests, BakeMeshDistanceFieldProducesNegativeInsideAndPositiveOutside)
{
    const Mesh cube = PrimitiveGenerator::GenerateCube(1.0f);
    const MeshDistanceFieldGrid sdf = MeshGeometryUtils::BakeMeshDistanceField(cube, 12, 0.5f);
    ASSERT_EQ(sdf.DimX, 12u);
    EXPECT_LT(sdf.Sample(Vector3{0.0f, 0.0f, 0.0f}), -0.5f);
    EXPECT_NEAR(sdf.Sample(Vector3{1.0f, 0.0f, 0.0f}), 0.0f, 0.25f);
    EXPECT_GT(sdf.Sample(Vector3{1.45f, 0.0f, 0.0f}), 0.25f);
}

TEST(MeshGeometryUtilsTests, MarchingCubesExtractsWatertightSphereIsoSurface)
{
    VoxelGrid grid;
    grid.Origin = Vector3{-1.5f, -1.5f, -1.5f};
    grid.VoxelSize = 0.2f;
    grid.DimX = grid.DimY = grid.DimZ = 16;
    grid.Values.resize(16u * 16u * 16u);

    constexpr float32 radius = 1.0f;
    for (uint32 z = 0; z < 16; ++z)
    {
        for (uint32 y = 0; y < 16; ++y)
        {
            for (uint32 x = 0; x < 16; ++x)
            {
                const Vector3 p = grid.Origin + Vector3{static_cast<float32>(x), static_cast<float32>(y),
                                                        static_cast<float32>(z)} *
                                                    grid.VoxelSize;
                grid.Set(x, y, z, p.Length() - radius);
            }
        }
    }

    const Mesh iso = MeshGeometryUtils::ExtractMarchingCubesMesh(grid, 0.0f);
    VerifyValidOutwardMesh(iso, true);
    for (const Vertex& v : iso.Vertices)
    {
        const float32 r = Vector3{v.Position[0], v.Position[1], v.Position[2]}.Length();
        EXPECT_NEAR(r, radius, 0.15f);
    }
}

TEST(MeshGeometryUtilsTests, AllExpandedProceduralPrimitivesAreValidOutwardMeshes)
{
    VerifyValidOutwardMesh(PrimitiveGenerator::GenerateRoundedBox({0.6f, 0.4f, 0.5f}, 0.1f, 3));
    VerifyValidOutwardMesh(PrimitiveGenerator::GenerateCylinder(0.4f, 0.6f, 1.5f, 24, 2, false));
    VerifyValidOutwardMesh(PrimitiveGenerator::GenerateCone(0.5f, 1.2f, 24, 2, false));
    VerifyValidOutwardMesh(PrimitiveGenerator::GenerateTorus(0.6f, 0.2f, 12, 24));
    VerifyValidOutwardMesh(PrimitiveGenerator::GenerateTorusKnot(0.5f, 0.1f, 48, 8, 2, 3));
    VerifyValidOutwardMesh(PrimitiveGenerator::GenerateRing(0.25f, 0.6f, 24));
    VerifyValidOutwardMesh(PrimitiveGenerator::GenerateCircle(0.5f, 24));
    VerifyValidOutwardMesh(PrimitiveGenerator::GenerateIcosahedron(0.75f, 1));
    VerifyValidOutwardMesh(PrimitiveGenerator::GenerateOctahedron(0.75f, 1));

    const std::vector<Vector2> latheProfile = {{0.2f, -0.5f}, {0.5f, 0.0f}, {0.3f, 0.5f}};
    VerifyValidOutwardMesh(PrimitiveGenerator::GenerateLathe(latheProfile, 16), false);

    const std::vector<Vector3> tubePath = {{0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {1.0f, 1.5f, 0.0f}};
    VerifyValidOutwardMesh(PrimitiveGenerator::GenerateTube(tubePath, 0.15f, 10, false));

    const std::vector<Vector2> shapeOuter = {{-1.0f, -1.0f}, {1.0f, -1.0f}, {1.0f, 1.0f}, {-1.0f, 1.0f}};
    const std::vector<std::vector<Vector2>> shapeHole = {{{-0.4f, -0.4f}, {0.4f, -0.4f}, {0.4f, 0.4f}, {-0.4f, 0.4f}}};
    VerifyValidOutwardMesh(PrimitiveGenerator::GenerateShapeMesh(shapeOuter, shapeHole));
    VerifyValidOutwardMesh(PrimitiveGenerator::GenerateExtrudedMesh(shapeOuter, 0.5f, shapeHole));
}

TEST(MeshGeometryUtilsTests, TriangulatePolygon2DWithCwHoleBridgeHandlesReflexVertex)
{
    // Outer CCW polygon with an inward reflex spike R=(1.0, -0.2) inside CW triangle (M=(0,0), I=(2,0), P=(2,-2)).
    const std::vector<Vector2> outerWithSpike = {
        {-2.0f, -2.0f},
        { 2.0f, -2.0f},
        { 1.0f, -0.2f},
        { 2.0f,  2.0f},
        {-2.0f,  2.0f},
    };
    const std::vector<std::vector<Vector2>> holes = {
        {{-0.5f, -0.5f}, {0.0f, 0.0f}, {-0.5f, 0.5f}, {-1.0f, 0.0f}},
    };

    const std::vector<uint32> tris = MeshGeometryUtils::TriangulatePolygon2D(outerWithSpike, holes);
    ASSERT_FALSE(tris.empty());
    ASSERT_EQ(tris.size() % 3u, 0u);

    std::vector<Vector2> all = outerWithSpike;
    for (const auto& h : holes)
        all.insert(all.end(), h.begin(), h.end());

    auto signedArea = [](const std::vector<Vector2>& r) {
        double a = 0.0;
        for (size_t i = 0; i < r.size(); ++i)
        {
            const Vector2& p = r[i];
            const Vector2& q = r[(i + 1) % r.size()];
            a += double(p.x) * q.y - double(q.x) * p.y;
        }
        return 0.5 * a;
    };
    const double expected = std::abs(signedArea(outerWithSpike)) - std::abs(signedArea(holes[0]));
    double got = 0.0;
    for (size_t i = 0; i < tris.size(); i += 3)
    {
        const Vector2& a = all[tris[i + 0]];
        const Vector2& b = all[tris[i + 1]];
        const Vector2& c = all[tris[i + 2]];
        got += 0.5 * std::abs(double(b.x - a.x) * (c.y - a.y) - double(b.y - a.y) * (c.x - a.x));
    }
    EXPECT_NEAR(got, expected, 1.0e-3);
}

TEST(MeshGeometryUtilsTests, WeldVerticesCrossesCellBoundaryAndBoundsChecksIndices)
{
    Mesh m;
    Vertex v0{};
    v0.Position[0] = 0.00049f;
    v0.Normal[2] = 1.0f;
    Vertex v1{};
    v1.Position[0] = 0.00051f; // dist 0.00002 < 0.001, straddles 0.5 * 0.001 cell boundary
    v1.Normal[2] = 1.0f;
    Vertex v2{};
    v2.Position[1] = 1.0f;
    v2.Normal[2] = 1.0f;
    m.Vertices = {v0, v1, v2};
    m.Indices = {0u, 1u, 2u, 0u, 999u, 2u}; // includes out-of-range index 999

    const Mesh welded = MeshGeometryUtils::WeldVertices(m, 0.001f, true);
    EXPECT_EQ(welded.Vertices.size(), 2u);
    EXPECT_TRUE(welded.Indices.empty());

    const MeshDistanceFieldGrid sdf = MeshGeometryUtils::BakeMeshDistanceField(m, 4u, 0.1f);
    EXPECT_EQ(sdf.DimX, 4u);
}

} // namespace
