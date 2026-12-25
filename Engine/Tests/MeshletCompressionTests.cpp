#include <gtest/gtest.h>

#include "Assets/ClusterLOD/MeshletCompression.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <numeric>
#include <random>

namespace
{

using namespace GameEngine;

struct TestMeshletData
{
    MeshletGeometry Geometry;
    Vector<Vertex> Vertices;
};

uint32 PackTriangle(uint32 i0, uint32 i1, uint32 i2)
{
    return (i0 & 0xFFu) | ((i1 & 0xFFu) << 8u) | ((i2 & 0xFFu) << 16u);
}

// Builds a multi-patch spherical surface divided into 8x8-vertex meshlets (64 vertices, 98 triangles each).
TestMeshletData BuildSphereMeshlets(uint32 patchCols, uint32 patchRows)
{
    TestMeshletData data;
    constexpr uint32 kGrid = 8u;
    constexpr float kRadius = 5.0f;
    constexpr float kPi = std::numbers::pi_v<float>;

    const uint32 totalPatches = patchCols * patchRows;
    data.Geometry.Ranges.reserve(totalPatches);
    data.Vertices.reserve(static_cast<size_t>(totalPatches) * kGrid * kGrid);
    data.Geometry.Vertices.reserve(static_cast<size_t>(totalPatches) * kGrid * kGrid);
    data.Geometry.Triangles.reserve(static_cast<size_t>(totalPatches) * (kGrid - 1u) * (kGrid - 1u) * 2u);

    for (uint32 pr = 0u; pr < patchRows; ++pr)
    {
        for (uint32 pc = 0u; pc < patchCols; ++pc)
        {
            MeshletGeometry::Range range{};
            range.FirstVertex = static_cast<uint32>(data.Geometry.Vertices.size());
            range.FirstTriangle = static_cast<uint32>(data.Geometry.Triangles.size());
            range.VertexCount = kGrid * kGrid;

            Mathematics::Vector3 minBounds(1e9f, 1e9f, 1e9f);
            Mathematics::Vector3 maxBounds(-1e9f, -1e9f, -1e9f);

            const float u0 = static_cast<float>(pc) / static_cast<float>(patchCols);
            const float u1 = static_cast<float>(pc + 1u) / static_cast<float>(patchCols);
            const float v0 = 0.1f + 0.8f * static_cast<float>(pr) / static_cast<float>(patchRows);
            const float v1 = 0.1f + 0.8f * static_cast<float>(pr + 1u) / static_cast<float>(patchRows);

            for (uint32 y = 0u; y < kGrid; ++y)
            {
                const float ty = static_cast<float>(y) / static_cast<float>(kGrid - 1u);
                const float v = v0 + (v1 - v0) * ty;
                const float theta = v * kPi;
                for (uint32 x = 0u; x < kGrid; ++x)
                {
                    const float tx = static_cast<float>(x) / static_cast<float>(kGrid - 1u);
                    const float u = u0 + (u1 - u0) * tx;
                    const float phi = u * 2.0f * kPi;

                    const float nx = std::sin(theta) * std::cos(phi);
                    const float ny = std::cos(theta);
                    const float nz = std::sin(theta) * std::sin(phi);

                    Vertex vert{};
                    vert.Position[0] = nx * kRadius;
                    vert.Position[1] = ny * kRadius;
                    vert.Position[2] = nz * kRadius;
                    vert.Normal[0] = nx;
                    vert.Normal[1] = ny;
                    vert.Normal[2] = nz;
                    vert.TexCoords[0] = u;
                    vert.TexCoords[1] = v;

                    minBounds.x = std::min(minBounds.x, vert.Position[0]);
                    minBounds.y = std::min(minBounds.y, vert.Position[1]);
                    minBounds.z = std::min(minBounds.z, vert.Position[2]);
                    maxBounds.x = std::max(maxBounds.x, vert.Position[0]);
                    maxBounds.y = std::max(maxBounds.y, vert.Position[1]);
                    maxBounds.z = std::max(maxBounds.z, vert.Position[2]);

                    const uint32 globalIdx = static_cast<uint32>(data.Vertices.size());
                    data.Vertices.push_back(vert);
                    data.Geometry.Vertices.push_back(globalIdx);
                }
            }

            for (uint32 y = 0u; y < kGrid - 1u; ++y)
            {
                for (uint32 x = 0u; x < kGrid - 1u; ++x)
                {
                    const uint32 i00 = y * kGrid + x;
                    const uint32 i10 = i00 + 1u;
                    const uint32 i01 = i00 + kGrid;
                    const uint32 i11 = i01 + 1u;
                    data.Geometry.Triangles.push_back(PackTriangle(i00, i10, i11));
                    data.Geometry.Triangles.push_back(PackTriangle(i00, i11, i01));
                }
            }

            range.TriangleCount = static_cast<uint32>(data.Geometry.Triangles.size()) - range.FirstTriangle;
            range.MinBounds = minBounds;
            range.MaxBounds = maxBounds;
            data.Geometry.Ranges.push_back(range);
        }
    }

    return data;
}

TEST(MeshletCompressionTests, RoundTripSphereMeshletsMeetsErrorAndRatioTargets)
{
    const TestMeshletData mesh = BuildSphereMeshlets(4u, 3u); // 12 meshlets, 768 verts, 1176 tris
    MeshletCompressionConfig config{};
    config.PositionBitsX = 12u;
    config.PositionBitsY = 12u;
    config.PositionBitsZ = 12u;
    config.NormalBitsPerAxis = 8u;
    config.TexCoordBitsU = 12u;
    config.TexCoordBitsV = 12u;

    CompressedMeshletStream stream;
    String error;
    ASSERT_TRUE(EncodeMeshletStream(mesh.Geometry, mesh.Vertices, config, stream, error)) << error;
    ASSERT_EQ(stream.Descriptors.size(), mesh.Geometry.Ranges.size());

    const MeshletCompressionStats stats = ComputeCompressionStats(mesh.Geometry, mesh.Vertices, stream);
    EXPECT_EQ(stats.MeshletCount, 12u);
    EXPECT_EQ(stats.TotalVertices, 768u);
    EXPECT_EQ(stats.TotalTriangles, 1176u);
    EXPECT_LT(stats.CompressionRatio, 0.5f);
    EXPECT_LT(stats.FullVertexCompressionRatio, 0.5f);
    EXPECT_LT(stats.MaxNormalAngleErrorDegrees, 2.0f);

    for (size_t m = 0u; m < mesh.Geometry.Ranges.size(); ++m)
    {
        const MeshletGeometry::Range& range = mesh.Geometry.Ranges[m];
        const CompressedMeshletDescriptor& desc = stream.Descriptors[m];
        const float eps = 1e-4f;

        for (uint32 v = 0u; v < range.VertexCount; ++v)
        {
            DecodedMeshletVertex decoded{};
            ASSERT_TRUE(DecodeMeshletVertex(stream, static_cast<uint32>(m), v, decoded));
            const Vertex& original = mesh.Vertices[mesh.Geometry.Vertices[range.FirstVertex + v]];

            EXPECT_LE(std::abs(decoded.Position.x - original.Position[0]), 0.5f * desc.PositionScale.x + eps);
            EXPECT_LE(std::abs(decoded.Position.y - original.Position[1]), 0.5f * desc.PositionScale.y + eps);
            EXPECT_LE(std::abs(decoded.Position.z - original.Position[2]), 0.5f * desc.PositionScale.z + eps);
            EXPECT_LE(std::abs(decoded.TexCoord.x - original.TexCoords[0]), 0.5f * desc.TexCoordScale.x + eps);
            EXPECT_LE(std::abs(decoded.TexCoord.y - original.TexCoords[1]), 0.5f * desc.TexCoordScale.y + eps);
            EXPECT_NEAR(decoded.Normal.Length(), 1.0f, 1e-4f);
        }

        for (uint32 t = 0u; t < range.TriangleCount; ++t)
        {
            DecodedMeshletTriangle decoded{};
            ASSERT_TRUE(DecodeMeshletTriangle(stream, static_cast<uint32>(m), t, decoded));
            const uint32 packed = mesh.Geometry.Triangles[range.FirstTriangle + t];
            EXPECT_EQ(decoded.I0, packed & 0xFFu);
            EXPECT_EQ(decoded.I1, (packed >> 8u) & 0xFFu);
            EXPECT_EQ(decoded.I2, (packed >> 16u) & 0xFFu);
        }
    }
}

TEST(MeshletCompressionTests, HighPrecision16BitPos12BitNormalTightensError)
{
    const TestMeshletData mesh = BuildSphereMeshlets(3u, 2u);

    MeshletCompressionConfig defaultCfg{};
    CompressedMeshletStream defaultStream;
    String error;
    ASSERT_TRUE(EncodeMeshletStream(mesh.Geometry, mesh.Vertices, defaultCfg, defaultStream, error)) << error;
    const MeshletCompressionStats defaultStats = ComputeCompressionStats(mesh.Geometry, mesh.Vertices, defaultStream);

    MeshletCompressionConfig highCfg{};
    highCfg.PositionBitsX = 16u;
    highCfg.PositionBitsY = 16u;
    highCfg.PositionBitsZ = 16u;
    highCfg.NormalBitsPerAxis = 12u;
    highCfg.TexCoordBitsU = 16u;
    highCfg.TexCoordBitsV = 16u;

    CompressedMeshletStream highStream;
    ASSERT_TRUE(EncodeMeshletStream(mesh.Geometry, mesh.Vertices, highCfg, highStream, error)) << error;
    const MeshletCompressionStats highStats = ComputeCompressionStats(mesh.Geometry, mesh.Vertices, highStream);

    EXPECT_LT(highStats.MaxPositionAxisError, defaultStats.MaxPositionAxisError);
    EXPECT_LT(highStats.MaxNormalAngleErrorDegrees, 0.25f);
    EXPECT_LT(highStats.MaxNormalAngleErrorDegrees, defaultStats.MaxNormalAngleErrorDegrees);
    EXPECT_LT(highStats.CompressionRatio, 0.5f);
}

TEST(MeshletCompressionTests, MinimumBitBudgetCompressesSmallerThanDefault)
{
    const TestMeshletData mesh = BuildSphereMeshlets(3u, 2u);

    MeshletCompressionConfig defaultCfg{};
    CompressedMeshletStream defaultStream;
    String error;
    ASSERT_TRUE(EncodeMeshletStream(mesh.Geometry, mesh.Vertices, defaultCfg, defaultStream, error)) << error;
    const MeshletCompressionStats defaultStats = ComputeCompressionStats(mesh.Geometry, mesh.Vertices, defaultStream);

    MeshletCompressionConfig minCfg{};
    minCfg.PositionBitsX = 8u;
    minCfg.PositionBitsY = 8u;
    minCfg.PositionBitsZ = 8u;
    minCfg.NormalBitsPerAxis = 8u;
    minCfg.TexCoordBitsU = 10u;
    minCfg.TexCoordBitsV = 10u;

    CompressedMeshletStream minStream;
    ASSERT_TRUE(EncodeMeshletStream(mesh.Geometry, mesh.Vertices, minCfg, minStream, error)) << error;
    const MeshletCompressionStats minStats = ComputeCompressionStats(mesh.Geometry, mesh.Vertices, minStream);

    EXPECT_LT(minStats.CompressedBytes, defaultStats.CompressedBytes);
    EXPECT_LT(minStats.CompressionRatio, 0.5f);

    const CompressedMeshletDescriptor& desc = minStream.Descriptors[0];
    EXPECT_LE(minStats.MaxPositionAxisError,
              std::max({desc.PositionScale.x, desc.PositionScale.y, desc.PositionScale.z}) * 2.0f + 1e-4f);
}

TEST(MeshletCompressionTests, AdaptiveBitWidthsCollapseConstantAxesToZeroBits)
{
    MeshletGeometry geometry;
    Vector<Vertex> vertices;
    constexpr uint32 kCount = 16u;
    constexpr float kConstY = 3.25f;
    constexpr float kConstV = 0.5f;

    for (uint32 i = 0u; i < kCount; ++i)
    {
        Vertex v{};
        v.Position[0] = static_cast<float>(i) * 0.25f;
        v.Position[1] = kConstY;
        v.Position[2] = static_cast<float>(i % 4u) * 0.5f;
        v.Normal[0] = 0.0f;
        v.Normal[1] = 1.0f;
        v.Normal[2] = 0.0f;
        v.TexCoords[0] = static_cast<float>(i) / static_cast<float>(kCount - 1u);
        v.TexCoords[1] = kConstV;
        vertices.push_back(v);
        geometry.Vertices.push_back(i);
    }
    geometry.Triangles.push_back(PackTriangle(0u, 1u, 2u));
    geometry.Ranges.push_back({{}, 0u, {}, 0u, kCount, 1u});

    MeshletCompressionConfig adaptiveCfg{};
    adaptiveCfg.UseAdaptiveBitWidths = true;
    CompressedMeshletStream adaptiveStream;
    String error;
    ASSERT_TRUE(EncodeMeshletStream(geometry, vertices, adaptiveCfg, adaptiveStream, error)) << error;

    MeshletCompressionConfig fixedCfg{};
    fixedCfg.UseAdaptiveBitWidths = false;
    CompressedMeshletStream fixedStream;
    ASSERT_TRUE(EncodeMeshletStream(geometry, vertices, fixedCfg, fixedStream, error)) << error;

    const CompressedMeshletDescriptor& ad = adaptiveStream.Descriptors[0];
    EXPECT_EQ(ad.GetPositionBitsY(), 0u);
    EXPECT_EQ(ad.GetTexCoordBitsV(), 0u);
    EXPECT_LT(ad.VertexStrideBits, fixedStream.Descriptors[0].VertexStrideBits);

    for (uint32 i = 0u; i < kCount; ++i)
    {
        DecodedMeshletVertex decoded{};
        ASSERT_TRUE(DecodeMeshletVertex(adaptiveStream, 0u, i, decoded));
        EXPECT_FLOAT_EQ(decoded.Position.y, kConstY);
        EXPECT_FLOAT_EQ(decoded.TexCoord.y, kConstV);
    }
}

TEST(MeshletCompressionTests, RandomAccessSingleVertexAndTriangleMatchFullDecode)
{
    const TestMeshletData mesh = BuildSphereMeshlets(3u, 2u);

    // Deliberately odd bit widths so fields straddle 32-bit word boundaries heavily.
    MeshletCompressionConfig config{};
    config.PositionBitsX = 11u;
    config.PositionBitsY = 13u;
    config.PositionBitsZ = 9u;
    config.NormalBitsPerAxis = 8u;
    config.TexCoordBitsU = 11u;
    config.TexCoordBitsV = 15u;

    CompressedMeshletStream stream;
    String error;
    ASSERT_TRUE(EncodeMeshletStream(mesh.Geometry, mesh.Vertices, config, stream, error)) << error;

    // Sequential reference decode.
    Vector<Vector<DecodedMeshletVertex>> refVertices(stream.Descriptors.size());
    Vector<Vector<DecodedMeshletTriangle>> refTriangles(stream.Descriptors.size());
    for (uint32 m = 0u; m < static_cast<uint32>(stream.Descriptors.size()); ++m)
    {
        const CompressedMeshletDescriptor& desc = stream.Descriptors[m];
        refVertices[m].resize(desc.VertexCount);
        refTriangles[m].resize(desc.TriangleCount);
        for (uint32 v = 0u; v < desc.VertexCount; ++v)
            ASSERT_TRUE(DecodeMeshletVertex(stream, m, v, refVertices[m][v]));
        for (uint32 t = 0u; t < desc.TriangleCount; ++t)
            ASSERT_TRUE(DecodeMeshletTriangle(stream, m, t, refTriangles[m][t]));
    }

    // Random-access shuffled decode must match bit-for-bit.
    std::mt19937 rng(0xC0FFEEu);
    for (uint32 m = 0u; m < static_cast<uint32>(stream.Descriptors.size()); ++m)
    {
        const CompressedMeshletDescriptor& desc = stream.Descriptors[m];
        Vector<uint32> vertOrder(desc.VertexCount);
        std::iota(vertOrder.begin(), vertOrder.end(), 0u);
        std::shuffle(vertOrder.begin(), vertOrder.end(), rng);
        for (uint32 v : vertOrder)
        {
            DecodedMeshletVertex actual{};
            ASSERT_TRUE(DecodeMeshletVertex(stream, m, v, actual));
            EXPECT_FLOAT_EQ(actual.Position.x, refVertices[m][v].Position.x);
            EXPECT_FLOAT_EQ(actual.Position.y, refVertices[m][v].Position.y);
            EXPECT_FLOAT_EQ(actual.Position.z, refVertices[m][v].Position.z);
            EXPECT_FLOAT_EQ(actual.Normal.x, refVertices[m][v].Normal.x);
            EXPECT_FLOAT_EQ(actual.Normal.y, refVertices[m][v].Normal.y);
            EXPECT_FLOAT_EQ(actual.Normal.z, refVertices[m][v].Normal.z);
            EXPECT_FLOAT_EQ(actual.TexCoord.x, refVertices[m][v].TexCoord.x);
            EXPECT_FLOAT_EQ(actual.TexCoord.y, refVertices[m][v].TexCoord.y);
        }

        Vector<uint32> triOrder(desc.TriangleCount);
        std::iota(triOrder.begin(), triOrder.end(), 0u);
        std::shuffle(triOrder.begin(), triOrder.end(), rng);
        for (uint32 t : triOrder)
        {
            DecodedMeshletTriangle actual{};
            ASSERT_TRUE(DecodeMeshletTriangle(stream, m, t, actual));
            EXPECT_EQ(actual.I0, refTriangles[m][t].I0);
            EXPECT_EQ(actual.I1, refTriangles[m][t].I1);
            EXPECT_EQ(actual.I2, refTriangles[m][t].I2);
        }
    }
}

TEST(MeshletCompressionTests, TriangleDeltaEncodingCoversWraparoundIndicesUpTo255)
{
    MeshletGeometry geometry;
    Vector<Vertex> vertices(256u);
    for (uint32 i = 0u; i < 256u; ++i)
    {
        vertices[i].Position[0] = static_cast<float>(i);
        vertices[i].Normal[2] = 1.0f;
        geometry.Vertices.push_back(i);
    }

    const Vector<uint32> expectedTriangles{
        PackTriangle(0u, 255u, 128u),
        PackTriangle(255u, 0u, 1u),
        PackTriangle(200u, 50u, 250u),
        PackTriangle(1u, 255u, 0u),
        PackTriangle(127u, 128u, 254u),
    };
    geometry.Triangles = expectedTriangles;
    geometry.Ranges.push_back({{}, 0u, {}, 0u, 256u, static_cast<uint32>(expectedTriangles.size())});

    CompressedMeshletStream stream;
    String error;
    ASSERT_TRUE(EncodeMeshletStream(geometry, vertices, {}, stream, error)) << error;

    for (uint32 t = 0u; t < static_cast<uint32>(expectedTriangles.size()); ++t)
    {
        DecodedMeshletTriangle decoded{};
        ASSERT_TRUE(DecodeMeshletTriangle(stream, 0u, t, decoded));
        EXPECT_EQ(decoded.I0, expectedTriangles[t] & 0xFFu);
        EXPECT_EQ(decoded.I1, (expectedTriangles[t] >> 8u) & 0xFFu);
        EXPECT_EQ(decoded.I2, (expectedTriangles[t] >> 16u) & 0xFFu);
    }
}

TEST(MeshletCompressionTests, RejectsInvalidConfigAndMalformedInputsWithoutClobberingOutput)
{
    const TestMeshletData validMesh = BuildSphereMeshlets(1u, 1u);
    CompressedMeshletStream stream;
    String error;
    ASSERT_TRUE(EncodeMeshletStream(validMesh.Geometry, validMesh.Vertices, {}, stream, error)) << error;
    const size_t savedDescriptors = stream.Descriptors.size();
    const size_t savedWords = stream.WordStream.size();

    auto expectRejected = [&](const MeshletGeometry& geom,
                              const Vector<Vertex>& verts,
                              const MeshletCompressionConfig& cfg)
    {
        String localError;
        EXPECT_FALSE(EncodeMeshletStream(geom, verts, cfg, stream, localError));
        EXPECT_FALSE(localError.empty());
        EXPECT_EQ(stream.Descriptors.size(), savedDescriptors);
        EXPECT_EQ(stream.WordStream.size(), savedWords);
    };

    MeshletCompressionConfig badPos{};
    badPos.PositionBitsX = 7u;
    expectRejected(validMesh.Geometry, validMesh.Vertices, badPos);
    badPos.PositionBitsX = 17u;
    expectRejected(validMesh.Geometry, validMesh.Vertices, badPos);

    MeshletCompressionConfig badNormal{};
    badNormal.NormalBitsPerAxis = 13u;
    expectRejected(validMesh.Geometry, validMesh.Vertices, badNormal);

    MeshletCompressionConfig badUv{};
    badUv.TexCoordBitsV = 9u;
    expectRejected(validMesh.Geometry, validMesh.Vertices, badUv);

    MeshletGeometry tooManyVerts;
    tooManyVerts.Ranges.push_back({{}, 0u, {}, 0u, 257u, 0u});
    expectRejected(tooManyVerts, validMesh.Vertices, {});

    MeshletGeometry badTriIdx = validMesh.Geometry;
    badTriIdx.Triangles[0] = PackTriangle(0u, 1u, 250u);
    expectRejected(badTriIdx, validMesh.Vertices, {});

    Vector<Vertex> nanVerts = validMesh.Vertices;
    nanVerts[0].Position[0] = std::numeric_limits<float>::quiet_NaN();
    expectRejected(validMesh.Geometry, nanVerts, {});
}

TEST(MeshletCompressionTests, DecodeRejectsOutOfBoundsAndCorruptedDescriptors)
{
    const TestMeshletData mesh = BuildSphereMeshlets(1u, 1u);
    CompressedMeshletStream stream;
    String error;
    ASSERT_TRUE(EncodeMeshletStream(mesh.Geometry, mesh.Vertices, {}, stream, error)) << error;

    DecodedMeshletVertex dv{};
    DecodedMeshletTriangle dt{};
    EXPECT_FALSE(DecodeMeshletVertex(stream, 1u, 0u, dv));
    EXPECT_FALSE(DecodeMeshletVertex(stream, 0u, stream.Descriptors[0].VertexCount, dv));
    EXPECT_FALSE(DecodeMeshletTriangle(stream, 1u, 0u, dt));
    EXPECT_FALSE(DecodeMeshletTriangle(stream, 0u, stream.Descriptors[0].TriangleCount, dt));

    CompressedMeshletStream badStride = stream;
    badStride.Descriptors[0].VertexStrideBits += 1u;
    EXPECT_FALSE(DecodeMeshletVertex(badStride, 0u, 0u, dv));

    CompressedMeshletStream truncated = stream;
    truncated.WordStream.pop_back();
    EXPECT_FALSE(DecodeMeshletTriangle(truncated, 0u, stream.Descriptors[0].TriangleCount - 1u, dt));
}

TEST(MeshletCompressionTests, ZeroLengthNormalFallsBackGracefully)
{
    MeshletGeometry geometry;
    Vector<Vertex> vertices(3u);
    vertices[0].Position[0] = 0.0f;
    vertices[1].Position[0] = 1.0f;
    vertices[2].Position[1] = 1.0f;
    // All normals left at (0, 0, 0).
    geometry.Vertices = {0u, 1u, 2u};
    geometry.Triangles = {PackTriangle(0u, 1u, 2u)};
    geometry.Ranges.push_back({{}, 0u, {}, 0u, 3u, 1u});

    CompressedMeshletStream stream;
    String error;
    ASSERT_TRUE(EncodeMeshletStream(geometry, vertices, {}, stream, error)) << error;

    DecodedMeshletVertex dv{};
    ASSERT_TRUE(DecodeMeshletVertex(stream, 0u, 0u, dv));
    EXPECT_TRUE(std::isfinite(dv.Normal.x) && std::isfinite(dv.Normal.y) && std::isfinite(dv.Normal.z));
    EXPECT_NEAR(dv.Normal.Length(), 1.0f, 1e-4f);
    EXPECT_GT(dv.Normal.z, 0.99f);
}

} // namespace
