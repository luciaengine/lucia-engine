#include "Physics/GeometryCollection.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::Physics;

namespace
{

constexpr float32 kPi = 3.14159265358979323846f;

void AppendQuad(
    FractureTriangleMesh& mesh,
    const Vector3& p0,
    const Vector3& p1,
    const Vector3& p2,
    const Vector3& p3,
    const Vector3& normal)
{
    const uint32 base = static_cast<uint32>(mesh.Positions.size());
    mesh.Positions.push_back(p0);
    mesh.Positions.push_back(p1);
    mesh.Positions.push_back(p2);
    mesh.Positions.push_back(p3);
    mesh.Normals.push_back(normal);
    mesh.Normals.push_back(normal);
    mesh.Normals.push_back(normal);
    mesh.Normals.push_back(normal);
    mesh.UVs.push_back(Vector2(0.0f, 0.0f));
    mesh.UVs.push_back(Vector2(1.0f, 0.0f));
    mesh.UVs.push_back(Vector2(1.0f, 1.0f));
    mesh.UVs.push_back(Vector2(0.0f, 1.0f));
    mesh.Indices.push_back(base + 0u);
    mesh.Indices.push_back(base + 1u);
    mesh.Indices.push_back(base + 2u);
    mesh.Indices.push_back(base + 0u);
    mesh.Indices.push_back(base + 2u);
    mesh.Indices.push_back(base + 3u);
}

FractureTriangleMesh MakeCubeHardNormals(const Vector3& bMin, const Vector3& bMax)
{
    FractureTriangleMesh mesh{};
    const Vector3 c000(bMin.x, bMin.y, bMin.z);
    const Vector3 c100(bMax.x, bMin.y, bMin.z);
    const Vector3 c110(bMax.x, bMax.y, bMin.z);
    const Vector3 c010(bMin.x, bMax.y, bMin.z);
    const Vector3 c001(bMin.x, bMin.y, bMax.z);
    const Vector3 c101(bMax.x, bMin.y, bMax.z);
    const Vector3 c111(bMax.x, bMax.y, bMax.z);
    const Vector3 c011(bMin.x, bMax.y, bMax.z);

    AppendQuad(mesh, c000, c010, c110, c100, Vector3(0.0f, 0.0f, -1.0f));
    AppendQuad(mesh, c001, c101, c111, c011, Vector3(0.0f, 0.0f, 1.0f));
    AppendQuad(mesh, c000, c001, c011, c010, Vector3(-1.0f, 0.0f, 0.0f));
    AppendQuad(mesh, c100, c110, c111, c101, Vector3(1.0f, 0.0f, 0.0f));
    AppendQuad(mesh, c000, c100, c101, c001, Vector3(0.0f, -1.0f, 0.0f));
    AppendQuad(mesh, c010, c011, c111, c110, Vector3(0.0f, 1.0f, 0.0f));
    return mesh;
}

FractureTriangleMesh MakeCubeSharedVertices(const Vector3& bMin, const Vector3& bMax)
{
    FractureTriangleMesh mesh{};
    mesh.Positions = {
        {bMin.x, bMin.y, bMin.z}, // 0
        {bMax.x, bMin.y, bMin.z}, // 1
        {bMax.x, bMax.y, bMin.z}, // 2
        {bMin.x, bMax.y, bMin.z}, // 3
        {bMin.x, bMin.y, bMax.z}, // 4
        {bMax.x, bMin.y, bMax.z}, // 5
        {bMax.x, bMax.y, bMax.z}, // 6
        {bMin.x, bMax.y, bMax.z}, // 7
    };
    const Vector3 center = (bMin + bMax) * 0.5f;
    for (const Vector3& p : mesh.Positions)
    {
        mesh.Normals.push_back((p - center).NormalizeOr(Vector3(0.0f, 1.0f, 0.0f)));
        mesh.UVs.push_back(Vector2(p.x, p.y));
    }
    mesh.Indices = {
        0u, 3u, 2u, 0u, 2u, 1u, // -Z
        4u, 5u, 6u, 4u, 6u, 7u, // +Z
        0u, 4u, 7u, 0u, 7u, 3u, // -X
        1u, 2u, 6u, 1u, 6u, 5u, // +X
        0u, 1u, 5u, 0u, 5u, 4u, // -Y
        3u, 7u, 6u, 3u, 6u, 2u, // +Y
    };
    return mesh;
}

FractureTriangleMesh MakeOctahedron(const float32 radius)
{
    FractureTriangleMesh mesh{};
    const Vector3 px(radius, 0.0f, 0.0f);
    const Vector3 nx(-radius, 0.0f, 0.0f);
    const Vector3 py(0.0f, radius, 0.0f);
    const Vector3 ny(0.0f, -radius, 0.0f);
    const Vector3 pz(0.0f, 0.0f, radius);
    const Vector3 nz(0.0f, 0.0f, -radius);

    const Vector3 xs[2] = {nx, px};
    const Vector3 ys[2] = {ny, py};
    const Vector3 zs[2] = {nz, pz};

    for (const Vector3& vx : xs)
    {
        for (const Vector3& vy : ys)
        {
            for (const Vector3& vz : zs)
            {
                const Vector3 outwardDir = (vx + vy + vz).NormalizeOr(Vector3(0.0f, 1.0f, 0.0f));
                Vector3 a = vx;
                Vector3 b = vy;
                Vector3 c = vz;
                if (Vector3::Dot(Vector3::Cross(b - a, c - a), outwardDir) < 0.0f)
                    std::swap(b, c);
                const Vector3 n = Vector3::Cross(b - a, c - a).NormalizeOr(outwardDir);
                const uint32 base = static_cast<uint32>(mesh.Positions.size());
                mesh.Positions.push_back(a);
                mesh.Positions.push_back(b);
                mesh.Positions.push_back(c);
                mesh.Normals.push_back(n);
                mesh.Normals.push_back(n);
                mesh.Normals.push_back(n);
                mesh.UVs.push_back(Vector2(0.0f, 0.0f));
                mesh.UVs.push_back(Vector2(1.0f, 0.0f));
                mesh.UVs.push_back(Vector2(0.5f, 1.0f));
                mesh.Indices.push_back(base + 0u);
                mesh.Indices.push_back(base + 1u);
                mesh.Indices.push_back(base + 2u);
            }
        }
    }
    return mesh;
}

FractureTriangleMesh MakeCylinder(const float32 radius, const float32 height, const uint32 segments)
{
    FractureTriangleMesh mesh{};
    const float32 halfH = height * 0.5f;
    const Vector3 topCenter(0.0f, halfH, 0.0f);
    const Vector3 botCenter(0.0f, -halfH, 0.0f);

    for (uint32 i = 0u; i < segments; ++i)
    {
        const float32 a0 = (2.0f * kPi * static_cast<float32>(i)) / static_cast<float32>(segments);
        const float32 a1 = (2.0f * kPi * static_cast<float32>((i + 1u) % segments)) / static_cast<float32>(segments);
        const float32 c0 = std::cos(a0);
        const float32 s0 = std::sin(a0);
        const float32 c1 = std::cos(a1);
        const float32 s1 = std::sin(a1);

        const Vector3 b0(radius * c0, -halfH, radius * s0);
        const Vector3 b1(radius * c1, -halfH, radius * s1);
        const Vector3 t0(radius * c0, halfH, radius * s0);
        const Vector3 t1(radius * c1, halfH, radius * s1);

        // Side quad (CCW outward: b1 -> b0 -> t0 -> t1).
        const Vector3 n1(c1, 0.0f, s1);
        const Vector3 n0(c0, 0.0f, s0);
        const uint32 sBase = static_cast<uint32>(mesh.Positions.size());
        mesh.Positions.push_back(b1);
        mesh.Positions.push_back(b0);
        mesh.Positions.push_back(t0);
        mesh.Positions.push_back(t1);
        mesh.Normals.push_back(n1);
        mesh.Normals.push_back(n0);
        mesh.Normals.push_back(n0);
        mesh.Normals.push_back(n1);
        mesh.UVs.push_back(Vector2(static_cast<float32>(i + 1u) / static_cast<float32>(segments), 0.0f));
        mesh.UVs.push_back(Vector2(static_cast<float32>(i) / static_cast<float32>(segments), 0.0f));
        mesh.UVs.push_back(Vector2(static_cast<float32>(i) / static_cast<float32>(segments), 1.0f));
        mesh.UVs.push_back(Vector2(static_cast<float32>(i + 1u) / static_cast<float32>(segments), 1.0f));
        mesh.Indices.push_back(sBase + 0u);
        mesh.Indices.push_back(sBase + 1u);
        mesh.Indices.push_back(sBase + 2u);
        mesh.Indices.push_back(sBase + 0u);
        mesh.Indices.push_back(sBase + 2u);
        mesh.Indices.push_back(sBase + 3u);

        // Top cap (+Y).
        const uint32 tBase = static_cast<uint32>(mesh.Positions.size());
        mesh.Positions.push_back(topCenter);
        mesh.Positions.push_back(t1);
        mesh.Positions.push_back(t0);
        mesh.Normals.push_back(Vector3(0.0f, 1.0f, 0.0f));
        mesh.Normals.push_back(Vector3(0.0f, 1.0f, 0.0f));
        mesh.Normals.push_back(Vector3(0.0f, 1.0f, 0.0f));
        mesh.UVs.push_back(Vector2(0.5f, 0.5f));
        mesh.UVs.push_back(Vector2(0.5f + 0.5f * c1, 0.5f + 0.5f * s1));
        mesh.UVs.push_back(Vector2(0.5f + 0.5f * c0, 0.5f + 0.5f * s0));
        mesh.Indices.push_back(tBase + 0u);
        mesh.Indices.push_back(tBase + 1u);
        mesh.Indices.push_back(tBase + 2u);

        // Bottom cap (-Y).
        const uint32 bBase = static_cast<uint32>(mesh.Positions.size());
        mesh.Positions.push_back(botCenter);
        mesh.Positions.push_back(b0);
        mesh.Positions.push_back(b1);
        mesh.Normals.push_back(Vector3(0.0f, -1.0f, 0.0f));
        mesh.Normals.push_back(Vector3(0.0f, -1.0f, 0.0f));
        mesh.Normals.push_back(Vector3(0.0f, -1.0f, 0.0f));
        mesh.UVs.push_back(Vector2(0.5f, 0.5f));
        mesh.UVs.push_back(Vector2(0.5f + 0.5f * c0, 0.5f + 0.5f * s0));
        mesh.UVs.push_back(Vector2(0.5f + 0.5f * c1, 0.5f + 0.5f * s1));
        mesh.Indices.push_back(bBase + 0u);
        mesh.Indices.push_back(bBase + 1u);
        mesh.Indices.push_back(bBase + 2u);
    }

    return mesh;
}

FractureTriangleMesh MakeExtrudedPolygonZ(
    const std::vector<Vector2>& outlineCcw,
    const std::vector<uint32>& capTris,
    const float32 z0,
    const float32 z1)
{
    FractureTriangleMesh mesh{};
    const size_t n = outlineCcw.size();

    // Front (+Z) and back (-Z) caps.
    for (size_t t = 0u; t + 2u < capTris.size(); t += 3u)
    {
        const Vector2& a = outlineCcw[capTris[t + 0u]];
        const Vector2& b = outlineCcw[capTris[t + 1u]];
        const Vector2& c = outlineCcw[capTris[t + 2u]];

        const uint32 fBase = static_cast<uint32>(mesh.Positions.size());
        mesh.Positions.push_back(Vector3(a.x, a.y, z1));
        mesh.Positions.push_back(Vector3(b.x, b.y, z1));
        mesh.Positions.push_back(Vector3(c.x, c.y, z1));
        mesh.Normals.push_back(Vector3(0.0f, 0.0f, 1.0f));
        mesh.Normals.push_back(Vector3(0.0f, 0.0f, 1.0f));
        mesh.Normals.push_back(Vector3(0.0f, 0.0f, 1.0f));
        mesh.UVs.push_back(a);
        mesh.UVs.push_back(b);
        mesh.UVs.push_back(c);
        mesh.Indices.push_back(fBase + 0u);
        mesh.Indices.push_back(fBase + 1u);
        mesh.Indices.push_back(fBase + 2u);

        const uint32 bBase = static_cast<uint32>(mesh.Positions.size());
        mesh.Positions.push_back(Vector3(a.x, a.y, z0));
        mesh.Positions.push_back(Vector3(c.x, c.y, z0));
        mesh.Positions.push_back(Vector3(b.x, b.y, z0));
        mesh.Normals.push_back(Vector3(0.0f, 0.0f, -1.0f));
        mesh.Normals.push_back(Vector3(0.0f, 0.0f, -1.0f));
        mesh.Normals.push_back(Vector3(0.0f, 0.0f, -1.0f));
        mesh.UVs.push_back(a);
        mesh.UVs.push_back(c);
        mesh.UVs.push_back(b);
        mesh.Indices.push_back(bBase + 0u);
        mesh.Indices.push_back(bBase + 1u);
        mesh.Indices.push_back(bBase + 2u);
    }

    // Perimeter side walls.
    for (size_t i = 0u; i < n; ++i)
    {
        const Vector2& p0 = outlineCcw[i];
        const Vector2& p1 = outlineCcw[(i + 1u) % n];
        const Vector3 nVec = Vector3(p1.y - p0.y, -(p1.x - p0.x), 0.0f).NormalizeOr(Vector3(1.0f, 0.0f, 0.0f));
        AppendQuad(
            mesh,
            Vector3(p0.x, p0.y, z0),
            Vector3(p1.x, p1.y, z0),
            Vector3(p1.x, p1.y, z1),
            Vector3(p0.x, p0.y, z1),
            nVec);
    }

    return mesh;
}

// Concave L-shape in XY extruded over Z in [0, 1]. Exact area = 3.0, volume = 3.0.
FractureTriangleMesh MakeConcaveLShapeMesh()
{
    const std::vector<Vector2> outline = {
        {0.0f, 0.0f}, // 0
        {2.0f, 0.0f}, // 1
        {2.0f, 1.0f}, // 2
        {1.0f, 1.0f}, // 3 (concave inner corner)
        {1.0f, 2.0f}, // 4
        {0.0f, 2.0f}, // 5
    };
    const std::vector<uint32> tris = {
        0u, 1u, 2u,
        0u, 2u, 3u,
        0u, 3u, 4u,
        0u, 4u, 5u,
    };
    return MakeExtrudedPolygonZ(outline, tris, 0.0f, 1.0f);
}

// Concave U-shape in XY extruded over Z in [0, 1]. Exact area = 5.0, volume = 5.0.
FractureTriangleMesh MakeConcaveUShapeMesh()
{
    const std::vector<Vector2> outline = {
        {0.0f, 0.0f}, // 0
        {3.0f, 0.0f}, // 1
        {3.0f, 2.0f}, // 2
        {2.0f, 2.0f}, // 3
        {2.0f, 1.0f}, // 4
        {1.0f, 1.0f}, // 5
        {1.0f, 2.0f}, // 6
        {0.0f, 2.0f}, // 7
    };
    const std::vector<uint32> tris = {
        0u, 1u, 4u,
        0u, 4u, 5u,
        0u, 5u, 7u,
        5u, 6u, 7u,
        1u, 2u, 3u,
        1u, 3u, 4u,
    };
    return MakeExtrudedPolygonZ(outline, tris, 0.0f, 1.0f);
}

FractureTriangleMesh PieceToTriangleMesh(const FracturePieceMesh& piece)
{
    FractureTriangleMesh tri{};
    tri.Positions.reserve(piece.vertices.size());
    for (const Vector3& v : piece.vertices)
        tri.Positions.push_back(v + piece.centroid);
    tri.Indices = piece.indices;
    return tri;
}

void VerifyAttributesFiniteAndComplete(const FractureTriangleMesh& mesh)
{
    ASSERT_EQ(mesh.Normals.size(), mesh.Positions.size());
    ASSERT_EQ(mesh.UVs.size(), mesh.Positions.size());
    EXPECT_EQ(mesh.Indices.size() % 3u, 0u);
    for (size_t i = 0u; i < mesh.Positions.size(); ++i)
    {
        EXPECT_TRUE(std::isfinite(mesh.Positions[i].x));
        EXPECT_TRUE(std::isfinite(mesh.Positions[i].y));
        EXPECT_TRUE(std::isfinite(mesh.Positions[i].z));
        EXPECT_TRUE(std::isfinite(mesh.Normals[i].x));
        EXPECT_TRUE(std::isfinite(mesh.Normals[i].y));
        EXPECT_TRUE(std::isfinite(mesh.Normals[i].z));
        EXPECT_TRUE(std::isfinite(mesh.UVs[i].x));
        EXPECT_TRUE(std::isfinite(mesh.UVs[i].y));
    }
}

void VerifySliceInvariants(
    const FractureTriangleMesh& source,
    const Vector3& planePoint,
    const Vector3& planeNormal,
    const float32 interiorUvScale,
    const MeshSliceResult& result,
    const float32 volumeTolerance = 1.0e-3f)
{
    ASSERT_TRUE(result.DidSlice);
    EXPECT_GT(result.CutArea, 0.0f);
    EXPECT_TRUE(std::isfinite(result.CutArea));

    VerifyAttributesFiniteAndComplete(result.Positive);
    VerifyAttributesFiniteAndComplete(result.Negative);

    EXPECT_TRUE(IsMeshClosedWatertight(result.Positive, 1.0e-4f));
    EXPECT_TRUE(IsMeshClosedWatertight(result.Negative, 1.0e-4f));

    const float32 origVol = ComputeSignedMeshVolume(source);
    const float32 posVol = ComputeSignedMeshVolume(result.Positive);
    const float32 negVol = ComputeSignedMeshVolume(result.Negative);
    EXPECT_GT(posVol, 0.0f);
    EXPECT_GT(negVol, 0.0f);
    EXPECT_NEAR(posVol + negVol, origVol, volumeTolerance);

    // Check that interior cap faces exist on both halves with finite non-zero UV span.
    const Vector3 unitN = planeNormal.Normalize();
    uint32 posCapTris = 0u;
    uint32 negCapTris = 0u;
    float32 uvSpanSq = 0.0f;
    const auto inspectCaps = [&](const FractureTriangleMesh& half, const Vector3& expectedN, uint32& outCount)
    {
        for (size_t t = 0u; t + 2u < half.Indices.size(); t += 3u)
        {
            const uint32 i0 = half.Indices[t + 0u];
            const uint32 i1 = half.Indices[t + 1u];
            const uint32 i2 = half.Indices[t + 2u];
            if (std::abs(Vector3::Dot(half.Positions[i0] - planePoint, unitN)) <= 1.0e-3f &&
                std::abs(Vector3::Dot(half.Positions[i1] - planePoint, unitN)) <= 1.0e-3f &&
                std::abs(Vector3::Dot(half.Positions[i2] - planePoint, unitN)) <= 1.0e-3f &&
                Vector3::Dot(half.Normals[i0], expectedN) > 0.99f)
            {
                ++outCount;
                const Vector2 d = half.UVs[i1] - half.UVs[i0];
                uvSpanSq = std::max(uvSpanSq, Vector2::Dot(d, d));
            }
        }
    };
    inspectCaps(result.Positive, unitN * -1.0f, posCapTris);
    inspectCaps(result.Negative, unitN, negCapTris);
    EXPECT_GT(posCapTris, 0u);
    EXPECT_GT(negCapTris, 0u);
    if (interiorUvScale > 0.0f)
        EXPECT_GT(uvSpanSq, 0.0f);
}

TEST(GeometryCollectionTests, LegacyVoronoiBoxCollectionStillConservesVolume)
{
    VoronoiFractureDesc desc{};
    desc.boundsMin = Vector3(-0.5f, 0.0f, -0.5f);
    desc.boundsMax = Vector3(0.5f, 1.0f, 0.5f);
    desc.seedCount = 10u;
    desc.randomSeed = 4242u;

    const GeometryCollectionAsset asset = BuildVoronoiBoxCollection(desc);
    EXPECT_EQ(asset.pieces.size(), 10u);
    EXPECT_NEAR(asset.TotalVolume(), 1.0f, 1.0e-3f);
    EXPECT_GE(asset.edges.size(), 10u);
}

TEST(GeometryCollectionTests, WatertightAndSignedVolumeHelpersValidateClosedAndOpenMeshes)
{
    const FractureTriangleMesh cubeShared = MakeCubeSharedVertices(Vector3(-0.5f, -0.5f, -0.5f), Vector3(0.5f, 0.5f, 0.5f));
    EXPECT_TRUE(IsMeshClosedWatertight(cubeShared));
    EXPECT_NEAR(ComputeSignedMeshVolume(cubeShared), 1.0f, 1.0e-4f);

    const FractureTriangleMesh cubeHard = MakeCubeHardNormals(Vector3(0.0f, 0.0f, 0.0f), Vector3(2.0f, 3.0f, 4.0f));
    EXPECT_TRUE(IsMeshClosedWatertight(cubeHard));
    EXPECT_NEAR(ComputeSignedMeshVolume(cubeHard), 24.0f, 1.0e-3f);

    const FractureTriangleMesh oct = MakeOctahedron(1.5f);
    EXPECT_TRUE(IsMeshClosedWatertight(oct));
    EXPECT_NEAR(ComputeSignedMeshVolume(oct), (4.0f / 3.0f) * 1.5f * 1.5f * 1.5f, 1.0e-3f);

    const FractureTriangleMesh cyl = MakeCylinder(1.0f, 2.0f, 24u);
    EXPECT_TRUE(IsMeshClosedWatertight(cyl));
    const float32 expectedCylVol = 24.0f * 0.5f * 1.0f * 1.0f * std::sin(2.0f * kPi / 24.0f) * 2.0f;
    EXPECT_NEAR(ComputeSignedMeshVolume(cyl), expectedCylVol, 1.0e-3f);

    const FractureTriangleMesh lShape = MakeConcaveLShapeMesh();
    EXPECT_TRUE(IsMeshClosedWatertight(lShape));
    EXPECT_NEAR(ComputeSignedMeshVolume(lShape), 3.0f, 1.0e-4f);

    // Open mesh (missing one face) must fail watertight check.
    FractureTriangleMesh openCube = cubeShared;
    openCube.Indices.resize(openCube.Indices.size() - 6u);
    EXPECT_FALSE(IsMeshClosedWatertight(openCube));

    // Empty mesh must fail watertight check and have zero volume.
    FractureTriangleMesh empty{};
    EXPECT_FALSE(IsMeshClosedWatertight(empty));
    EXPECT_FLOAT_EQ(ComputeSignedMeshVolume(empty), 0.0f);

    // Reversed winding yields negative signed volume.
    FractureTriangleMesh insideOut = cubeShared;
    for (size_t t = 0u; t + 2u < insideOut.Indices.size(); t += 3u)
        std::swap(insideOut.Indices[t + 1u], insideOut.Indices[t + 2u]);
    EXPECT_NEAR(ComputeSignedMeshVolume(insideOut), -1.0f, 1.0e-4f);
}

TEST(GeometryCollectionTests, SliceCubeHorizontalAndOblique)
{
    const FractureTriangleMesh cube = MakeCubeHardNormals(Vector3(-1.0f, -1.0f, -1.0f), Vector3(1.0f, 1.0f, 1.0f));

    const MeshSliceResult horiz = SliceClosedMeshByPlane(cube, Vector3(0.0f, 0.25f, 0.0f), Vector3(0.0f, 1.0f, 0.0f), 2.0f);
    VerifySliceInvariants(cube, Vector3(0.0f, 0.25f, 0.0f), Vector3(0.0f, 1.0f, 0.0f), 2.0f, horiz);
    EXPECT_NEAR(horiz.CutArea, 4.0f, 1.0e-3f);
    EXPECT_NEAR(ComputeSignedMeshVolume(horiz.Positive), 3.0f, 1.0e-3f);
    EXPECT_NEAR(ComputeSignedMeshVolume(horiz.Negative), 5.0f, 1.0e-3f);

    const Vector3 obliqueN(1.0f, 1.3f, 0.7f);
    const MeshSliceResult oblique = SliceClosedMeshByPlane(cube, Vector3(0.1f, -0.2f, 0.05f), obliqueN, 1.5f);
    VerifySliceInvariants(cube, Vector3(0.1f, -0.2f, 0.05f), obliqueN, 1.5f, oblique);

    // Shared-vertex cube sliced directly through two corners (vertices on plane).
    const FractureTriangleMesh sharedCube = MakeCubeSharedVertices(Vector3(0.0f, 0.0f, 0.0f), Vector3(1.0f, 1.0f, 1.0f));
    const MeshSliceResult diag = SliceClosedMeshByPlane(sharedCube, Vector3(0.5f, 0.5f, 0.5f), Vector3(1.0f, 1.0f, 0.0f), 1.0f);
    VerifySliceInvariants(sharedCube, Vector3(0.5f, 0.5f, 0.5f), Vector3(1.0f, 1.0f, 0.0f), 1.0f, diag);
    EXPECT_NEAR(diag.CutArea, std::sqrt(2.0f), 1.0e-3f);
    EXPECT_NEAR(ComputeSignedMeshVolume(diag.Positive), 0.5f, 1.0e-3f);
    EXPECT_NEAR(ComputeSignedMeshVolume(diag.Negative), 0.5f, 1.0e-3f);
}

TEST(GeometryCollectionTests, SliceOctahedronAndCylinder)
{
    const FractureTriangleMesh oct = MakeOctahedron(1.2f);
    const MeshSliceResult octSlice = SliceClosedMeshByPlane(oct, Vector3(0.0f, 0.15f, 0.0f), Vector3(0.2f, 1.0f, -0.1f), 1.0f);
    VerifySliceInvariants(oct, Vector3(0.0f, 0.15f, 0.0f), Vector3(0.2f, 1.0f, -0.1f), 1.0f, octSlice);

    const FractureTriangleMesh cyl = MakeCylinder(0.8f, 2.0f, 24u);
    const MeshSliceResult cylHoriz = SliceClosedMeshByPlane(cyl, Vector3(0.0f, 0.0f, 0.0f), Vector3(0.0f, 1.0f, 0.0f), 1.0f);
    VerifySliceInvariants(cyl, Vector3(0.0f, 0.0f, 0.0f), Vector3(0.0f, 1.0f, 0.0f), 1.0f, cylHoriz);
    const float32 expectedCapArea = 24.0f * 0.5f * 0.8f * 0.8f * std::sin(2.0f * kPi / 24.0f);
    EXPECT_NEAR(cylHoriz.CutArea, expectedCapArea, 1.0e-3f);

    const MeshSliceResult cylOblique = SliceClosedMeshByPlane(cyl, Vector3(0.1f, 0.0f, -0.05f), Vector3(0.6f, 0.8f, 0.3f), 1.0f);
    VerifySliceInvariants(cyl, Vector3(0.1f, 0.0f, -0.05f), Vector3(0.6f, 0.8f, 0.3f), 1.0f, cylOblique);
}

TEST(GeometryCollectionTests, SliceConcaveLShapeProducesConcaveCapsAndConservesVolume)
{
    const FractureTriangleMesh lShape = MakeConcaveLShapeMesh();

    // Slice perpendicular to Z: the cut cross-section itself is a 6-vertex concave L-polygon (area = 3.0).
    const MeshSliceResult zSlice = SliceClosedMeshByPlane(lShape, Vector3(0.5f, 0.5f, 0.4f), Vector3(0.0f, 0.0f, 1.0f), 1.0f);
    VerifySliceInvariants(lShape, Vector3(0.5f, 0.5f, 0.4f), Vector3(0.0f, 0.0f, 1.0f), 1.0f, zSlice);
    EXPECT_NEAR(zSlice.CutArea, 3.0f, 1.0e-3f);
    EXPECT_NEAR(ComputeSignedMeshVolume(zSlice.Positive), 1.8f, 1.0e-3f);
    EXPECT_NEAR(ComputeSignedMeshVolume(zSlice.Negative), 1.2f, 1.0e-3f);

    // Slice right along the coplanar horizontal shelf y = 1.0 (inner corner shelf on x in [1,2]).
    const MeshSliceResult shelfSlice = SliceClosedMeshByPlane(lShape, Vector3(0.5f, 1.0f, 0.5f), Vector3(0.0f, 1.0f, 0.0f), 1.0f);
    VerifySliceInvariants(lShape, Vector3(0.5f, 1.0f, 0.5f), Vector3(0.0f, 1.0f, 0.0f), 1.0f, shelfSlice);
    EXPECT_NEAR(shelfSlice.CutArea, 1.0f, 1.0e-3f);
    EXPECT_NEAR(ComputeSignedMeshVolume(shelfSlice.Positive), 1.0f, 1.0e-3f);
    EXPECT_NEAR(ComputeSignedMeshVolume(shelfSlice.Negative), 2.0f, 1.0e-3f);

    // Tilted oblique slice cutting diagonally through the concave L-shape.
    const MeshSliceResult oblique = SliceClosedMeshByPlane(lShape, Vector3(0.8f, 0.8f, 0.5f), Vector3(1.0f, 1.0f, 0.35f), 1.0f);
    VerifySliceInvariants(lShape, Vector3(0.8f, 0.8f, 0.5f), Vector3(1.0f, 1.0f, 0.35f), 1.0f, oblique);
}

TEST(GeometryCollectionTests, SliceConcaveUShapeHandlesDisjointCapLoops)
{
    const FractureTriangleMesh uShape = MakeConcaveUShapeMesh();

    // Slicing horizontally at y = 1.5 intersects BOTH vertical prongs -> 2 disjoint rectangular cap loops (area = 2.0).
    const MeshSliceResult twoLoopSlice = SliceClosedMeshByPlane(uShape, Vector3(1.5f, 1.5f, 0.5f), Vector3(0.0f, 1.0f, 0.0f), 1.0f);
    VerifySliceInvariants(uShape, Vector3(1.5f, 1.5f, 0.5f), Vector3(0.0f, 1.0f, 0.0f), 1.0f, twoLoopSlice);
    EXPECT_NEAR(twoLoopSlice.CutArea, 2.0f, 1.0e-3f);
    EXPECT_NEAR(ComputeSignedMeshVolume(twoLoopSlice.Positive), 1.0f, 1.0e-3f);
    EXPECT_NEAR(ComputeSignedMeshVolume(twoLoopSlice.Negative), 4.0f, 1.0e-3f);
}

TEST(GeometryCollectionTests, SliceMissingPlanePreservesOriginalMesh)
{
    const FractureTriangleMesh cube = MakeCubeHardNormals(Vector3(-0.5f, -0.5f, -0.5f), Vector3(0.5f, 0.5f, 0.5f));

    const MeshSliceResult missAbove = SliceClosedMeshByPlane(cube, Vector3(0.0f, 2.0f, 0.0f), Vector3(0.0f, 1.0f, 0.0f));
    EXPECT_FALSE(missAbove.DidSlice);
    EXPECT_FLOAT_EQ(missAbove.CutArea, 0.0f);
    EXPECT_TRUE(missAbove.Positive.Indices.empty());
    EXPECT_EQ(missAbove.Negative.Indices.size(), cube.Indices.size());
    EXPECT_NEAR(ComputeSignedMeshVolume(missAbove.Negative), 1.0f, 1.0e-4f);

    const MeshSliceResult missBelow = SliceClosedMeshByPlane(cube, Vector3(0.0f, -2.0f, 0.0f), Vector3(0.0f, 1.0f, 0.0f));
    EXPECT_FALSE(missBelow.DidSlice);
    EXPECT_FLOAT_EQ(missBelow.CutArea, 0.0f);
    EXPECT_TRUE(missBelow.Negative.Indices.empty());
    EXPECT_EQ(missBelow.Positive.Indices.size(), cube.Indices.size());
    EXPECT_NEAR(ComputeSignedMeshVolume(missBelow.Positive), 1.0f, 1.0e-4f);

    const MeshSliceResult zeroNormal = SliceClosedMeshByPlane(cube, Vector3(0.0f, 0.0f, 0.0f), Vector3(0.0f, 0.0f, 0.0f));
    EXPECT_FALSE(zeroNormal.DidSlice);
    EXPECT_EQ(zeroNormal.Positive.Indices.size(), cube.Indices.size());
}

TEST(GeometryCollectionTests, VoronoiMeshFractureCylinderConservesVolumeAndBreaksUnderRadialStrain)
{
    const FractureTriangleMesh cyl = MakeCylinder(0.6f, 1.6f, 20u);
    const float32 sourceVol = ComputeSignedMeshVolume(cyl);

    VoronoiMeshFractureDesc desc{};
    desc.CellCount = 8u;
    desc.Seed = 1337u;
    desc.InteriorUvScale = 2.0f;
    desc.MinCellVolume = 1.0e-4f;
    desc.BondAreaThreshold = 1.0e-4f;

    const GeometryCollectionAsset asset = BuildVoronoiMeshCollection(cyl, desc);
    ASSERT_GE(asset.pieces.size(), 4u);
    EXPECT_NEAR(asset.TotalVolume(), sourceVol, sourceVol * 5.0e-3f);
    EXPECT_FALSE(asset.edges.empty());

    for (size_t pIdx = 0u; pIdx < asset.pieces.size(); ++pIdx)
    {
        const FracturePieceMesh& piece = asset.pieces[pIdx];
        EXPECT_GT(piece.volume, 0.0f);
        const FractureTriangleMesh tri = PieceToTriangleMesh(piece);
        EXPECT_TRUE(IsMeshClosedWatertight(tri, 1.0e-4f)) << "piece=" << pIdx;
        EXPECT_GT(ComputeSignedMeshVolume(tri), 0.0f);
    }

    for (const FractureConnectivityEdge& edge : asset.edges)
    {
        EXPECT_LT(edge.pieceA, asset.pieces.size());
        EXPECT_LT(edge.pieceB, asset.pieces.size());
        EXPECT_LT(edge.pieceA, edge.pieceB);
        EXPECT_GT(edge.contactArea, 0.0f);
        EXPECT_GT(edge.maxStrain, 0.0f);
    }

    // Verify determinism with identical seed.
    const GeometryCollectionAsset repeat = BuildVoronoiMeshCollection(cyl, desc);
    EXPECT_EQ(repeat.pieces.size(), asset.pieces.size());
    EXPECT_EQ(repeat.edges.size(), asset.edges.size());
    EXPECT_NEAR(repeat.TotalVolume(), asset.TotalVolume(), 1.0e-5f);

    // Verify runtime detachment under radial blast strain.
    GeometryCollectionInstance instance;
    Transform root{};
    instance.Initialize(asset, root, nullptr);
    EXPECT_EQ(instance.GetIntactPieceCount(), asset.pieces.size());
    EXPECT_EQ(instance.GetDetachedPieceCount(), 0u);

    const uint32 detached = instance.ApplyRadialStrain(Vector3(0.0f, 0.0f, 0.0f), 2.5f, 300.0f);
    EXPECT_GT(detached, 0u);
    EXPECT_EQ(instance.GetDetachedPieceCount(), detached);

    uint32 brokenBonds = 0u;
    for (const FractureConnectivityEdge& edge : instance.GetConnectivityEdges())
    {
        if (edge.broken)
            ++brokenBonds;
    }
    EXPECT_GT(brokenBonds, 0u);
}

TEST(GeometryCollectionTests, VoronoiMeshFractureConcaveLShapeConservesVolumeAndConnectsPieces)
{
    const FractureTriangleMesh lShape = MakeConcaveLShapeMesh();
    const float32 sourceVol = ComputeSignedMeshVolume(lShape);
    ASSERT_NEAR(sourceVol, 3.0f, 1.0e-4f);

    VoronoiMeshFractureDesc desc{};
    desc.CellCount = 8u;
    desc.Seed = 2025u;
    desc.InteriorUvScale = 1.0f;
    desc.MinCellVolume = 1.0e-4f;
    desc.BondAreaThreshold = 1.0e-4f;

    const GeometryCollectionAsset asset = BuildVoronoiMeshCollection(lShape, desc);
    ASSERT_GE(asset.pieces.size(), 4u);
    EXPECT_NEAR(asset.TotalVolume(), sourceVol, sourceVol * 5.0e-3f);
    EXPECT_FALSE(asset.edges.empty());

    for (const FracturePieceMesh& piece : asset.pieces)
    {
        EXPECT_GT(piece.volume, 0.0f);
        const FractureTriangleMesh tri = PieceToTriangleMesh(piece);
        EXPECT_TRUE(IsMeshClosedWatertight(tri, 1.0e-4f));
        EXPECT_GT(ComputeSignedMeshVolume(tri), 0.0f);
    }

    GeometryCollectionInstance instance;
    Transform root{};
    instance.Initialize(asset, root, nullptr);
    const uint32 detached = instance.ApplyRadialStrain(Vector3(0.5f, 0.5f, 0.5f), 3.0f, 300.0f);
    EXPECT_GT(detached, 0u);
    EXPECT_EQ(instance.GetDetachedPieceCount(), detached);
}

TEST(GeometryCollectionTests, VoronoiMeshFractureEdgeCases)
{
    const FractureTriangleMesh empty{};
    VoronoiMeshFractureDesc desc{};
    EXPECT_TRUE(BuildVoronoiMeshCollection(empty, desc).pieces.empty());

    const FractureTriangleMesh cube = MakeCubeHardNormals(Vector3(-0.5f, -0.5f, -0.5f), Vector3(0.5f, 0.5f, 0.5f));
    VoronoiMeshFractureDesc zeroCells{};
    zeroCells.CellCount = 0u;
    EXPECT_TRUE(BuildVoronoiMeshCollection(cube, zeroCells).pieces.empty());

    VoronoiMeshFractureDesc oneCell{};
    oneCell.CellCount = 1u;
    const GeometryCollectionAsset single = BuildVoronoiMeshCollection(cube, oneCell);
    ASSERT_EQ(single.pieces.size(), 1u);
    EXPECT_NEAR(single.TotalVolume(), 1.0f, 1.0e-4f);
    EXPECT_TRUE(single.edges.empty());
}

} // namespace
