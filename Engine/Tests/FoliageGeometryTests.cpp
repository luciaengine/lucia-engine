#include "../Source/Assets/FoliageGeometry.h"
#include "Image/PixelImage.h"

#include <gtest/gtest.h>

#include <algorithm>

namespace GameEngine {
namespace {

Mesh LeafCard()
{
    Mesh mesh;
    mesh.Vertices.resize(4);
    for (size_t i = 0; i < mesh.Vertices.size(); ++i)
    {
        auto& vertex = mesh.Vertices[i];
        vertex.Position[0] = vertex.TexCoords[0] = static_cast<float>(i % 2);
        vertex.Position[1] = vertex.TexCoords[1] = static_cast<float>(i / 2);
        vertex.Normal[2] = 1.0f;
        mesh.Color0.insert(mesh.Color0.end(), {vertex.Position[0], 0, 0, 1});
        mesh.TexCoords1.insert(mesh.TexCoords1.end(), {vertex.Position[0], vertex.Position[1]});
    }
    mesh.Indices = {0, 1, 2, 1, 3, 2};
    return mesh;
}

Image::Image8 HalfMask()
{
    return {.Pixels = {255, 255, 255, 255, 255, 255, 255, 0},
            .Width = 2, .Height = 1, .Channels = 4, .Valid = true};
}

ImportedMaterialData MaskedLeaf()
{
    ImportedMaterialData material{};
    material.AlphaMode = AlphaMode::Mask;
    material.DiffuseColor[3] = 1.0f;
    return material;
}

TEST(FoliageGeometry, CutsToTheInterpolatedMaskAndPreservesVertexStreams)
{
    const Mesh source = LeafCard();
    Mesh cut;
    ASSERT_TRUE(CutFoliageMesh(source, MaskedLeaf(), HalfMask(), cut));
    ASSERT_TRUE(cut.HasColor0());
    ASSERT_TRUE(cut.HasTexCoords1());

    float edge = 0.0f;
    for (size_t i = 0; i < cut.Vertices.size(); ++i)
    {
        const auto& v = cut.Vertices[i];
        edge = std::max(edge, v.Position[0]);
        EXPECT_NEAR(v.Position[0], v.TexCoords[0], 1.0e-6f);
        EXPECT_FLOAT_EQ(v.Normal[2], 1.0f);
        EXPECT_NEAR(cut.Color0[i * 4], v.Position[0], 1.0e-6f);
        EXPECT_NEAR(cut.TexCoords1[i * 2 + 1], v.Position[1], 1.0e-6f);
    }
    EXPECT_NEAR(edge, 0.5f, 1.0e-6f);

    float area = 0.0f;
    for (size_t i = 0; i < cut.Indices.size(); i += 3)
    {
        const auto& a = cut.Vertices.at(cut.Indices[i]).Position;
        const auto& b = cut.Vertices.at(cut.Indices[i + 1]).Position;
        const auto& c = cut.Vertices.at(cut.Indices[i + 2]).Position;
        area += 0.5f * ((b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]));
    }
    EXPECT_NEAR(area, 0.5f, 1.0e-5f);
    EXPECT_EQ(source.Indices.size(), 6u);
}

TEST(FoliageGeometry, CutsRepeatedUVsAcrossATileBoundary)
{
    Mesh source = LeafCard();
    for (auto& vertex : source.Vertices)
        vertex.TexCoords[0] -= 0.25f;
    Mesh cut;
    ASSERT_TRUE(CutFoliageMesh(source, MaskedLeaf(), HalfMask(), cut));

    float left = 1.0f;
    float right = 0.0f;
    for (const Vertex& vertex : cut.Vertices)
    {
        left = std::min(left, vertex.Position[0]);
        right = std::max(right, vertex.Position[0]);
    }
    EXPECT_NEAR(left, 0.25f, 1.0e-6f);
    EXPECT_NEAR(right, 0.75f, 1.0e-6f);
}

TEST(FoliageGeometry, SeparateMaskSpansKeepTheGapOpen)
{
    auto image = HalfMask();
    image.Width = 5;
    image.Pixels = {255, 255, 255, 0, 255, 255, 255, 255, 255, 255, 255, 0,
                    255, 255, 255, 255, 255, 255, 255, 0};
    Mesh cut;
    ASSERT_TRUE(CutFoliageMesh(LeafCard(), MaskedLeaf(), image, cut));
    for (size_t i = 0; i < cut.Indices.size(); i += 3)
    {
        const float x = (cut.Vertices[cut.Indices[i]].Position[0] +
                         cut.Vertices[cut.Indices[i + 1]].Position[0] +
                         cut.Vertices[cut.Indices[i + 2]].Position[0]) / 3.0f;
        EXPECT_TRUE(x <= 0.4f || x >= 0.6f);
    }
}

Image::Image8 RoundLeafMask()
{
    Image::Image8 image{.Pixels = {}, .Width = 64, .Height = 64, .Channels = 4, .Valid = true};
    for (uint32 y = 0; y < image.Height; ++y)
    {
        for (uint32 x = 0; x < image.Width; ++x)
        {
            const float u = (static_cast<float>(x) + 0.5f) / 64.0f - 0.5f;
            const float v = (static_cast<float>(y) + 0.5f) / 64.0f - 0.5f;
            image.Pixels.insert(image.Pixels.end(), {255, 255, 255, static_cast<uint8>(
                u * u + v * v < 0.1225f ? 255 : 0)});
        }
    }
    return image;
}

TEST(FoliageGeometry, CompletesAWholeLeafAcrossAnIsolatedTriangleEdge)
{
    Mesh source = LeafCard();
    source.Indices.resize(3);
    Mesh cut;
    ASSERT_TRUE(CutFoliageMesh(source, MaskedLeaf(), RoundLeafMask(), cut));
    ASSERT_FALSE(cut.Indices.empty());
    EXPECT_TRUE(std::ranges::any_of(cut.Vertices, [](const Vertex& vertex) {
        return vertex.Position[0] + vertex.Position[1] > 1.35f;
    }));
    for (const auto& vertex : cut.Vertices)
    {
        const float u = vertex.TexCoords[0] - 0.5f;
        const float v = vertex.TexCoords[1] - 0.5f;
        EXPECT_LE(u * u + v * v, 0.14f);
    }
}

TEST(FoliageGeometry, ConnectedGeometryPreservesItsAuthoredDiagonalBoundary)
{
    Mesh source = LeafCard();
    source.Vertices[3].Position[0] = -1.0f;
    source.Vertices[3].Position[1] = 1.0f;
    Mesh cut;
    ASSERT_TRUE(CutFoliageMesh(source, MaskedLeaf(), RoundLeafMask(), cut));
    EXPECT_TRUE(std::ranges::all_of(cut.Vertices, [](const Vertex& vertex) {
        return vertex.Position[0] + vertex.Position[1] <= 1.0001f;
    }));
}

TEST(FoliageGeometry, OpaqueTextureDoesNotExpandAnAuthoredTriangle)
{
    Mesh source = LeafCard();
    source.Indices.resize(3);
    auto image = HalfMask();
    image.Pixels[7] = 255;
    Mesh cut;
    ASSERT_TRUE(CutFoliageMesh(source, MaskedLeaf(), image, cut));
    EXPECT_EQ(cut.Indices.size(), 3u);
    EXPECT_EQ(cut.Vertices.size(), 3u);
}

TEST(FoliageGeometry, UnsupportedStreamsAndEmptyCutsKeepOriginalMesh)
{
    Mesh source = LeafCard();
    Mesh cut = LeafCard();
    source.Skinned = true;
    EXPECT_FALSE(CutFoliageMesh(source, MaskedLeaf(), HalfMask(), cut));
    source.Skinned = false;
    auto empty = HalfMask();
    empty.Pixels[3] = 0;
    EXPECT_FALSE(CutFoliageMesh(source, MaskedLeaf(), empty, cut));
    EXPECT_EQ(cut.Indices, source.Indices);
}

} // namespace
} // namespace GameEngine
