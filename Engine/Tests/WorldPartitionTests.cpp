#include "Scene/OfpaTileManifest.h"
#include "Scene/WorldPartitionGrid.h"

#include <gtest/gtest.h>

#include <cmath>
#include <string>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::Scene;

namespace
{

WorldPartitionGridConfig MakeDefaultTestConfig(PartitionMode mode = PartitionMode::Grid2D)
{
    WorldPartitionGridConfig cfg;
    cfg.CellSizeMeters = 64.0;
    cfg.Mode = mode;
    cfg.LookAheadSeconds = 0.0;
    cfg.MaxPredictionMeters = 0.0;
    cfg.LayerBudgets[static_cast<size_t>(StreamingLayer::Geometry)] =
        StreamingLayerBudget{100.0, 140.0, 300.0, 360.0, 4u, 2u};
    return cfg;
}

} // namespace

TEST(WorldPartitionTests, PositionToCellAndHashingHandleLargeWorldCoordinates)
{
    const Mathematics::WorldPosition largePos(10'000'032.0, -25'000'000.0, -640'000.5);
    const WorldCellCoord c2d = PositionToCell(largePos, 64.0, PartitionMode::Grid2D);
    EXPECT_EQ(c2d.X, 156250);
    EXPECT_EQ(c2d.Y, 0);
    EXPECT_EQ(c2d.Z, -10001);

    const WorldCellCoord c3d = PositionToCell(largePos, 64.0, PartitionMode::Grid3D);
    EXPECT_EQ(c3d.X, 156250);
    EXPECT_EQ(c3d.Y, -390625);
    EXPECT_EQ(c3d.Z, -10001);

    EXPECT_NE(HashWorldCellCoord(c2d), HashWorldCellCoord(c3d));
    EXPECT_EQ(HashWorldCellCoord(c3d), HashWorldCellCoord(WorldCellCoord{156250, -390625, -10001}));
}

TEST(WorldPartitionTests, HlodToCellHandoffEnforcesLegalChainAndHysteresis)
{
    WorldPartitionGrid grid;
    std::string error;
    ASSERT_TRUE(grid.Configure(MakeDefaultTestConfig(), &error)) << error;

    WorldPartitionCellDescriptor cell;
    cell.Coord = WorldCellCoord{0, 0, 0};
    cell.Layer = StreamingLayer::Geometry;
    cell.DetailAssetPath = "Scenes/cell_0_0_0.scene";
    cell.HlodAssetPath = "Scenes/cell_0_0_0_hlod.scene";
    ASSERT_TRUE(grid.RegisterCell(cell, &error)) << error;

    std::vector<WorldCellTransition> tr;
    // Far outside HLOD exit radius -> Unloaded.
    ASSERT_TRUE(grid.Evaluate(Mathematics::WorldPosition(500.0, 0.0, 32.0), {}, tr, &error)) << error;
    EXPECT_EQ(grid.GetCellState(StreamingLayer::Geometry, cell.Coord), WorldCellState::Unloaded);
    EXPECT_FALSE(grid.IsHlodVisible(StreamingLayer::Geometry, cell.Coord));

    // Inside HLOD enter radius (250m from cell [0,64] -> dist = 186m <= 300m) -> HlodOnly.
    tr.clear();
    ASSERT_TRUE(grid.Evaluate(Mathematics::WorldPosition(250.0, 0.0, 32.0), {}, tr, &error)) << error;
    EXPECT_EQ(grid.GetCellState(StreamingLayer::Geometry, cell.Coord), WorldCellState::HlodOnly);
    EXPECT_TRUE(grid.IsHlodVisible(StreamingLayer::Geometry, cell.Coord));

    // Inside geometry enter radius (100m from cell [0,64] -> dist = 36m <= 100m) -> Loading (HLOD still visible).
    tr.clear();
    ASSERT_TRUE(grid.Evaluate(Mathematics::WorldPosition(100.0, 0.0, 32.0), {}, tr, &error)) << error;
    EXPECT_EQ(grid.GetCellState(StreamingLayer::Geometry, cell.Coord), WorldCellState::Loading);
    EXPECT_TRUE(grid.IsHlodVisible(StreamingLayer::Geometry, cell.Coord));

    // Load succeeds -> Resident (HLOD hidden).
    tr.clear();
    ASSERT_TRUE(grid.NotifyLoadComplete(StreamingLayer::Geometry, cell.Coord, true, &tr));
    EXPECT_EQ(grid.GetCellState(StreamingLayer::Geometry, cell.Coord), WorldCellState::Resident);
    EXPECT_FALSE(grid.IsHlodVisible(StreamingLayer::Geometry, cell.Coord));

    // Inside hysteresis band (dist = 120m: > EnterRadius 100m, <= ExitRadius 140m) -> stays Resident.
    tr.clear();
    ASSERT_TRUE(grid.Evaluate(Mathematics::WorldPosition(184.0, 0.0, 32.0), {}, tr, &error)) << error;
    EXPECT_EQ(grid.GetCellState(StreamingLayer::Geometry, cell.Coord), WorldCellState::Resident);

    // Beyond ExitRadius (dist = 150m > 140m) -> Unloading (HLOD becomes visible again).
    tr.clear();
    ASSERT_TRUE(grid.Evaluate(Mathematics::WorldPosition(214.0, 0.0, 32.0), {}, tr, &error)) << error;
    EXPECT_EQ(grid.GetCellState(StreamingLayer::Geometry, cell.Coord), WorldCellState::Unloading);
    EXPECT_TRUE(grid.IsHlodVisible(StreamingLayer::Geometry, cell.Coord));

    // Unload completes while still inside HLOD band -> HlodOnly.
    tr.clear();
    ASSERT_TRUE(grid.NotifyUnloadComplete(StreamingLayer::Geometry, cell.Coord, &tr));
    EXPECT_EQ(grid.GetCellState(StreamingLayer::Geometry, cell.Coord), WorldCellState::HlodOnly);
    EXPECT_TRUE(grid.IsHlodVisible(StreamingLayer::Geometry, cell.Coord));

    // Move beyond HlodExitRadius (dist = 400m > 360m) -> Unloaded.
    tr.clear();
    ASSERT_TRUE(grid.Evaluate(Mathematics::WorldPosition(464.0, 0.0, 32.0), {}, tr, &error)) << error;
    EXPECT_EQ(grid.GetCellState(StreamingLayer::Geometry, cell.Coord), WorldCellState::Unloaded);
    EXPECT_FALSE(grid.IsHlodVisible(StreamingLayer::Geometry, cell.Coord));

    // Deterministic JSON round-trip.
    const std::string json = grid.SerializeJson();
    WorldPartitionGrid restored;
    ASSERT_TRUE(WorldPartitionGrid::DeserializeJson(json, restored, error)) << error;
    EXPECT_EQ(restored.GetCellCount(), 1u);
}

TEST(WorldPartitionTests, OfpaTileManifestIsDeterministicRejectsCollisionsAndSupportsPartialSave)
{
    const GUID guidA = GUID::Generate();
    const GUID guidB = GUID::Generate();

    OfpaActorEntry a;
    a.ActorGuid = guidA;
    a.ActorName = "TreeA";
    a.WorldPos = Mathematics::WorldPosition(10.0, 0.0, 10.0);

    OfpaActorEntry b;
    b.ActorGuid = guidB;
    b.ActorName = "RockB";
    b.WorldPos = Mathematics::WorldPosition(200.0, 0.0, 10.0);

    OfpaTileManifest m1(64.0, PartitionMode::Grid2D, "Actors");
    OfpaTileManifest m2(64.0, PartitionMode::Grid2D, "Actors");
    std::string error;

    ASSERT_TRUE(m1.AssignActor(a, &error)) << error;
    ASSERT_TRUE(m1.AssignActor(b, &error)) << error;

    ASSERT_TRUE(m2.AssignActor(b, &error)) << error;
    ASSERT_TRUE(m2.AssignActor(a, &error)) << error;

    EXPECT_EQ(m1.ComputeManifestDigest(), m2.ComputeManifestDigest());
    EXPECT_EQ(m1.SerializeJson(), m2.SerializeJson());

    // Reject case-insensitive relative path collision across distinct GUIDs.
    OfpaActorEntry collide;
    collide.ActorGuid = GUID::Generate();
    collide.ActorName = "Dup";
    collide.WorldPos = Mathematics::WorldPosition(12.0, 0.0, 12.0);
    collide.RelativePath = "Actors/0_0_0/SHARED.actor";
    ASSERT_TRUE(m1.AssignActor(collide, &error)) << error;

    OfpaActorEntry collide2 = collide;
    collide2.ActorGuid = GUID::Generate();
    collide2.RelativePath = "Actors/0_0_0/shared.actor";
    EXPECT_FALSE(m1.AssignActor(collide2, &error));

    // Move actor across cell borders -> marks both old and new tiles dirty.
    m1.ClearAllDirtyFlags();
    const auto oldCell = m1.FindActorCell(guidA);
    ASSERT_TRUE(oldCell.has_value());
    a.WorldPos = Mathematics::WorldPosition(140.0, 0.0, 10.0);
    ASSERT_TRUE(m1.AssignActor(a, &error)) << error;
    const auto newCell = m1.FindActorCell(guidA);
    ASSERT_TRUE(newCell.has_value());
    EXPECT_NE(*oldCell, *newCell);
    EXPECT_GE(m1.GetDirtyTiles().size(), 2u);

    // Partial tile JSON save/apply.
    std::string tileJson;
    ASSERT_TRUE(m1.SerializeTileJson(*newCell, tileJson, error)) << error;
    OfpaTileManifest m3(64.0, PartitionMode::Grid2D, "Actors");
    ASSERT_TRUE(m3.ApplyTileJson(tileJson, error)) << error;
    EXPECT_TRUE(m3.FindActor(guidA) != nullptr);
    EXPECT_EQ(m3.FindActor(guidB), nullptr);
}
