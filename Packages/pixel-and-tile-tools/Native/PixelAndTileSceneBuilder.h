#pragma once

#include "AssetCore/GUID.h"
#include "Components/Transform.h"
#include "ECS/ECS.h"
#include "HexAndDiamondTiles.h"
#include "PixelArtTools.h"
#include "SpriteAutoMesh.h"
#include "TileAutomapping.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace GameEngine
{
class AssetRegistry;
}

namespace GameEngine::ECS
{
class World;
}

namespace GameEngine::PixelAndTileTools
{

struct PixelAndTileToolSettings
{
    HexOrientation Orientation = HexOrientation::PointyTop;
    HexOffsetLayout OffsetLayout = HexOffsetLayout::OddR;
    float HexSize = 28.0f;
    int HexSpiralRadius = 2;

    DiamondStaggerAxis StaggerAxis = DiamondStaggerAxis::Y;
    DiamondStaggerIndex StaggerIndex = DiamondStaggerIndex::Odd;
    float DiamondTileWidth = 64.0f;
    float DiamondTileHeight = 32.0f;

    SymmetryMode Symmetry = SymmetryMode::Horizontal;
    bool PixelPerfectStroke = true;

    int AlphaThreshold = 16;
    float MeshPaddingPixels = 0.5f;
    float MeshSimplifyEpsilon = 1.0f;
    int SkinSmoothIterations = 2;
    float SkinPruneThreshold = 0.02f;

    int AutomapSeed = 1337;
    float AutomapProbability = 0.85f;
    bool AutomapEnableScatter = true;

    bool operator==(const PixelAndTileToolSettings&) const = default;
    void Sanitize();
};

enum class TileBoardMode : std::uint8_t
{
    AutomappedGrid = 0,
    HexSpiralBoard = 1
};

const char* TileBoardModeLabel(TileBoardMode mode);

// User-configurable texture, tile, prop, and material replacement overrides.
struct PixelAndTileSceneOverrides
{
    TileBoardMode BoardMode = TileBoardMode::AutomappedGrid;
    GUID SourceSpriteTexture;
    GUID TerrainTileAsset;
    GUID EdgeTileAsset;
    GUID PropTileAsset;
    GUID TileMaterialAsset;
    float TileWorldSize = 1.0f;
    float TileElevation = 0.25f;
    bool ReplacePrevious = true;

    bool operator==(const PixelAndTileSceneOverrides&) const = default;
    void Sanitize();
};

struct PixelAndTileSpawnReport
{
    ECS::EntityHandle RootEntity{};
    int EntitiesSpawned = 0;
    int TilesSpawned = 0;
    std::size_t MeshVertices = 0;
    std::size_t MeshTriangles = 0;
    std::vector<std::filesystem::path> WrittenFiles;
    std::string Summary;
};

using RegisterAssetsFn = std::function<void(const std::vector<std::filesystem::path>&)>;

TileMapDocument BuildSampleTileMapDocument();
std::vector<AutomapRule> BuildSampleAutomapRules(float probability, bool scatter);

// Exports the pixel canvas (or SourceSpriteTexture) as PNG + contoured auto-mesh OBJ + MAT + skin
// weights JSON, and spawns both a 3D contoured mesh entity and a Sprite2D entity in the world.
PixelAndTileSpawnReport ExportAndSpawnSpriteAutoMesh(
    ECS::World& world,
    const PixelCanvas& canvas,
    const PixelAndTileToolSettings& settings,
    const PixelAndTileSceneOverrides& overrides,
    const std::filesystem::path& outputAssetDir,
    const RegisterAssetsFn& registerAssets,
    AssetRegistry* registry,
    const Components::Transform& rootTransform = {});

// Spawns either an automapped 3D tile grid or a hexagonal spiral board into the scene, replacing
// any layer that has a valid Model/Prefab/Material override.
PixelAndTileSpawnReport SpawnTilemapInWorld(
    ECS::World& world,
    const PixelAndTileToolSettings& settings,
    const PixelAndTileSceneOverrides& overrides,
    const std::filesystem::path& outputAssetDir,
    const RegisterAssetsFn& registerAssets,
    AssetRegistry* registry,
    const Components::Transform& rootTransform = {});

} // namespace GameEngine::PixelAndTileTools
