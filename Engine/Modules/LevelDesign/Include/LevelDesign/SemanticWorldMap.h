#pragma once

#include "LevelDesign/PolyMesh.h"
#include "Mathematics/Geometry.h"
#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"
#include "Types/FlatMap.h"
#include "Types/FlatSet.h"
#include "Types/Types.h"

#include <nlohmann/json.hpp>

#include <span>
#include <string>
#include <vector>

namespace GameEngine::LevelDesign
{

enum class SemanticCellKind : uint8
{
    Empty = 0,
    Grass,
    Road,
    Sidewalk,
    Building,
    Trees,
    Water,
    Plaza,
    Props
};

struct SemanticCell
{
    SemanticCellKind Kind = SemanticCellKind::Empty;
    float32 ElevationMeters = 0.0f;
    uint8 Stories = 2u;
    uint8 Variant = 0u;

    bool operator==(const SemanticCell&) const = default;
};

struct SemanticChunkCoord
{
    int32 X = 0;
    int32 Z = 0;

    bool operator==(const SemanticChunkCoord&) const = default;
    bool operator<(const SemanticChunkCoord& rhs) const
    {
        if (X != rhs.X)
            return X < rhs.X;
        return Z < rhs.Z;
    }
};

struct SemanticWorldMapConfig
{
    float32 CellSizeMeters = 2.0f;
    uint32 ChunkCells = 5u; // default 5 * 2m = 10m blocks
    float32 StoryHeightMeters = 3.2f;
    float32 RoadRecessMeters = 0.08f;
    float32 SidewalkCurbMeters = 0.14f;
    float32 WaterDepthMeters = 0.45f;
    uint32 WorldSeed = 1337u;
    bool PitchedRoofs = true;
    bool FacadeWindows = true;
    FlatMap<std::string, std::string> PropAssets;
};

struct SemanticPropPlacement
{
    std::string Category;
    Mathematics::Vector3 Position{};
    float32 YawRadians = 0.0f;
    float32 Scale = 1.0f;
    uint32 Variant = 0u;
};

struct SemanticChunkBuild
{
    SemanticChunkCoord Coord{};
    uint64 Revision = 0u;
    Mathematics::AABB Bounds = Mathematics::AABB::Empty();
    PolyMesh TerrainAndRoadsMesh;
    PolyMesh StructuresMesh;
    std::vector<SemanticPropPlacement> Props;
    std::vector<Mathematics::AABB> CollisionBoxes;
};

class SemanticWorldMap
{
  public:
    explicit SemanticWorldMap(SemanticWorldMapConfig config = {});

    const SemanticWorldMapConfig& Config() const { return m_Config; }
    void SetPropAsset(const std::string& category, const std::string& assetPath);

    SemanticChunkCoord CellToChunk(int32 gx, int32 gz) const;
    bool SetCell(int32 gx, int32 gz, const SemanticCell& cell);
    uint32 PaintRect(int32 minX, int32 minZ, int32 maxX, int32 maxZ, const SemanticCell& cell);
    uint32 PaintBrush(float32 worldX, float32 worldZ, float32 radiusMeters, const SemanticCell& cell);
    uint32 PaintPolyline(std::span<const Mathematics::Vector2> worldPointsXZ,
                         float32 halfWidthMeters,
                         const SemanticCell& cell);

    SemanticCell GetCell(int32 gx, int32 gz) const;

    std::vector<SemanticChunkCoord> DirtyChunks() const;
    std::vector<SemanticChunkCoord> RebuildDirtyChunks();

    const SemanticChunkBuild* FindChunk(SemanticChunkCoord coord) const;
    std::vector<SemanticChunkCoord> AllChunks() const;

    nlohmann::json ToJson() const;
    static bool FromJson(const nlohmann::json& j, SemanticWorldMap& outMap, std::string* outError = nullptr);

  private:
    SemanticChunkBuild BuildChunk(SemanticChunkCoord coord, uint64 nextRevision) const;
    void MarkChunkDirty(SemanticChunkCoord coord);

    SemanticWorldMapConfig m_Config;
    FlatMap<uint64, SemanticCell> m_Cells;
    FlatMap<uint64, SemanticChunkBuild> m_Chunks;
    FlatSet<uint64> m_DirtyChunkKeys;
};

} // namespace GameEngine::LevelDesign
