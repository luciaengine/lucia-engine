#include <gtest/gtest.h>

#include "Assets/MiteredNormalBaker.h"
#include "Assets/ModelAsset.h"

#include <cmath>
#include <cstdint>
#include <vector>

using namespace GameEngine;

namespace
{

Vertex MakeVertex(float px, float py, float pz, float nx, float ny, float nz, float u, float v)
{
    Vertex vert{};
    vert.Position[0] = px;
    vert.Position[1] = py;
    vert.Position[2] = pz;
    vert.Normal[0] = nx;
    vert.Normal[1] = ny;
    vert.Normal[2] = nz;
    vert.TexCoords[0] = u;
    vert.TexCoords[1] = v;
    return vert;
}

void AppendQuad(Mesh& mesh,
                const Vertex& a, const Vertex& b, const Vertex& c, const Vertex& d)
{
    const uint32_t base = static_cast<uint32_t>(mesh.Vertices.size());
    mesh.Vertices.push_back(a);
    mesh.Vertices.push_back(b);
    mesh.Vertices.push_back(c);
    mesh.Vertices.push_back(d);
    mesh.Indices.push_back(base + 0u);
    mesh.Indices.push_back(base + 1u);
    mesh.Indices.push_back(base + 2u);
    mesh.Indices.push_back(base + 0u);
    mesh.Indices.push_back(base + 2u);
    mesh.Indices.push_back(base + 3u);
}

// Split-normal unit cube [-0.5, 0.5]^3 (24 vertices, 36 indices).
Mesh MakeSplitCube(float uvScale = 1.0f)
{
    Mesh m{};
    m.Name = "SplitCube";
    const float h = 0.5f;
    // +Z
    AppendQuad(m,
        MakeVertex(-h, -h,  h, 0, 0,  1, 0, 0),
        MakeVertex( h, -h,  h, 0, 0,  1, uvScale, 0),
        MakeVertex( h,  h,  h, 0, 0,  1, uvScale, uvScale),
        MakeVertex(-h,  h,  h, 0, 0,  1, 0, uvScale));
    // -Z
    AppendQuad(m,
        MakeVertex( h, -h, -h, 0, 0, -1, 0, 0),
        MakeVertex(-h, -h, -h, 0, 0, -1, uvScale, 0),
        MakeVertex(-h,  h, -h, 0, 0, -1, uvScale, uvScale),
        MakeVertex( h,  h, -h, 0, 0, -1, 0, uvScale));
    // +X
    AppendQuad(m,
        MakeVertex( h, -h,  h,  1, 0, 0, 0, 0),
        MakeVertex( h, -h, -h,  1, 0, 0, uvScale, 0),
        MakeVertex( h,  h, -h,  1, 0, 0, uvScale, uvScale),
        MakeVertex( h,  h,  h,  1, 0, 0, 0, uvScale));
    // -X
    AppendQuad(m,
        MakeVertex(-h, -h, -h, -1, 0, 0, 0, 0),
        MakeVertex(-h, -h,  h, -1, 0, 0, uvScale, 0),
        MakeVertex(-h,  h,  h, -1, 0, 0, uvScale, uvScale),
        MakeVertex(-h,  h, -h, -1, 0, 0, 0, uvScale));
    // +Y
    AppendQuad(m,
        MakeVertex(-h,  h,  h, 0,  1, 0, 0, 0),
        MakeVertex( h,  h,  h, 0,  1, 0, uvScale, 0),
        MakeVertex( h,  h, -h, 0,  1, 0, uvScale, uvScale),
        MakeVertex(-h,  h, -h, 0,  1, 0, 0, uvScale));
    // -Y
    AppendQuad(m,
        MakeVertex(-h, -h, -h, 0, -1, 0, 0, 0),
        MakeVertex( h, -h, -h, 0, -1, 0, uvScale, 0),
        MakeVertex( h, -h,  h, 0, -1, 0, uvScale, uvScale),
        MakeVertex(-h, -h,  h, 0, -1, 0, 0, uvScale));
    return m;
}

Mesh MakeSplitCylinder(uint32_t segments = 24, float radius = 0.5f, float halfHeight = 0.5f)
{
    Mesh m{};
    m.Name = "SplitCylinder";
    constexpr float kTwoPi = 6.28318530717958647692f;
    // Side quads
    for (uint32_t i = 0; i < segments; ++i)
    {
        const float a0 = kTwoPi * static_cast<float>(i) / static_cast<float>(segments);
        const float a1 = kTwoPi * static_cast<float>(i + 1) / static_cast<float>(segments);
        const float c0 = std::cos(a0), s0 = std::sin(a0);
        const float c1 = std::cos(a1), s1 = std::sin(a1);
        const float u0 = static_cast<float>(i) / static_cast<float>(segments);
        const float u1 = static_cast<float>(i + 1) / static_cast<float>(segments);
        AppendQuad(m,
            MakeVertex(c0 * radius, -halfHeight, s0 * radius, c0, 0.0f, s0, u0, 0.0f),
            MakeVertex(c1 * radius, -halfHeight, s1 * radius, c1, 0.0f, s1, u1, 0.0f),
            MakeVertex(c1 * radius,  halfHeight, s1 * radius, c1, 0.0f, s1, u1, 1.0f),
            MakeVertex(c0 * radius,  halfHeight, s0 * radius, c0, 0.0f, s0, u0, 1.0f));
    }
    // Top cap
    const uint32_t topCenter = static_cast<uint32_t>(m.Vertices.size());
    m.Vertices.push_back(MakeVertex(0.0f, halfHeight, 0.0f, 0.0f, 1.0f, 0.0f, 0.5f, 0.5f));
    for (uint32_t i = 0; i < segments; ++i)
    {
        const float a0 = kTwoPi * static_cast<float>(i) / static_cast<float>(segments);
        const float a1 = kTwoPi * static_cast<float>(i + 1) / static_cast<float>(segments);
        const uint32_t base = static_cast<uint32_t>(m.Vertices.size());
        m.Vertices.push_back(MakeVertex(std::cos(a0) * radius, halfHeight, std::sin(a0) * radius,
                                        0.0f, 1.0f, 0.0f, 0.5f + 0.5f * std::cos(a0), 0.5f + 0.5f * std::sin(a0)));
        m.Vertices.push_back(MakeVertex(std::cos(a1) * radius, halfHeight, std::sin(a1) * radius,
                                        0.0f, 1.0f, 0.0f, 0.5f + 0.5f * std::cos(a1), 0.5f + 0.5f * std::sin(a1)));
        m.Indices.push_back(topCenter);
        m.Indices.push_back(base + 1u);
        m.Indices.push_back(base + 0u);
    }
    return m;
}

} // namespace

TEST(MiteredNormalBaker, SplitCubeCornersAreWatertightWithExactUnitMiterProjection)
{
    Mesh cube = MakeSplitCube(/*uvScale=*/1.0f);
    std::vector<float> packed;
    ASSERT_TRUE(ComputeMiteredSmoothNormals(cube.Vertices, cube.Indices, packed));
    ASSERT_EQ(packed.size(), cube.Vertices.size() * 4u);

    for (size_t i = 0; i < cube.Vertices.size(); ++i)
    {
        const Vertex& v = cube.Vertices[i];
        const float mx = packed[i * 4u + 0u];
        const float my = packed[i * 4u + 1u];
        const float mz = packed[i * 4u + 2u];
        const float metersPerUv = packed[i * 4u + 3u];

        const float sx = v.Position[0] > 0.0f ? 1.0f : -1.0f;
        const float sy = v.Position[1] > 0.0f ? 1.0f : -1.0f;
        const float sz = v.Position[2] > 0.0f ? 1.0f : -1.0f;

        EXPECT_NEAR(mx, sx, 1.0e-4f);
        EXPECT_NEAR(my, sy, 1.0e-4f);
        EXPECT_NEAR(mz, sz, 1.0e-4f);
        const float faceProj = mx * v.Normal[0] + my * v.Normal[1] + mz * v.Normal[2];
        EXPECT_NEAR(faceProj, 1.0f, 1.0e-4f);
        EXPECT_NEAR(metersPerUv, 1.0f, 1.0e-4f);
    }
}

TEST(MiteredNormalBaker, MetersPerUvReflectsUvDensity)
{
    Mesh cube = MakeSplitCube(/*uvScale=*/0.5f);
    std::vector<float> packed;
    ASSERT_TRUE(ComputeMiteredSmoothNormals(cube.Vertices, cube.Indices, packed));
    // Face area is 1.0, UV area is 0.25 -> sqrt(1 / 0.25) = 2.0 metres per UV repeat.
    EXPECT_NEAR(packed[3], 2.0f, 1.0e-4f);
}

TEST(MiteredNormalBaker, SplitCylinderRimVerticesShareIdenticalMiterVector)
{
    Mesh cyl = MakeSplitCylinder(24, 0.5f, 0.5f);
    std::vector<float> packed;
    ASSERT_TRUE(ComputeMiteredSmoothNormals(cyl.Vertices, cyl.Indices, packed));
    ASSERT_EQ(packed.size(), cyl.Vertices.size() * 4u);

    for (size_t i = 0; i < cyl.Vertices.size(); ++i)
    {
        for (size_t j = i + 1; j < cyl.Vertices.size(); ++j)
        {
            const float dx = cyl.Vertices[i].Position[0] - cyl.Vertices[j].Position[0];
            const float dy = cyl.Vertices[i].Position[1] - cyl.Vertices[j].Position[1];
            const float dz = cyl.Vertices[i].Position[2] - cyl.Vertices[j].Position[2];
            if (dx * dx + dy * dy + dz * dz < 1.0e-8f)
            {
                EXPECT_FLOAT_EQ(packed[i * 4u + 0u], packed[j * 4u + 0u]);
                EXPECT_FLOAT_EQ(packed[i * 4u + 1u], packed[j * 4u + 1u]);
                EXPECT_FLOAT_EQ(packed[i * 4u + 2u], packed[j * 4u + 2u]);
                EXPECT_FLOAT_EQ(packed[i * 4u + 3u], packed[j * 4u + 3u]);
            }
        }
    }
}

TEST(MiteredNormalBaker, DegenerateUvsFallbackToOneMeterPerUvAndBakeIsDeterministic)
{
    Mesh cube = MakeSplitCube(0.0f);
    ASSERT_TRUE(BakeMiteredSmoothNormals(cube));
    ASSERT_TRUE(cube.HasSmoothNormals());
    for (size_t i = 0; i < cube.Vertices.size(); ++i)
        EXPECT_FLOAT_EQ(cube.SmoothNormals[i * 4u + 3u], 1.0f);

    const auto first = cube.SmoothNormals;
    ASSERT_TRUE(BakeMiteredSmoothNormals(cube));
    EXPECT_EQ(cube.SmoothNormals, first);
}

TEST(MiteredNormalBaker, RejectsInvalidOptionsAndOutOfRangeIndices)
{
    Mesh cube = MakeSplitCube(1.0f);
    std::vector<float> packed;
    MiteredSmoothNormalOptions bad{};
    bad.MaxMiterScale = 0.5f;
    EXPECT_FALSE(ComputeMiteredSmoothNormals(cube.Vertices, cube.Indices, packed, bad));

    cube.Indices[0] = 9999u;
    EXPECT_FALSE(BakeMiteredSmoothNormals(cube));
    EXPECT_FALSE(cube.HasSmoothNormals());
}
