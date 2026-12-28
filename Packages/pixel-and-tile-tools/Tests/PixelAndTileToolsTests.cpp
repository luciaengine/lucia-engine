#include "HexAndDiamondTiles.h"
#include "PixelAndTileSceneBuilder.h"
#include "PixelArtTools.h"
#include "PixelToolsExporter.h"
#include "Image/Decode.h"
#include "SpriteAutoMesh.h"
#include "TileAutomapping.h"

#include "Components/Rendering/MeshRenderer.h"
#include "Components/Rendering/Sprite2D.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Entity.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "TestTempDir.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <iterator>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <set>
#include <vector>

namespace GameEngine::PixelAndTileTools
{
namespace
{

bool IsNear(float a, float b, float eps = 1.0e-3f)
{
    return std::fabs(a - b) <= eps;
}

float TriangleArea(Mathematics::Vector2 a, Mathematics::Vector2 b, Mathematics::Vector2 c)
{
    return 0.5f * ((b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x));
}

// ============================================================================
// 1. Hex & Diamond Coordinate Mapping Tests
// ============================================================================

TEST(HexAndDiamondTiles, OffsetLayoutsRoundTripPositiveAndNegative)
{
    const HexOffsetLayout layouts[] = {
        HexOffsetLayout::OddR,
        HexOffsetLayout::EvenR,
        HexOffsetLayout::OddQ,
        HexOffsetLayout::EvenQ,
    };

    for (const HexOffsetLayout layout : layouts)
    {
        for (int row = -6; row <= 6; ++row)
        {
            for (int col = -6; col <= 6; ++col)
            {
                const HexOffsetCoord offset{col, row};
                const HexCube cube = OffsetToCube(offset, layout);
                EXPECT_TRUE(cube.IsValid());
                EXPECT_EQ(CubeToOffset(cube, layout), offset);

                const HexAxial axial = OffsetToAxial(offset, layout);
                EXPECT_EQ(axial, cube.ToAxial());
                EXPECT_EQ(AxialToOffset(axial, layout), offset);
            }
        }
    }
}

TEST(HexAndDiamondTiles, HexToPixelAndPixelToHexRoundTripBothOrientations)
{
    const HexOrientation orientations[] = {HexOrientation::PointyTop, HexOrientation::FlatTop};
    for (const HexOrientation orientation : orientations)
    {
        const HexGridLayout layout{orientation, {24.0f, 18.0f}, {110.0f, -45.0f}};
        for (int r = -4; r <= 4; ++r)
        {
            for (int q = -4; q <= 4; ++q)
            {
                const HexAxial axial{q, r};
                const Mathematics::Vector2 center = HexToPixel(axial, layout);
                EXPECT_EQ(PixelToHex(center, layout), axial);
                EXPECT_EQ(PixelToHexCube(center, layout), HexCube::FromAxial(axial));

                // Small interior jitter inside the hex must still round back to the same cell.
                const Mathematics::Vector2 jittered{center.x + 3.0f, center.y - 2.0f};
                EXPECT_EQ(PixelToHex(jittered, layout), axial);

                const auto corners = HexCorners(axial, layout);
                for (const Mathematics::Vector2& corner : corners)
                {
                    EXPECT_TRUE(std::isfinite(corner.x));
                    EXPECT_TRUE(std::isfinite(corner.y));
                }
            }
        }
    }
}

TEST(HexAndDiamondTiles, RoundCubeMaintainsZeroSumAndHandlesNonFinite)
{
    const HexCube rounded = RoundCube({1.4f, -0.8f, -0.6f});
    EXPECT_TRUE(rounded.IsValid());
    EXPECT_EQ(rounded, (HexCube{1, -1, 0}));

    const float nan = std::numeric_limits<float>::quiet_NaN();
    const HexCube safe = RoundCube({nan, nan, nan});
    EXPECT_TRUE(safe.IsValid());
    EXPECT_EQ(safe, (HexCube{0, 0, 0}));
}

TEST(HexAndDiamondTiles, DistanceRingSpiralAndLineOfSight)
{
    const HexCube origin{0, 0, 0};
    EXPECT_EQ(HexDistance(origin, {3, -1, -2}), 3);
    EXPECT_EQ(HexNeighbor(origin, 0), (HexCube{1, 0, -1}));
    EXPECT_EQ(HexNeighbor(origin, -1), (HexCube{0, 1, -1}));

    EXPECT_EQ(HexRing(origin, 0).size(), 1u);
    EXPECT_EQ(HexRing(origin, 3).size(), 18u);
    EXPECT_EQ(HexRing(origin, -1).size(), 0u);
    for (const HexCube& cell : HexRing(origin, 3))
    {
        EXPECT_TRUE(cell.IsValid());
        EXPECT_EQ(HexDistance(origin, cell), 3);
    }

    const std::vector<HexCube> spiral = HexSpiral(origin, 2);
    EXPECT_EQ(spiral.size(), 19u);

    const HexCube target{4, -2, -2};
    const std::vector<HexCube> line = HexLineDraw(origin, target);
    EXPECT_EQ(line.size(), static_cast<std::size_t>(HexDistance(origin, target) + 1));
    EXPECT_EQ(line.front(), origin);
    EXPECT_EQ(line.back(), target);

    const HexCube blocker = line[2];
    EXPECT_FALSE(HexLineOfSight(origin, target, [&](HexCube c) { return c == blocker; }));
    EXPECT_TRUE(HexLineOfSight(origin, target, [&](HexCube c) { return c == target; }));
}

TEST(HexAndDiamondTiles, DiamondStaggeredPickingAndVisibleEnumeration)
{
    const DiamondStaggerAxis axes[] = {DiamondStaggerAxis::Y, DiamondStaggerAxis::X};
    const DiamondStaggerIndex indices[] = {DiamondStaggerIndex::Odd, DiamondStaggerIndex::Even};

    for (const DiamondStaggerAxis axis : axes)
    {
        for (const DiamondStaggerIndex index : indices)
        {
            const DiamondGridLayout layout{64.0f, 32.0f, {20.0f, -10.0f}, axis, index};
            for (int row = -3; row <= 5; ++row)
            {
                for (int col = -3; col <= 5; ++col)
                {
                    const DiamondCell cell{col, row};
                    const Mathematics::Vector2 center = DiamondToPixel(cell, layout);
                    EXPECT_TRUE(IsPointInsideDiamond(center, cell, layout));
                    EXPECT_EQ(PixelToDiamond(center, layout), cell);

                    // Offset inside diamond quadrant must still resolve accurately.
                    const Mathematics::Vector2 shifted{center.x + 12.0f, center.y - 4.0f};
                    EXPECT_TRUE(IsPointInsideDiamond(shifted, cell, layout));
                    EXPECT_EQ(PixelToDiamond(shifted, layout), cell);

                    const auto corners = DiamondCorners(cell, layout);
                    EXPECT_TRUE(IsNear(corners[0].x, center.x));
                    EXPECT_TRUE(IsNear(corners[1].y, center.y));
                }
            }

            const PixelRect viewport{40.0f, 10.0f, 220.0f, 120.0f};
            const std::vector<DiamondCell> visible =
                EnumerateVisibleDiamondCells(viewport, layout, 0, 0, 12, 12);
            EXPECT_FALSE(visible.empty());
            for (const DiamondCell& cell : visible)
            {
                EXPECT_GE(cell.Col, 0);
                EXPECT_LE(cell.Col, 12);
                EXPECT_GE(cell.Row, 0);
                EXPECT_LE(cell.Row, 12);
                EXPECT_TRUE(DiamondCellBounds(cell, layout).Overlaps(viewport));
            }
        }
    }
}

// ============================================================================
// 2. Pixel-Art Drawing Tools Tests
// ============================================================================

TEST(PixelArtTools, PixelPerfectRemovesLCornersWhilePreservingEndpoints)
{
    const std::vector<PixelPoint> staircase = {
        {0, 0}, {1, 0}, {1, 1}, {2, 1}, {2, 2}, {3, 2}, {3, 3}};
    const std::vector<PixelPoint> cleaned = RemovePixelPerfectCorners(staircase);

    ASSERT_EQ(cleaned.size(), 4u);
    EXPECT_EQ(cleaned.front(), (PixelPoint{0, 0}));
    EXPECT_EQ(cleaned.back(), (PixelPoint{3, 3}));
    EXPECT_EQ(cleaned[1], (PixelPoint{1, 1}));
    EXPECT_EQ(cleaned[2], (PixelPoint{2, 2}));

    const std::vector<PixelPoint> bresenham = RasterizeBresenhamLine({0, 0}, {5, 2});
    EXPECT_EQ(bresenham.front(), (PixelPoint{0, 0}));
    EXPECT_EQ(bresenham.back(), (PixelPoint{5, 2}));
    EXPECT_EQ(bresenham.size(), 6u);
}

TEST(PixelArtTools, ScanlineFloodFillRgbaAndNoOpPreservesRedo)
{
    PixelCanvas canvas(10, 10, PixelColorMode::Rgba, 1);
    const Rgba8 border{10, 10, 10, 255};
    const Rgba8 fill{200, 100, 50, 255};

    // Draw closed 6x6 box spanning [2..7] x [2..7].
    canvas.DrawLineStroke({2, 2}, {7, 2}, border, false);
    canvas.DrawLineStroke({2, 7}, {7, 7}, border, false);
    canvas.DrawLineStroke({2, 2}, {2, 7}, border, false);
    canvas.DrawLineStroke({7, 2}, {7, 7}, border, false);

    const std::size_t filled = canvas.FloodFill({4, 4}, fill, 0, false);
    EXPECT_EQ(filled, 16u);
    EXPECT_EQ(canvas.GetRgba(4, 4), fill);
    EXPECT_EQ(canvas.GetRgba(1, 1), (Rgba8{}));
    EXPECT_EQ(canvas.GetRgba(2, 2), border);

    // Undo fill, then perform a no-op fill on an empty corner pixel; redo must stay intact.
    ASSERT_TRUE(canvas.Undo());
    EXPECT_TRUE(canvas.CanRedo());
    EXPECT_EQ(canvas.FloodFill({0, 0}, Rgba8{}, 0, false), 0u);
    EXPECT_TRUE(canvas.CanRedo());
    ASSERT_TRUE(canvas.Redo());
    EXPECT_EQ(canvas.GetRgba(4, 4), fill);
}

TEST(PixelArtTools, IndexedPaletteSwapAndSymmetry)
{
    PixelCanvas canvas(8, 8, PixelColorMode::Indexed, 1);
    canvas.SetSymmetry(SymmetryMode::Both);
    ASSERT_TRUE(canvas.SetPixelIndex(1, 2, 3));

    EXPECT_EQ(canvas.GetIndex(1, 2), 3u);
    EXPECT_EQ(canvas.GetIndex(6, 2), 3u);
    EXPECT_EQ(canvas.GetIndex(1, 5), 3u);
    EXPECT_EQ(canvas.GetIndex(6, 5), 3u);

    const Rgba8 oldColor3 = canvas.Palette().GetColor(3);
    const Rgba8 oldColor5 = canvas.Palette().GetColor(5);
    ASSERT_TRUE(canvas.SwapPaletteColors(3, 5, true));
    EXPECT_EQ(canvas.GetIndex(1, 2), 5u);
    EXPECT_EQ(canvas.Palette().GetColor(5), oldColor3);
    EXPECT_EQ(canvas.Palette().GetColor(3), oldColor5);
    EXPECT_EQ(canvas.ResolvePixelRgba(0, 1, 2), oldColor3);

    canvas.SetSymmetry(SymmetryMode::None);
    EXPECT_EQ(canvas.FloodFill({0, 0}, {}, 2, false), 60u);
    EXPECT_EQ(canvas.GetIndex(1, 2), 5u);
}

TEST(PixelArtTools, MultiFrameOperationsCopyReorderStepAndUndo)
{
    PixelCanvas canvas(6, 6, PixelColorMode::Rgba, 1);
    const Rgba8 red{255, 0, 0, 255};
    const Rgba8 blue{0, 0, 255, 255};

    ASSERT_TRUE(canvas.SetPixelRgba(1, 1, red));
    const std::size_t frame1 = canvas.DuplicateFrame(0);
    EXPECT_EQ(frame1, 1u);
    EXPECT_EQ(canvas.FrameCount(), 2u);
    EXPECT_EQ(canvas.GetRgba(1, 1, 1), red);

    ASSERT_TRUE(canvas.SetPixelRgba(2, 2, blue));
    const std::size_t frame2 = canvas.AddFrame(false);
    EXPECT_EQ(frame2, 2u);
    EXPECT_EQ(canvas.GetRgba(2, 1, 1), (Rgba8{}));

    ASSERT_TRUE(canvas.CopyFrameTo(1, 2));
    EXPECT_EQ(canvas.GetRgba(2, 2, 2), blue);

    ASSERT_TRUE(canvas.MoveFrame(2, 0));
    EXPECT_EQ(canvas.GetRgba(0, 2, 2), blue);
    EXPECT_EQ(canvas.StepFrame(1, true), 1u);
    EXPECT_EQ(canvas.StepFrame(2, true), 0u);

    ASSERT_TRUE(canvas.Undo());
    EXPECT_EQ(canvas.GetRgba(0, 2, 2), (Rgba8{}));
    ASSERT_TRUE(canvas.RemoveFrame(2));
    EXPECT_EQ(canvas.FrameCount(), 2u);
}

// ============================================================================
// 3. Sprite Auto-Meshing & Skin Weights Tests
// ============================================================================

TEST(SpriteAutoMesh, ContourExtractionPaddingAndRdpSimplification)
{
    constexpr std::uint32_t kSize = 16;
    std::vector<std::uint8_t> alpha(kSize * kSize, 0u);
    for (std::uint32_t y = 3; y <= 12; ++y)
    {
        for (std::uint32_t x = 4; x <= 11; ++x)
        {
            alpha[y * kSize + x] = 255u;
        }
    }

    const SpriteImageView view{kSize, kSize, alpha};
    const auto contours = ExtractAlphaContours(view, 16);
    ASSERT_EQ(contours.size(), 1u);
    EXPECT_GT(contours[0].size(), 12u);
    EXPECT_GT(SignedPolygonArea(contours[0]), 50.0f);

    const auto padded = ApplyNormalPadding(contours[0], 1.0f);
    EXPECT_GT(SignedPolygonArea(padded), SignedPolygonArea(contours[0]));

    const auto simplified = SimplifyContourRdp(contours[0], 1.0f);
    EXPECT_GE(simplified.size(), 4u);
    EXPECT_LT(simplified.size(), contours[0].size());
}

TEST(SpriteAutoMesh, EarClippingPreservesConcavePolygonArea)
{
    // Non-convex L-shaped polygon (area = 4*4 - 2*2 = 12).
    const std::vector<Mathematics::Vector2> lShape = {
        {0.0f, 0.0f},
        {4.0f, 0.0f},
        {4.0f, 2.0f},
        {2.0f, 2.0f},
        {2.0f, 4.0f},
        {0.0f, 4.0f}};

    const std::vector<std::uint32_t> indices = TriangulatePolygonEarClipping(lShape);
    ASSERT_EQ(indices.size(), (lShape.size() - 2u) * 3u);

    float totalArea = 0.0f;
    for (std::size_t i = 0; i < indices.size(); i += 3u)
    {
        ASSERT_LT(indices[i], lShape.size());
        ASSERT_LT(indices[i + 1u], lShape.size());
        ASSERT_LT(indices[i + 2u], lShape.size());
        const float area = TriangleArea(lShape[indices[i]], lShape[indices[i + 1u]], lShape[indices[i + 2u]]);
        EXPECT_GT(area, 0.0f);
        totalArea += area;
    }
    EXPECT_TRUE(IsNear(totalArea, 12.0f, 1.0e-2f));
}

TEST(SpriteAutoMesh, AutoMeshAndNormalizedBoneSkinWeights)
{
    constexpr std::uint32_t kSize = 20;
    std::vector<std::uint8_t> alpha(kSize * kSize, 0u);
    for (std::uint32_t y = 2; y <= 17; ++y)
    {
        for (std::uint32_t x = 6; x <= 13; ++x)
        {
            alpha[y * kSize + x] = 255u;
        }
    }

    const SpriteImageView view{kSize, kSize, alpha};
    const AutoMeshSettings meshSettings{16, 0.5f, 0.8f, false};
    const SpriteTriangleMesh mesh = BuildSpriteAutoMesh(view, meshSettings);
    ASSERT_TRUE(mesh.IsValid());
    for (const SpriteMeshVertex& v : mesh.Vertices)
    {
        EXPECT_GE(v.Uv.x, 0.0f);
        EXPECT_LE(v.Uv.x, 1.0f);
        EXPECT_GE(v.Uv.y, 0.0f);
        EXPECT_LE(v.Uv.y, 1.0f);
    }

    // 6 bones (> 4) verifies top-4 influence truncation and re-normalization.
    const std::vector<BoneSegment2D> bones = {
        {0, {10.0f, 2.0f}, {10.0f, 5.0f}, 0.0f},
        {1, {10.0f, 5.0f}, {10.0f, 8.0f}, 0.0f},
        {2, {10.0f, 8.0f}, {10.0f, 11.0f}, 0.0f},
        {3, {10.0f, 11.0f}, {10.0f, 14.0f}, 0.0f},
        {4, {10.0f, 14.0f}, {10.0f, 17.0f}, 0.0f},
        {5, {2.0f, 10.0f}, {5.0f, 10.0f}, 0.0f},
    };
    const SkinWeightSettings weightSettings{2.0f, 0.25f, 0.05f, 2, 0.35f};
    const std::vector<SkinWeightEntry> weights = ComputeBoneSkinWeights(mesh, bones, weightSettings);
    ASSERT_EQ(weights.size(), mesh.Vertices.size());

    for (const SkinWeightEntry& entry : weights)
    {
        EXPECT_GE(entry.InfluenceCount, 1u);
        EXPECT_LE(entry.InfluenceCount, SkinWeightEntry::kMaxInfluences);
        EXPECT_TRUE(IsNear(entry.WeightSum(), 1.0f, 1.0e-4f));
        for (std::uint8_t i = 1; i < entry.InfluenceCount; ++i)
        {
            EXPECT_GE(entry.Weights[i - 1u], entry.Weights[i]);
            EXPECT_GE(entry.Weights[i], weightSettings.PruneThreshold - 1.0e-5f);
        }
    }
}

// ============================================================================
// 4. Rule-Based Tile Automapping Tests
// ============================================================================

TEST(TileAutomapping, CompileSkipsInvalidRulesAndOrdersByPriority)
{
    TileMapDocument schema(6, 6);
    schema.AddOrGetLayer("Terrain", 0);
    schema.AddOrGetLayer("Trim", kEmptyTileId);

    AutomapRule lowPrio;
    lowPrio.Name = "Low";
    lowPrio.Priority = 1;
    lowPrio.Conditions = {{"Terrain", {0, 0}, TilePredicateOp::AnyOf, {1}}};
    lowPrio.Outputs = {{"Trim", {0, 0}, 10, false, 1.0f}};

    AutomapRule highPrio = lowPrio;
    highPrio.Name = "High";
    highPrio.Priority = 10;

    AutomapRule missingLayer = lowPrio;
    missingLayer.Name = "Bad";
    missingLayer.Conditions = {{"NonExistent", {0, 0}, TilePredicateOp::AnyOf, {1}}};

    AutomapRule disabled = lowPrio;
    disabled.Name = "Disabled";
    disabled.Enabled = false;

    const std::vector<AutomapRule> rules = {lowPrio, missingLayer, disabled, highPrio};
    const CompiledRuleSet compiled = CompileAutomapRules(rules, schema);
    ASSERT_EQ(compiled.Rules.size(), 2u);
    EXPECT_EQ(compiled.SkippedRules, 2u);
    EXPECT_EQ(compiled.Rules[0].Name, "High");
    EXPECT_EQ(compiled.Rules[1].Name, "Low");
}

TEST(TileAutomapping, SparsePredicatesSnapshotAndOutOfBoundsBehavior)
{
    TileMapDocument map(5, 5);
    TileGridLayer& terrain = map.AddOrGetLayer("Terrain", 0);
    TileGridLayer& trim = map.AddOrGetLayer("Trim", kEmptyTileId);

    // Solid block at [1..3] x [0..2], touching top boundary y=0.
    for (int y = 0; y <= 2; ++y)
    {
        for (int x = 1; x <= 3; ++x)
        {
            terrain.Set(x, y, 1);
        }
    }

    AutomapRule northEdge;
    northEdge.Name = "North Edge";
    northEdge.Conditions = {
        {"Terrain", {0, 0}, TilePredicateOp::AnyOf, {1}},
        {"Terrain", {0, -1}, TilePredicateOp::NoneOf, {1}},
    };
    northEdge.Outputs = {{"Trim", {0, 0}, 42, false, 1.0f}};

    // Rule mutating Terrain must not affect northEdge input check when SnapshotInputs=true.
    AutomapRule mutateTerrain;
    mutateTerrain.Name = "Mutate Terrain";
    mutateTerrain.Priority = 5;
    mutateTerrain.Conditions = {{"Terrain", {0, 0}, TilePredicateOp::AnyOf, {1}}};
    mutateTerrain.Outputs = {{"Terrain", {0, 0}, 2, false, 1.0f}};

    const std::vector<AutomapRule> ruleList{northEdge, mutateTerrain};
    const CompiledRuleSet compiled = CompileAutomapRules(ruleList, map);
    const AutomapResult resultOobEmpty = ApplyAutomapRules(map, compiled, {42ull, true, true, true});
    EXPECT_EQ(resultOobEmpty.RulesEvaluated, 2u);
    EXPECT_EQ(trim.Get(1, 0), 42);
    EXPECT_EQ(trim.Get(2, 0), 42);
    EXPECT_EQ(trim.Get(3, 0), 42);
    EXPECT_EQ(trim.Get(2, 1), kEmptyTileId);

    // With OutOfBoundsAsEmpty=false, y=0 cells fail the (0, -1) condition.
    TileMapDocument mapStrict(5, 5);
    TileGridLayer& terrainStrict = mapStrict.AddOrGetLayer("Terrain", 0);
    TileGridLayer& trimStrict = mapStrict.AddOrGetLayer("Trim", kEmptyTileId);
    terrainStrict.Set(2, 0, 1);
    const std::vector<AutomapRule> strictRules{northEdge};
    const CompiledRuleSet compiledStrict = CompileAutomapRules(strictRules, mapStrict);
    (void)ApplyAutomapRules(mapStrict, compiledStrict, {42ull, false, true, true});
    EXPECT_EQ(trimStrict.Get(2, 0), kEmptyTileId);
}

TEST(TileAutomapping, DeterministicProbabilityAndScatterStamping)
{
    auto buildDoc = []() {
        TileMapDocument doc(8, 8);
        doc.AddOrGetLayer("Terrain", 1);
        doc.AddOrGetLayer("Props", kEmptyTileId);
        return doc;
    };

    AutomapRule scatterRule;
    scatterRule.Name = "Scatter Grass";
    scatterRule.Probability = 0.6f;
    scatterRule.Conditions = {{"Terrain", {0, 0}, TilePredicateOp::AnyOf, {1}}};
    scatterRule.Outputs = {
        {"Props", {0, 0}, 100, true, 1.0f},
        {"Props", {0, 0}, 101, true, 1.0f},
        {"Props", {0, 0}, 102, true, 1.0f},
    };

    TileMapDocument docA = buildDoc();
    TileMapDocument docB = buildDoc();
    TileMapDocument docC = buildDoc();
    const std::vector<AutomapRule> scatterRules{scatterRule};
    const CompiledRuleSet compiled = CompileAutomapRules(scatterRules, docA);

    const AutomapResult resA = ApplyAutomapRules(docA, compiled, {777ull, true, true, true});
    const AutomapResult resB = ApplyAutomapRules(docB, compiled, {777ull, true, true, true});
    const AutomapResult resC = ApplyAutomapRules(docC, compiled, {999ull, true, true, true});

    EXPECT_EQ(resA.MatchesFound, resB.MatchesFound);
    EXPECT_EQ(resA.TilesStamped, resB.TilesStamped);
    EXPECT_EQ(resA.ScatterChoices, resB.ScatterChoices);
    EXPECT_EQ(docA.LayerAt(1).Cells(), docB.LayerAt(1).Cells());
    EXPECT_GT(resA.MatchesFound, 0u);
    EXPECT_LT(resA.MatchesFound, 64u);
    EXPECT_NE(docA.LayerAt(1).Cells(), docC.LayerAt(1).Cells());

    std::set<TileId> distinctProps;
    for (const TileId id : docA.LayerAt(1).Cells())
    {
        if (id != kEmptyTileId)
            distinctProps.insert(id);
    }
    EXPECT_GT(distinctProps.size(), 1u);
}

TEST(PixelAndTileSceneBuilder, ExportsSpriteSheetAutoMeshAndSpawnsEntities)
{
    TestUtils::ScopedTempDir temp(TestUtils::MakeUniqueTempDirectory("ptt_sprite_export"));
    ECS::World world;

    PixelCanvas canvas(16, 16, PixelColorMode::Rgba, 2);
    const Rgba8 color{80, 200, 180, 255};
    canvas.DrawLineStroke({3, 3}, {12, 3}, color, true);
    canvas.DrawLineStroke({3, 3}, {3, 12}, color, true);
    canvas.DrawLineStroke({3, 12}, {12, 12}, color, true);
    canvas.DrawLineStroke({12, 3}, {12, 12}, color, true);
    canvas.FloodFill({7, 7}, color, 0, false);

    PixelAndTileToolSettings settings;
    PixelAndTileSceneOverrides overrides;
    const PixelAndTileSpawnReport report = ExportAndSpawnSpriteAutoMesh(
        world, canvas, settings, overrides, temp.Path(), {}, nullptr);

    ASSERT_TRUE(report.RootEntity.IsValid());
    EXPECT_GT(report.MeshVertices, 0u);
    EXPECT_GT(report.MeshTriangles, 0u);
    EXPECT_TRUE(std::filesystem::exists(temp.Path() / "pixel_spritesheet.png"));
    EXPECT_TRUE(std::filesystem::exists(temp.Path() / "sprite_automesh.obj"));
    EXPECT_TRUE(std::filesystem::exists(temp.Path() / "sprite_skin_weights.json"));

    bool sawSprite2D = false;
    world.Query<ECS::Read<Components::Sprite2D>>().Each(
        [&](ECS::EntityHandle, const Components::Sprite2D&) { sawSprite2D = true; });
    EXPECT_TRUE(sawSprite2D);
}

TEST(PixelAndTileSceneBuilder, SpawnsAutomappedGridAndHexSpiralBoardWithOverrides)
{
    TestUtils::ScopedTempDir temp(TestUtils::MakeUniqueTempDirectory("ptt_tilemap"));
    const GUID customTile = GUID::Derive(GUID::Null(), "test:custom-tile-model");

    // 1. Automapped grid with terrain tile override
    {
        ECS::World world;
        PixelAndTileToolSettings settings;
        PixelAndTileSceneOverrides overrides;
        overrides.BoardMode = TileBoardMode::AutomappedGrid;
        overrides.TerrainTileAsset = customTile;

        const PixelAndTileSpawnReport report = SpawnTilemapInWorld(
            world, settings, overrides, temp.Path() / "grid", {}, nullptr);
        ASSERT_TRUE(report.RootEntity.IsValid());
        EXPECT_GT(report.TilesSpawned, 0);

        int overridden = 0;
        world.Query<ECS::Read<Components::MeshRenderer>>().Each(
            [&](ECS::EntityHandle, const Components::MeshRenderer& mr) {
                if (mr.modelAssetGuid.ToGuid() == customTile)
                    ++overridden;
            });
        EXPECT_GT(overridden, 0);
    }

    // 2. Hex spiral board default mesh generation
    {
        ECS::World world;
        PixelAndTileToolSettings settings;
        settings.HexSpiralRadius = 2;
        PixelAndTileSceneOverrides overrides;
        overrides.BoardMode = TileBoardMode::HexSpiralBoard;

        const PixelAndTileSpawnReport report = SpawnTilemapInWorld(
            world, settings, overrides, temp.Path() / "hex", {}, nullptr);
        ASSERT_TRUE(report.RootEntity.IsValid());
        EXPECT_EQ(report.TilesSpawned, 19);
        EXPECT_TRUE(std::filesystem::exists(temp.Path() / "hex" / "hex_spiral_board.obj"));
    }
}

TEST(PixelToolsExporter, ExportsScaledSpritePngAndDecodesBack)
{
    TestUtils::ScopedTempDir temp(TestUtils::MakeUniqueTempDirectory("ptt_sprite_png_export"));
    const std::filesystem::path outputPath = temp.Path() / "nested" / "sprites" / "hero_sheet.png";

    PixelCanvas canvas(8, 6, PixelColorMode::Rgba, 2);
    const Rgba8 frame0Color{240, 80, 40, 255};
    const Rgba8 frame1Color{40, 180, 220, 255};
    canvas.SetPixelRgba(2, 1, frame0Color, false);
    ASSERT_TRUE(canvas.SetActiveFrame(1));
    canvas.SetPixelRgba(3, 2, frame1Color, false);

    constexpr std::uint32_t kScale = 2u;
    std::uint32_t outW = 0u;
    std::uint32_t outH = 0u;
    std::string error;
    ASSERT_TRUE(ExportCanvasSpriteSheetToPng(canvas, outputPath, kScale, &outW, &outH, &error)) << error;
    EXPECT_EQ(outW, 8u * 2u * kScale);
    EXPECT_EQ(outH, 6u * kScale);
    ASSERT_TRUE(std::filesystem::exists(outputPath));

    std::ifstream in(outputPath, std::ios::binary);
    ASSERT_TRUE(in.is_open());
    const std::vector<std::uint8_t> bytes{
        std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    ASSERT_FALSE(bytes.empty());

    const Image::Image8 decoded = Image::Decode8(bytes, outputPath.string(), Image::DecodeChannels::Rgba);
    ASSERT_TRUE(decoded.Valid);
    EXPECT_EQ(decoded.Width, outW);
    EXPECT_EQ(decoded.Height, outH);
    EXPECT_EQ(decoded.Channels, 4u);
    ASSERT_EQ(decoded.Pixels.size(), static_cast<std::size_t>(outW) * outH * 4u);

    auto pixelAt = [&](std::uint32_t x, std::uint32_t y) -> Rgba8 {
        const std::size_t i = (static_cast<std::size_t>(y) * outW + x) * 4u;
        return Rgba8{decoded.Pixels[i + 0u], decoded.Pixels[i + 1u], decoded.Pixels[i + 2u], decoded.Pixels[i + 3u]};
    };

    // Frame 0 pixel (2, 1) scaled 2x -> (4..5, 2..3).
    EXPECT_EQ(pixelAt(4u, 2u), frame0Color);
    EXPECT_EQ(pixelAt(5u, 3u), frame0Color);
    // Frame 1 pixel (3, 2) offset by 8*2=16, scaled 2x -> (22..23, 4..5).
    EXPECT_EQ(pixelAt(22u, 4u), frame1Color);
    EXPECT_EQ(pixelAt(23u, 5u), frame1Color);

    // Confirm invalid inputs fail cleanly with an error message.
    EXPECT_FALSE(ExportPixelRgbaToPng(temp.Path() / "bad.png", 4u, 4u, {1u, 2u, 3u}, &error));
    EXPECT_FALSE(error.empty());
    error.clear();
    EXPECT_FALSE(ExportCanvasFrameToPng(canvas, 99u, temp.Path() / "oob.png", 1u, nullptr, nullptr, &error));
    EXPECT_FALSE(error.empty());
}

} // namespace
} // namespace GameEngine::PixelAndTileTools
