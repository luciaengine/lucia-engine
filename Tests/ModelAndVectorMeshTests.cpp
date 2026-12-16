#include "Assets/ModelAsset.h"
#include "Assets/ModelFormatImporters.h"
#include "Assets/VectorMeshBuilder.h"

#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include <gtest/gtest.h>

using namespace GameEngine;

namespace
{
std::vector<uint8> AsBytes(std::string_view text)
{
    return std::vector<uint8>(text.begin(), text.end());
}

void AppendLeFloat(std::vector<uint8>& buf, float32 v)
{
    const size_t pos = buf.size();
    buf.resize(pos + sizeof(float32));
    std::memcpy(buf.data() + pos, &v, sizeof(float32));
}

void AppendLeUint32(std::vector<uint8>& buf, uint32 v)
{
    buf.push_back(static_cast<uint8>(v & 0xFFu));
    buf.push_back(static_cast<uint8>((v >> 8u) & 0xFFu));
    buf.push_back(static_cast<uint8>((v >> 16u) & 0xFFu));
    buf.push_back(static_cast<uint8>((v >> 24u) & 0xFFu));
}

TEST(ModelAndVectorMeshTests, ParseStlAsciiAndBinaryProducesValidMesh)
{
    const char* asciiStl =
        "solid tri\n"
        "  facet normal 0 0 1\n"
        "    outer loop\n"
        "      vertex 0 0 0\n"
        "      vertex 1 0 0\n"
        "      vertex 0 1 0\n"
        "    endloop\n"
        "  endfacet\n"
        "endsolid tri\n";

    ModelAsset stlModel(GUID::Generate(), "triangle.stl");
    ASSERT_TRUE(stlModel.LoadFromData(AsBytes(asciiStl)));
    EXPECT_EQ(stlModel.GetFormat(), ModelFormat::STL);
    ASSERT_EQ(stlModel.GetMeshes().size(), 1u);
    EXPECT_EQ(stlModel.GetMeshes()[0].Vertices.size(), 3u);
    EXPECT_EQ(stlModel.GetMeshes()[0].Indices.size(), 3u);

    // Binary STL with 2 triangles forming a quad
    std::vector<uint8> binStl(80, 0);
    AppendLeUint32(binStl, 2u);
    auto pushTri = [&](float32 x0, float32 y0, float32 x1, float32 y1, float32 x2, float32 y2)
    {
        AppendLeFloat(binStl, 0.0f); AppendLeFloat(binStl, 0.0f); AppendLeFloat(binStl, 1.0f);
        AppendLeFloat(binStl, x0);   AppendLeFloat(binStl, y0);   AppendLeFloat(binStl, 0.0f);
        AppendLeFloat(binStl, x1);   AppendLeFloat(binStl, y1);   AppendLeFloat(binStl, 0.0f);
        AppendLeFloat(binStl, x2);   AppendLeFloat(binStl, y2);   AppendLeFloat(binStl, 0.0f);
        binStl.push_back(0);
        binStl.push_back(0);
    };
    pushTri(0, 0, 1, 0, 1, 1);
    pushTri(0, 0, 1, 1, 0, 1);

    Mesh binMesh;
    ASSERT_TRUE(ParseStlMesh(binStl, binMesh));
    EXPECT_EQ(binMesh.Vertices.size(), 4u); // Welded shared edge
    EXPECT_EQ(binMesh.Indices.size(), 6u);
}

TEST(ModelAndVectorMeshTests, ParsePlyAsciiAndBinaryProducesValidQuad)
{
    const char* asciiPly =
        "ply\n"
        "format ascii 1.0\n"
        "element vertex 4\n"
        "property float x\n"
        "property float y\n"
        "property float z\n"
        "element face 1\n"
        "property list uchar int vertex_indices\n"
        "end_header\n"
        "0 0 0\n"
        "1 0 0\n"
        "1 1 0\n"
        "0 1 0\n"
        "4 0 1 2 3\n";

    ModelAsset plyModel(GUID::Generate(), "quad.ply");
    ASSERT_TRUE(plyModel.LoadFromData(AsBytes(asciiPly)));
    EXPECT_EQ(plyModel.GetFormat(), ModelFormat::PLY);
    ASSERT_EQ(plyModel.GetMeshes().size(), 1u);
    EXPECT_EQ(plyModel.GetMeshes()[0].Vertices.size(), 4u);
    EXPECT_EQ(plyModel.GetMeshes()[0].Indices.size(), 6u);

    // Binary little endian PLY
    const char* binHeader =
        "ply\n"
        "format binary_little_endian 1.0\n"
        "element vertex 3\n"
        "property float x\n"
        "property float y\n"
        "property float z\n"
        "element face 1\n"
        "property list uchar uint vertex_indices\n"
        "end_header\n";
    std::vector<uint8> binPly = AsBytes(binHeader);
    AppendLeFloat(binPly, 0); AppendLeFloat(binPly, 0); AppendLeFloat(binPly, 0);
    AppendLeFloat(binPly, 1); AppendLeFloat(binPly, 0); AppendLeFloat(binPly, 0);
    AppendLeFloat(binPly, 0); AppendLeFloat(binPly, 1); AppendLeFloat(binPly, 0);
    binPly.push_back(3u);
    AppendLeUint32(binPly, 0u);
    AppendLeUint32(binPly, 1u);
    AppendLeUint32(binPly, 2u);

    Mesh binMesh;
    ASSERT_TRUE(ParsePlyMesh(binPly, binMesh));
    EXPECT_EQ(binMesh.Vertices.size(), 3u);
    EXPECT_EQ(binMesh.Indices.size(), 3u);
}

TEST(ModelAndVectorMeshTests, ParseColladaXmlProducesValidTriangleMesh)
{
    const char* dae = R"(<?xml version="1.0" encoding="utf-8"?>
<COLLADA xmlns="http://www.collada.org/2005/11/COLLADASchema" version="1.4.1">
  <library_geometries>
    <geometry id="Quad-mesh" name="Quad">
      <mesh>
        <source id="Quad-positions">
          <float_array id="Quad-positions-array" count="12">0 0 0 1 0 0 1 1 0 0 1 0</float_array>
        </source>
        <vertices id="Quad-vertices">
          <input semantic="POSITION" source="#Quad-positions"/>
        </vertices>
        <polylist count="1">
          <input semantic="VERTEX" source="#Quad-vertices" offset="0"/>
          <vcount>4</vcount>
          <p>0 1 2 3</p>
        </polylist>
      </mesh>
    </geometry>
  </library_geometries>
</COLLADA>)";

    ModelAsset daeModel(GUID::Generate(), "quad.dae");
    ASSERT_TRUE(daeModel.LoadFromData(AsBytes(dae)));
    EXPECT_EQ(daeModel.GetFormat(), ModelFormat::DAE);
    ASSERT_EQ(daeModel.GetMeshes().size(), 1u);
    EXPECT_EQ(daeModel.GetMeshes()[0].Vertices.size(), 4u);
    EXPECT_EQ(daeModel.GetMeshes()[0].Indices.size(), 6u);
}

TEST(ModelAndVectorMeshTests, GltfKhrMaterialsVariantsPopulatesMaterialVariants)
{
    // Minimal embedded-buffer glTF 2.0 triangle using KHR_materials_variants (2 variants, 2 materials).
    // Base64 of 3 float3 positions (0,0,0), (1,0,0), (0,1,0) = 36 bytes:
    // 00000000 00000000 00000000 | 0000803F 00000000 00000000 | 00000000 0000803F 00000000
    const char* gltfJson = R"({
  "asset": { "version": "2.0" },
  "extensionsUsed": [ "KHR_materials_variants" ],
  "extensionsRequired": [ "KHR_materials_variants" ],
  "extensions": {
    "KHR_materials_variants": {
      "variants": [
        { "name": "RedPaint" },
        { "name": "BluePaint" }
      ]
    }
  },
  "materials": [
    { "name": "Red", "pbrMetallicRoughness": { "baseColorFactor": [1, 0, 0, 1] } },
    { "name": "Blue", "pbrMetallicRoughness": { "baseColorFactor": [0, 0, 1, 1] } }
  ],
  "buffers": [
    {
      "byteLength": 36,
      "uri": "data:application/octet-stream;base64,AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAA"
    }
  ],
  "bufferViews": [
    { "buffer": 0, "byteOffset": 0, "byteLength": 36 }
  ],
  "accessors": [
    {
      "bufferView": 0,
      "componentType": 5126,
      "count": 3,
      "type": "VEC3",
      "min": [0, 0, 0],
      "max": [1, 1, 0]
    }
  ],
  "meshes": [
    {
      "primitives": [
        {
          "attributes": { "POSITION": 0 },
          "material": 0,
          "extensions": {
            "KHR_materials_variants": {
              "mappings": [
                { "material": 0, "variants": [0] },
                { "material": 1, "variants": [1] }
              ]
            }
          }
        }
      ]
    }
  ],
  "nodes": [ { "mesh": 0 } ],
  "scenes": [ { "nodes": [0] } ],
  "scene": 0
})";

    ModelAsset gltfModel(GUID::Generate(), "variants.gltf");
    ASSERT_TRUE(gltfModel.LoadFromData(AsBytes(gltfJson))) << gltfModel.GetLoadFailure();
    const auto& variants = gltfModel.GetMaterialVariants();
    ASSERT_EQ(variants.size(), 2u);
    EXPECT_EQ(variants[0].Name, "RedPaint");
    EXPECT_EQ(variants[1].Name, "BluePaint");
    ASSERT_EQ(variants[0].MeshMaterialOverrides.size(), 1u);
    EXPECT_EQ(variants[0].MeshMaterialOverrides[0].first, 0u);
    EXPECT_EQ(variants[0].MeshMaterialOverrides[0].second, 0u);
    ASSERT_EQ(variants[1].MeshMaterialOverrides.size(), 1u);
    EXPECT_EQ(variants[1].MeshMaterialOverrides[0].first, 0u);
    EXPECT_EQ(variants[1].MeshMaterialOverrides[0].second, 1u);
}

TEST(ModelAndVectorMeshTests, BuildSvgExtrudedMeshExtrudesPathWithHole)
{
    // Compound SVG path: outer square [0..10] with inner square hole [3..7]
    const char* svg = R"(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 10 10">
      <path d="M 0 0 L 10 0 L 10 10 L 0 10 Z M 3 3 L 7 3 L 7 7 L 3 7 Z"/>
    </svg>)";

    ExtrudeVectorOptions opts;
    opts.Depth = 2.0f;
    opts.Scale = 0.1f;

    const Mesh extruded = BuildSvgExtrudedMesh(svg, opts);
    ASSERT_FALSE(extruded.Vertices.empty());
    ASSERT_GE(extruded.Indices.size(), 12u);
    EXPECT_NEAR(extruded.MinBounds[2], -1.0f, 1.0e-3f);
    EXPECT_NEAR(extruded.MaxBounds[2], 1.0f, 1.0e-3f);
    EXPECT_NEAR(extruded.MaxBounds[0] - extruded.MinBounds[0], 1.0f, 1.0e-3f);
}

TEST(ModelAndVectorMeshTests, BuildExtrudedTextMeshExtrudesGlyphsFromBundledFont)
{
    const std::filesystem::path fontPath =
        std::filesystem::path(GE_REPO_SOURCE_DIR) / "Apps" / "Editor" / "WebFonts" / "Roboto-Regular.ttf";
    std::ifstream ifs(fontPath, std::ios::binary | std::ios::ate);
    ASSERT_TRUE(ifs.is_open()) << "Missing bundled font: " << fontPath.string();
    const std::streamsize size = ifs.tellg();
    ifs.seekg(0);
    std::vector<uint8> fontBytes(static_cast<size_t>(size));
    ASSERT_TRUE(ifs.read(reinterpret_cast<char*>(fontBytes.data()), size));

    ExtrudeVectorOptions opts;
    opts.Depth = 0.15f;
    opts.CurveSegments = 6;
    const Mesh textMesh = BuildExtrudedTextMesh(fontBytes, "O8!", 1.0f, opts);
    ASSERT_FALSE(textMesh.Vertices.empty());
    ASSERT_GE(textMesh.Indices.size(), 36u);
    EXPECT_NEAR(textMesh.MaxBounds[2] - textMesh.MinBounds[2], 0.15f, 1.0e-3f);
    EXPECT_GT(textMesh.MaxBounds[0] - textMesh.MinBounds[0], 0.5f);
}

} // namespace
