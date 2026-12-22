#include "Engine/LevelDesign/LevelMeshConversion.h"
#include "LevelDesign/LevelRoofs.h"
#include "LevelDesign/LevelWalls.h"
#include "LevelDesign/MeshOps.h"
#include "LevelDesign/LevelWear.h"
#include "LevelDesign/MeshCut.h"
#include "LevelDesign/MeshOps.h"
#include "LevelDesign/PolyMesh.h"
#include "LevelDesign/RubbleGenerator.h"
#include "LevelDesign/TrimSheet.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::LevelDesign;

namespace
{

void ExpectValidBuiltMesh(const BuiltLevelMesh& built)
{
    ASSERT_FALSE(built.Vertices.empty());
    ASSERT_FALSE(built.Indices.empty());
    ASSERT_EQ(0u, built.Indices.size() % 3u);
    for (uint32 idx : built.Indices)
        ASSERT_LT(idx, static_cast<uint32>(built.Vertices.size()));
    for (const LevelMeshVertex& v : built.Vertices)
    {
        ASSERT_TRUE(std::isfinite(v.Position.x) && std::isfinite(v.Position.y) &&
                    std::isfinite(v.Position.z));
        ASSERT_TRUE(std::isfinite(v.Normal.x) && std::isfinite(v.Normal.y) &&
                    std::isfinite(v.Normal.z));
        ASSERT_NEAR(1.0f, v.Normal.Length(), 1.0e-3f);
        const float32 tanLen = std::sqrt(v.Tangent.x * v.Tangent.x + v.Tangent.y * v.Tangent.y +
                                         v.Tangent.z * v.Tangent.z);
        ASSERT_NEAR(1.0f, tanLen, 1.0e-3f);
    }
}

} // namespace

TEST(PolyMeshTest, BinaryAndBase64RoundtripAndTriangulation)
{
    PolyMesh box = MakeBox({2.0f, 3.0f, 4.0f});
    box.Materials = {"wall_mat", "trim_mat"};
    box.LayerMaterials = {"moss", "dirt", "snow"};
    box.LayerBlend = 0.25f;

    const std::vector<uint8> bin = box.SerializeBinary();
    PolyMesh fromBin;
    ASSERT_TRUE(fromBin.DeserializeBinary(bin));
    EXPECT_EQ(box.Positions.size(), fromBin.Positions.size());
    EXPECT_EQ(box.Faces.size(), fromBin.Faces.size());
    EXPECT_EQ(box.Materials, fromBin.Materials);
    EXPECT_FLOAT_EQ(0.25f, fromBin.LayerBlend);

    const std::string b64 = box.SerializeBase64();
    PolyMesh fromB64;
    ASSERT_TRUE(fromB64.DeserializeBase64(b64));
    EXPECT_EQ(box.Faces.size(), fromB64.Faces.size());

    const BuiltLevelMesh built = BuildLevelMesh(fromB64);
    ExpectValidBuiltMesh(built);
    EXPECT_EQ(12u, built.TriangleCount());
}

TEST(MeshOpsTest, AllTenPrimitivesAndEditingOperatorsBuildValidMeshes)
{
    const std::vector<PolyMesh> primitives{
        MakeBox({1.0f, 2.0f, 3.0f}),
        MakePlane(4.0f, 4.0f, 2u, 2u),
        MakeCylinder(0.5f, 2.0f, 12u),
        MakeCone(0.6f, 2.0f, 12u),
        MakeSphere(1.0f, 8u, 12u),
        MakeTorus(1.0f, 0.25f, 12u, 8u),
        MakePipe(0.8f, 0.5f, 2.0f, 12u),
        MakeArch(2.0f, 3.0f, 0.5f, 0.3f, 6u),
        MakeStairs(1.5f, 2.0f, 3.0f, 6u),
        MakeCurvedStairs(1.0f, 2.0f, 2.0f, 90.0f, 6u),
    };
    for (const PolyMesh& prim : primitives)
        ExpectValidBuiltMesh(BuildLevelMesh(prim));

    PolyMesh box = MakeBox({2.0f, 2.0f, 2.0f});
    const uint32 topFace[1] = {3u};
    PolyMesh extruded = ExtrudeFaces(box, topFace, 1.0f);
    EXPECT_GT(extruded.ComputeBounds().max.y, 1.5f);
    ExpectValidBuiltMesh(BuildLevelMesh(extruded));

    PolyMesh inset = InsetFaces(box, topFace, 0.25f);
    EXPECT_EQ(box.Faces.size() + 4u, inset.Faces.size());
    ExpectValidBuiltMesh(BuildLevelMesh(inset));

    PolyMesh beveled = BevelEdges(box, 0.1f, 2u, 1.0f);
    EXPECT_GT(beveled.Faces.size(), box.Faces.size());
    ExpectValidBuiltMesh(BuildLevelMesh(beveled));

    PolyMesh subdiv = SubdivideFaces(box, topFace);
    EXPECT_EQ(box.Faces.size() + 3u, subdiv.Faces.size());
    ExpectValidBuiltMesh(BuildLevelMesh(subdiv));

    PolyMesh smoothed = AutoSmooth(MakeCylinder(0.5f, 2.0f, 12u), 45.0f);
    EXPECT_GT(smoothed.Faces[0].SmoothingGroup, 0u);

    PolyMesh fitted = UvFit(box, topFace);
    EXPECT_EQ(UvMode::Manual, fitted.Faces[3].Uv.Mode);
}

TEST(LevelWallsAndRoofsTest, MiteredWallsSlabsOpeningsAndAllFiveRoofStyles)
{
    LevelWallDesc wall;
    wall.Points = {{0.0f, 0.0f}, {6.0f, 0.0f}, {6.0f, 6.0f}, {0.0f, 6.0f}};
    wall.Closed = true;
    wall.Height = 3.0f;
    wall.Thickness = 0.25f;
    wall.HasFloorSlab = true;
    wall.HasCeilingSlab = true;
    wall.FloorOffsetMeters = 0.005f;
    wall.SlabMaterial = 5u;

    const PolyMesh wallMesh = BuildWallMesh(wall);
    ExpectValidBuiltMesh(BuildLevelMesh(wallMesh));

    WallOpening door{3.0f, 0.0f, 1.0f, 2.1f};
    WallOpeningPlacement placement{};
    ASSERT_TRUE(EvaluateWallPathAt(wall, door, placement));
    EXPECT_NEAR(3.0f, placement.Center.x, 1.0e-4f);
    EXPECT_NEAR(1.05f, placement.Center.y, 1.0e-4f);

    for (RoofStyle style :
         {RoofStyle::Flat, RoofStyle::Shed, RoofStyle::Gable, RoofStyle::Hip, RoofStyle::Pyramid})
    {
        LevelRoofDesc r;
        r.Style = style;
        const PolyMesh roofMesh = BuildRoofMesh(r);
        ExpectValidBuiltMesh(BuildLevelMesh(roofMesh));
    }
}

TEST(TrimSheetTest, ParsesJsonAndMapsStripUvs)
{
    const char* json = R"({
      "material": "trim_concrete.mat",
      "aspect": 1.0,
      "strips": [
        {"name": "baseboard", "v0": 0.0, "v1": 0.25},
        {"name": "cornice", "v0": 0.75, "v1": 1.0}
      ]
    })";
    TrimSheetDesc sheet;
    std::string err;
    ASSERT_TRUE(ParseTrimSheetJson(json, sheet, err)) << err;
    EXPECT_EQ(2u, sheet.Strips.size());

    PolyMesh box = MakeBox({4.0f, 1.0f, 1.0f});
    const uint32 frontFace[1] = {0u};
    PolyMesh trimmed = ApplyTrimStrip(box, frontFace, sheet, "baseboard", false);
    EXPECT_EQ(UvMode::Manual, trimmed.Faces[0].Uv.Mode);
    for (uint32 c = 0u; c < trimmed.Faces[0].CornerCount; ++c)
    {
        const float32 v = trimmed.CornerUvs[trimmed.Faces[0].FirstCorner + c].y;
        EXPECT_GE(v, -1.0e-4f);
        EXPECT_LE(v, 0.2501f);
    }
}

TEST(MeshCutTest, BoxSubtractAndIntersectGenerateValidCaps)
{
    PolyMesh target = MakeBox({4.0f, 4.0f, 4.0f});
    CutVolume sub;
    sub.Op = CutOp::Subtract;
    sub.Shape = CutShape::Box;
    sub.Center = {1.5f, 0.0f, 0.0f};
    sub.HalfExtents = {1.5f, 1.0f, 1.0f};
    sub.CapMaterialSlot = 7u;

    const PolyMesh carved = ApplyMeshCut(target, sub);
    ExpectValidBuiltMesh(BuildLevelMesh(carved));
    bool foundCap = false;
    for (const PolyFace& f : carved.Faces)
    {
        if (f.MaterialSlot == 7u)
            foundCap = true;
    }
    EXPECT_TRUE(foundCap);

    CutVolume inter = sub;
    inter.Op = CutOp::Intersect;
    const PolyMesh overlapped = ApplyMeshCut(target, inter);
    const BuiltLevelMesh builtInter = BuildLevelMesh(overlapped);
    ExpectValidBuiltMesh(builtInter);
    // Intersection of [-2,2]^3 with [0,3] x [-1,1] x [-1,1] has X in [0, 2].
    EXPECT_GE(builtInter.Bounds.min.x, -0.05f);
    EXPECT_LE(builtInter.Bounds.max.x, 2.05f);
}

TEST(LevelWearAndRubbleTest, WearMaskAndFracturedRubbleAreValid)
{
    const PolyMesh box = MakeBox({2.0f, 2.0f, 2.0f});
    const WearMaskImage mask = BakeWearMask(box, WearSettings{64u, 30.0f, 0.5f, 1.0f, 1.0f, 1.0f, 7u});
    EXPECT_EQ(64u, mask.Width);
    EXPECT_EQ(64u, mask.Height);
    ASSERT_EQ(64u * 64u * 4u, mask.Rgba.size());

    uint32 nonZeroEdges = 0u;
    uint32 nonZeroGrime = 0u;
    for (size_t i = 0u; i < mask.Rgba.size(); i += 4u)
    {
        if (mask.Rgba[i + 0u] > 0u)
            ++nonZeroEdges;
        if (mask.Rgba[i + 1u] > 0u)
            ++nonZeroGrime;
    }
    EXPECT_GT(nonZeroEdges, 0u);
    EXPECT_GT(nonZeroGrime, 0u);

    const auto rubble = GenerateRubblePieces(RubbleOptions{4u, 0.15f, 0.4f, 42u, 2u});
    ASSERT_EQ(4u, rubble.size());
    for (const PolyMesh& piece : rubble)
        ExpectValidBuiltMesh(BuildLevelMesh(piece));
}

TEST(LevelDesignConversionTest, ConvertsAndSplitsBuiltLevelMeshByMaterialSlot)
{
    PolyMesh box = MakeBox({2.0f, 1.0f, 2.0f});
    const std::array<uint32, 2> slotOneFaces{0u, 1u};
    box = SetFaceMaterial(box, slotOneFaces, 1u);
    // Packed little-endian RGBA8: R=0x80, G=0x40, B=0x20, A=0xFF.
    box.VertexColors.assign(box.Positions.size(), 0xFF204080u);

    const BuiltLevelMesh built = BuildLevelMesh(box);
    ASSERT_GT(built.TriangleCount(), 0u);

    const GameEngine::Mesh whole =
        ConvertBuiltLevelMeshToEngineMesh(built, "CombinedRoom", 7u, true, true);
    EXPECT_EQ("CombinedRoom", whole.Name);
    EXPECT_EQ(7u, whole.MaterialIndex);
    EXPECT_EQ(built.Vertices.size(), whole.Vertices.size());
    EXPECT_EQ(built.Indices.size(), whole.Indices.size());
    EXPECT_EQ(built.Vertices.size() * 4u, whole.Color0.size());
    EXPECT_EQ(built.Vertices.size() * 2u, whole.TexCoords1.size());
    EXPECT_NEAR(1.0f, whole.Color0[3], 1.0e-3f);

    LevelMeshConversionOptions opts;
    opts.BaseName = "Greybox";
    const std::vector<GameEngine::Mesh> parts = SplitBuiltLevelMeshByMaterial(built, opts);
    ASSERT_EQ(2u, parts.size());
    EXPECT_EQ(0u, parts[0].MaterialIndex);
    EXPECT_EQ("Greybox_mat0", parts[0].Name);
    EXPECT_EQ(1u, parts[1].MaterialIndex);
    EXPECT_EQ("Greybox_mat1", parts[1].Name);
    EXPECT_EQ(built.Indices.size(), parts[0].Indices.size() + parts[1].Indices.size());
    for (const GameEngine::Mesh& m : parts)
    {
        for (uint32 idx : m.Indices)
            EXPECT_LT(idx, static_cast<uint32>(m.Vertices.size()));
    }
}

TEST(LevelDesignCutTest, FlushCoplanarSubtractDoesNotEmitUncutOrReversedCapFaces)
{
    // Target box [0,2] x [0,1] x [0,1]; cutter box [1,2] x [0,1] x [0,1] (flush on +X, +-Y, +-Z).
    const PolyMesh target = MakeBox({2.0f, 1.0f, 1.0f});
    CutVolume vol;
    vol.Op = CutOp::Subtract;
    vol.Shape = CutShape::Box;
    vol.Center = {0.5f, 0.0f, 0.0f};
    vol.HalfExtents = {0.5f, 0.5f, 0.5f};
    const PolyMesh cut = ApplyMeshCut(target, vol);
    const BuiltLevelMesh built = BuildLevelMesh(cut);
    ASSERT_GT(built.TriangleCount(), 0u);

    // Every vertex must stay within x <= 0.001 (the uncut right half x > 0 must not remain).
    for (const auto& p : cut.Positions)
        EXPECT_LE(p.x, 1.0e-3f);
    // Surface area of remaining unit cube [ -1, 0 ] x [ -0.5, 0.5 ] x [ -0.5, 0.5 ] == 6.0.
    double area = 0.0;
    for (size_t i = 0; i + 2 < built.Indices.size(); i += 3)
    {
        const auto a = built.Vertices[built.Indices[i + 0]].Position;
        const auto b = built.Vertices[built.Indices[i + 1]].Position;
        const auto c = built.Vertices[built.Indices[i + 2]].Position;
        area += 0.5 * Mathematics::Vector3::Cross(b - a, c - a).Length();
    }
    EXPECT_NEAR(area, 6.0, 0.05);
}

TEST(PolyMeshSerializationTest, DeserializeBinaryRejectsOversizedCountsWithoutAllocating)
{
    // Build a valid header, then overwrite posCount with 0xFFFFFFFFu.
    const PolyMesh box = MakeBox({1.0f, 1.0f, 1.0f});
    const std::vector<uint8> valid = box.SerializeBinary();
    ASSERT_GE(valid.size(), 12u);

    std::vector<uint8> bad(valid.begin(), valid.begin() + 12);
    bad[8] = 0xFFu;
    bad[9] = 0xFFu;
    bad[10] = 0xFFu;
    bad[11] = 0xFFu;

    PolyMesh out;
    EXPECT_FALSE(out.DeserializeBinary(bad));
}
