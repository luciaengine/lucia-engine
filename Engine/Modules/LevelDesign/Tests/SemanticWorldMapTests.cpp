#include "Engine/LevelDesign/LevelMeshConversion.h"
#include "LevelDesign/SemanticWorldMap.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>

using namespace GameEngine;
using namespace GameEngine::LevelDesign;

namespace
{

size_t CountPropsByCategory(const SemanticChunkBuild& chunk, std::string_view category)
{
    return static_cast<size_t>(std::count_if(chunk.Props.begin(), chunk.Props.end(),
                                             [category](const SemanticPropPlacement& p)
                                             { return p.Category == category; }));
}

} // namespace

TEST(SemanticWorldMapTests, CityBlockGeneratesMeshesPropsAndTenMeterChunkBounds)
{
    SemanticWorldMap map; // default: 2m cells, 5x5 cells = 10m chunks
    map.PaintRect(0, 0, 4, 0, {SemanticCellKind::Road});
    map.PaintRect(0, 1, 4, 1, {SemanticCellKind::Sidewalk});
    map.PaintRect(0, 2, 1, 3, {SemanticCellKind::Building, 0.0f, 3u});
    map.SetCell(2, 2, {SemanticCellKind::Plaza});
    map.SetCell(3, 2, {SemanticCellKind::Trees});
    map.SetCell(4, 2, {SemanticCellKind::Water});
    map.SetCell(2, 3, {SemanticCellKind::Props});

    const std::vector<SemanticChunkCoord> rebuilt = map.RebuildDirtyChunks();
    ASSERT_FALSE(rebuilt.empty());
    const SemanticChunkBuild* chunk = map.FindChunk({0, 0});
    ASSERT_NE(chunk, nullptr);
    EXPECT_EQ(chunk->Revision, 1u);
    EXPECT_FALSE(chunk->TerrainAndRoadsMesh.Empty());
    EXPECT_FALSE(chunk->StructuresMesh.Empty());
    EXPECT_GE(CountPropsByCategory(*chunk, "tree"), 1u);
    EXPECT_GE(CountPropsByCategory(*chunk, "street_lamp"), 1u);
    EXPECT_GE(CountPropsByCategory(*chunk, "prop"), 1u);
    EXPECT_EQ(chunk->CollisionBoxes.size(), 2u); // 1 merged 2x2 building + 1 tree trunk
    EXPECT_NEAR(chunk->Bounds.max.x - chunk->Bounds.min.x, 10.0f, 1.0e-4f);
    EXPECT_NEAR(chunk->Bounds.max.y, 9.6f + 0.22f, 1.0e-4f); // 3 stories * 3.2m + flat parapet lip
}

TEST(SemanticWorldMapTests, InteriorEditRebuildsOnlyOwningChunk)
{
    SemanticWorldMap map;
    map.PaintRect(0, 0, 14, 4, {SemanticCellKind::Grass}); // chunks (0,0), (1,0), (2,0)
    map.RebuildDirtyChunks();

    ASSERT_NE(map.FindChunk({0, 0}), nullptr);
    ASSERT_NE(map.FindChunk({1, 0}), nullptr);
    ASSERT_NE(map.FindChunk({2, 0}), nullptr);
    EXPECT_EQ(map.FindChunk({0, 0})->Revision, 1u);
    EXPECT_EQ(map.FindChunk({1, 0})->Revision, 1u);
    EXPECT_EQ(map.FindChunk({2, 0})->Revision, 1u);

    // Edit interior cell (2, 2) of chunk (0, 0)
    EXPECT_TRUE(map.SetCell(2, 2, {SemanticCellKind::Trees}));
    // No-op write should not dirty anything
    EXPECT_FALSE(map.SetCell(2, 2, {SemanticCellKind::Trees}));

    const std::vector<SemanticChunkCoord> dirty = map.DirtyChunks();
    ASSERT_EQ(dirty.size(), 1u);
    EXPECT_EQ(dirty[0], (SemanticChunkCoord{0, 0}));

    const std::vector<SemanticChunkCoord> rebuilt = map.RebuildDirtyChunks();
    ASSERT_EQ(rebuilt.size(), 1u);
    EXPECT_EQ(map.FindChunk({0, 0})->Revision, 2u);
    EXPECT_EQ(map.FindChunk({1, 0})->Revision, 1u);
    EXPECT_EQ(map.FindChunk({2, 0})->Revision, 1u);
}

TEST(SemanticWorldMapTests, CrossChunkBorderBuildingDirtiesNeighborsAndOmitsInternalWall)
{
    SemanticWorldMap map;
    map.PaintRect(0, 0, 14, 4, {SemanticCellKind::Grass});
    map.RebuildDirtyChunks();

    // Place a single 2-cell building spanning the seam between chunk (0,0) cell (4,2) and chunk (1,0) cell (5,2)
    map.SetCell(4, 2, {SemanticCellKind::Building, 0.0f, 2u});
    map.SetCell(5, 2, {SemanticCellKind::Building, 0.0f, 2u});

    const std::vector<SemanticChunkCoord> dirty = map.DirtyChunks();
    EXPECT_NE(std::find(dirty.begin(), dirty.end(), SemanticChunkCoord{0, 0}), dirty.end());
    EXPECT_NE(std::find(dirty.begin(), dirty.end(), SemanticChunkCoord{1, 0}), dirty.end());
    EXPECT_EQ(std::find(dirty.begin(), dirty.end(), SemanticChunkCoord{2, 0}), dirty.end());

    map.RebuildDirtyChunks();
    const SemanticChunkBuild* left = map.FindChunk({0, 0});
    const SemanticChunkBuild* right = map.FindChunk({1, 0});
    ASSERT_NE(left, nullptr);
    ASSERT_NE(right, nullptr);
    EXPECT_EQ(left->Revision, 2u);
    EXPECT_EQ(right->Revision, 2u);
    EXPECT_EQ(map.FindChunk({2, 0})->Revision, 1u);

    // Each half of the 2-cell building emits 3 exterior facade wall faces (shared wall omitted)
    auto countWallFaces = [](const PolyMesh& mesh)
    {
        return static_cast<size_t>(std::count_if(mesh.Faces.begin(), mesh.Faces.end(),
                                                 [](const PolyFace& f) { return f.MaterialSlot == 0u; }));
    };
    EXPECT_EQ(countWallFaces(left->StructuresMesh), 3u);
    EXPECT_EQ(countWallFaces(right->StructuresMesh), 3u);
}

TEST(SemanticWorldMapTests, PolylineAndBrushExtendWorldIntoNegativeChunks)
{
    SemanticWorldMap map;
    map.PaintRect(0, 0, 4, 4, {SemanticCellKind::Grass});
    map.RebuildDirtyChunks();
    EXPECT_EQ(map.FindChunk({0, 0})->Revision, 1u);

    const std::vector<Mathematics::Vector2> roadLine = {{-12.0f, -6.0f}, {-2.0f, -6.0f}};
    EXPECT_GT(map.PaintPolyline(roadLine, 1.5f, {SemanticCellKind::Road}), 0u);
    EXPECT_GT(map.PaintBrush(-12.0f, 2.0f, 2.2f, {SemanticCellKind::Trees}), 0u);

    map.RebuildDirtyChunks();
    EXPECT_NE(map.FindChunk({-2, -1}), nullptr);
    EXPECT_NE(map.FindChunk({-1, -1}), nullptr);
    EXPECT_NE(map.FindChunk({-2, 0}), nullptr);
    EXPECT_EQ(map.FindChunk({0, 0})->Revision, 1u) << "untouched chunk should keep revision 1";
}

TEST(SemanticWorldMapTests, JsonRoundTripReproducesIdenticalChunkGeometryAndProps)
{
    SemanticWorldMap original;
    original.PaintRect(0, 0, 4, 1, {SemanticCellKind::Road});
    original.PaintRect(0, 2, 4, 2, {SemanticCellKind::Sidewalk});
    original.PaintRect(1, 3, 2, 4, {SemanticCellKind::Building, 0.0f, 4u, 2u});
    original.SetCell(4, 3, {SemanticCellKind::Trees, 0.0f, 1u, 3u});
    original.RebuildDirtyChunks();

    const nlohmann::json serialized = original.ToJson();
    SemanticWorldMap loaded;
    std::string error;
    ASSERT_TRUE(SemanticWorldMap::FromJson(serialized, loaded, &error)) << error;
    loaded.RebuildDirtyChunks();

    const SemanticChunkBuild* a = original.FindChunk({0, 0});
    const SemanticChunkBuild* b = loaded.FindChunk({0, 0});
    ASSERT_NE(a, nullptr);
    ASSERT_NE(b, nullptr);
    EXPECT_EQ(a->TerrainAndRoadsMesh.Faces.size(), b->TerrainAndRoadsMesh.Faces.size());
    EXPECT_EQ(a->StructuresMesh.Faces.size(), b->StructuresMesh.Faces.size());
    EXPECT_EQ(a->Props.size(), b->Props.size());
    EXPECT_EQ(a->CollisionBoxes.size(), b->CollisionBoxes.size());
    for (size_t i = 0; i < a->Props.size(); ++i)
    {
        EXPECT_EQ(a->Props[i].Category, b->Props[i].Category);
        EXPECT_NEAR(a->Props[i].Position.x, b->Props[i].Position.x, 1.0e-5f);
        EXPECT_NEAR(a->Props[i].YawRadians, b->Props[i].YawRadians, 1.0e-5f);
    }
}

TEST(SemanticWorldMapTests, PitchedRoofVariantsAddRidgeAboveEaves)
{
    SemanticWorldMapConfig cfg;
    cfg.PitchedRoofs = true;
    SemanticWorldMap map(cfg);
    // Flat (variant 0), gable (variant 1), pyramid (variant 2)
    map.SetCell(0, 0, {SemanticCellKind::Building, 0.0f, 1u, 0u});
    map.SetCell(2, 0, {SemanticCellKind::Building, 0.0f, 1u, 1u});
    map.SetCell(4, 0, {SemanticCellKind::Building, 0.0f, 1u, 2u});
    map.RebuildDirtyChunks();

    const SemanticChunkBuild* chunk = map.FindChunk({0, 0});
    ASSERT_NE(chunk, nullptr);
    const float32 eaveY = cfg.StoryHeightMeters;
    const float32 expectedRidgeY = eaveY + std::clamp(0.32f * cfg.CellSizeMeters, 0.70f, 2.40f);
    EXPECT_NEAR(chunk->Bounds.max.y, expectedRidgeY, 1.0e-4f);

    const BuiltLevelMesh built = BuildLevelMesh(chunk->StructuresMesh);
    const auto parts = SplitBuiltLevelMeshByMaterial(built);
    ASSERT_EQ(parts.size(), 3u); // building_wall + building_roof + building_window
    for (const auto& mesh : parts)
    {
        ASSERT_FALSE(mesh.Vertices.empty());
        ASSERT_FALSE(mesh.Indices.empty());
        for (const auto& v : mesh.Vertices)
        {
            const float32 nLen = std::sqrt(v.Normal[0] * v.Normal[0] + v.Normal[1] * v.Normal[1] + v.Normal[2] * v.Normal[2]);
            EXPECT_NEAR(nLen, 1.0f, 1.0e-3f);
            EXPECT_TRUE(std::isfinite(v.Tangent[0]) && std::isfinite(v.Tangent[1]) && std::isfinite(v.Tangent[2]));
        }
    }
}

TEST(SemanticWorldMapTests, MergedMultiCellBuildingEmitsSingleRoofWindowsAndPropAssetsRoundTrip)
{
    SemanticWorldMapConfig cfg;
    cfg.CellSizeMeters = 2.0f;
    cfg.ChunkCells = 5u;
    cfg.PitchedRoofs = true;
    cfg.FacadeWindows = true;
    SemanticWorldMap map(cfg);
    // 3x2 contiguous 3-story gable building in chunk (0, 0)
    map.PaintRect(0, 0, 2, 1, {SemanticCellKind::Building, 0.0f, 3u, 1u});
    map.SetPropAsset("tree", "Assets/Models/PineTree.glb");
    map.RebuildDirtyChunks();

    const SemanticChunkBuild* chunk = map.FindChunk({0, 0});
    ASSERT_NE(chunk, nullptr);
    EXPECT_EQ(chunk->CollisionBoxes.size(), 1u) << "6 contiguous same-profile cells should merge into one building footprint";
    ASSERT_EQ(chunk->StructuresMesh.Materials.size(), 3u);
    EXPECT_EQ(chunk->StructuresMesh.Materials[2], "building_window");

    const float32 eaveY = 3.0f * cfg.StoryHeightMeters;
    const float32 expectedRidgeY = eaveY + std::clamp(0.32f * 4.0f, 0.70f, 2.40f);
    EXPECT_NEAR(chunk->CollisionBoxes[0].max.y, expectedRidgeY, 1.0e-4f);

    const auto parts = SplitBuiltLevelMeshByMaterial(BuildLevelMesh(chunk->StructuresMesh));
    ASSERT_EQ(parts.size(), 3u);
    for (const auto& part : parts)
    {
        EXPECT_GT(part.MaxBounds[0], part.MinBounds[0]);
        EXPECT_GT(part.MaxBounds[1], part.MinBounds[1]);
        EXPECT_GT(part.MaxBounds[2], part.MinBounds[2]);
    }

    SemanticWorldMap loaded;
    std::string err;
    ASSERT_TRUE(SemanticWorldMap::FromJson(map.ToJson(), loaded, &err)) << err;
    const std::string* asset = loaded.Config().PropAssets.Find("tree");
    ASSERT_NE(asset, nullptr);
    EXPECT_EQ(*asset, "Assets/Models/PineTree.glb");
}

TEST(SemanticWorldMapTests, LevelMeshConversionPopulatesEngineMeshBounds)
{
    SemanticWorldMapConfig cfg;
    cfg.CellSizeMeters = 2.0f;
    cfg.ChunkCells = 5u;
    SemanticWorldMap map(cfg);
    // Chunk (1, 1): cells [5..9, 5..9] -> world XZ [10..20, 10..20]
    map.PaintRect(5, 5, 7, 7, {SemanticCellKind::Building, 0.0f, 2u, 1u});
    map.RebuildDirtyChunks();

    const SemanticChunkBuild* chunk = map.FindChunk({1, 1});
    ASSERT_NE(chunk, nullptr);
    const BuiltLevelMesh built = BuildLevelMesh(chunk->StructuresMesh);

    const GameEngine::Mesh combined = ConvertBuiltLevelMeshToEngineMesh(built, "Chunk11");
    EXPECT_GE(combined.MinBounds[0], 9.95f);
    EXPECT_LE(combined.MaxBounds[0], 20.05f);
    EXPECT_GE(combined.MinBounds[2], 9.95f);
    EXPECT_LE(combined.MaxBounds[2], 20.05f);
    EXPECT_GT(combined.MaxBounds[1], combined.MinBounds[1]);

    const auto parts = SplitBuiltLevelMeshByMaterial(built);
    ASSERT_FALSE(parts.empty());
    for (const auto& part : parts)
    {
        EXPECT_GE(part.MinBounds[0], 9.95f);
        EXPECT_LE(part.MaxBounds[0], 20.05f);
        EXPECT_GE(part.MinBounds[2], 9.95f);
        EXPECT_LE(part.MaxBounds[2], 20.05f);
        EXPECT_GT(part.MaxBounds[0], part.MinBounds[0]);
        EXPECT_GT(part.MaxBounds[2], part.MinBounds[2]);
    }
}
