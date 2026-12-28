#pragma once

#include "AssetCore/GUID.h"
#include "Mathematics/WorldPosition.h"
#include "Scene/WorldPartitionGrid.h"

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace GameEngine::Scene
{

/// Single entity assignment inside a deterministic One-File-Per-Actor (OFPA) manifest.
struct OfpaActorEntry
{
    GUID ActorGuid{};
    std::string ActorName;
    /// Optional safe relative file path under the project root. Generated deterministically
    /// as `<RootDir>/<x>_<y>_<z>/<compact-guid-lower>.actor` when left empty.
    std::string RelativePath;
    /// Authoritatively recomputed from WorldPos, CellSizeMeters, and PartitionMode during AssignActor.
    WorldCellCoord Cell{};
    StreamingLayer Layer = StreamingLayer::Geometry;
    Mathematics::WorldPosition WorldPos{};
    /// Optional 64-bit FNV-1a content digest of the actor payload file.
    uint64_t ContentHash = 0u;
    bool Dirty = false;
};

/// Partial save/load descriptor summarizing one tile and its conflict-free GUID roster.
struct OfpaTileDescriptor
{
    WorldCellCoord Cell{};
    std::string TileFilePath;
    /// Deterministically sorted ascending by GUID.
    std::vector<GUID> ActorGuids;
    /// Deterministic 64-bit FNV-1a digest over all actor metadata inside the tile.
    uint64_t TileDigest = 0u;
    bool Dirty = false;
};

/// Deterministic One-File-Per-Actor (OFPA) tile manifest assigning entities to cell files
/// with conflict-free GUID ordering, path-collision rejection, and partial tile save/load support.
class OfpaTileManifest
{
  public:
    explicit OfpaTileManifest(double cellSizeMeters = 64.0,
                              PartitionMode mode = PartitionMode::Grid2D,
                              std::string rootDir = "Actors");

    bool Configure(double cellSizeMeters, PartitionMode mode, std::string rootDir, std::string* outError = nullptr);

    double GetCellSizeMeters() const { return m_CellSizeMeters; }
    PartitionMode GetMode() const { return m_Mode; }
    const std::string& GetRootDir() const { return m_RootDir; }

    size_t GetActorCount() const { return m_Actors.size(); }
    size_t GetTileCount() const { return m_Tiles.size(); }

    /// Assigns or updates an actor entry, placing it into the authoritative cell for entry.WorldPos.
    /// Rejects null GUIDs, non-finite coordinates, unsafe paths, and path collisions across distinct GUIDs.
    /// Moving an actor across cell borders marks both old and new tiles dirty.
    bool AssignActor(const OfpaActorEntry& entry, std::string* outError = nullptr);

    /// Removes an actor by GUID and marks its tile dirty. Returns true if the actor existed.
    bool RemoveActor(const GUID& guid);

    const OfpaActorEntry* FindActor(const GUID& guid) const;
    std::optional<WorldCellCoord> FindActorCell(const GUID& guid) const;

    /// Returns all actors assigned to `cell`, sorted ascending by GUID.
    std::vector<OfpaActorEntry> GetActorsInCell(const WorldCellCoord& cell) const;

    /// Returns descriptors for all non-empty or dirty tiles, sorted ascending by WorldCellCoord.
    std::vector<OfpaTileDescriptor> GetAllTileDescriptors() const;

    std::optional<OfpaTileDescriptor> GetTileDescriptor(const WorldCellCoord& cell) const;

    /// Partial save set: tiles with Dirty == true, sorted ascending by WorldCellCoord.
    std::vector<OfpaTileDescriptor> GetDirtyTiles() const;

    /// Partial load set: descriptors matching the requested cell coordinates, sorted ascending.
    std::vector<OfpaTileDescriptor> GetTilesForCells(std::span<const WorldCellCoord> cells) const;

    void ClearDirtyFlag(const WorldCellCoord& cell);
    void ClearAllDirtyFlags();

    /// Deterministic 64-bit FNV-1a digest over the entire manifest, independent of insertion order.
    uint64_t ComputeManifestDigest() const;

    /// Canonical relative path builders for actors and partial tile descriptors.
    std::string BuildActorRelativePath(const WorldCellCoord& cell, const GUID& guid) const;
    std::string BuildTileRelativePath(const WorldCellCoord& cell) const;

    /// Deterministic full-manifest JSON serialization/deserialization.
    std::string SerializeJson() const;
    static bool DeserializeJson(std::string_view jsonText, OfpaTileManifest& outManifest, std::string& outError);

    /// Partial single-tile JSON save/load descriptor helpers.
    bool SerializeTileJson(const WorldCellCoord& cell, std::string& outJson, std::string& outError) const;
    /// Atomically replaces only the actors belonging to the tile described by `tileJson`.
    bool ApplyTileJson(std::string_view tileJson, std::string& outError);

    bool SaveToFile(const std::filesystem::path& path, std::string& outError) const;
    static bool LoadFromFile(const std::filesystem::path& path, OfpaTileManifest& outManifest, std::string& outError);

  private:
    struct TileRecord
    {
        std::vector<GUID> ActorGuids; // kept sorted ascending
        bool Dirty = false;
    };

    WorldCellCoord NormalizeCell(const WorldCellCoord& cell) const noexcept;
    void InsertGuidIntoTile(const WorldCellCoord& cell, const GUID& guid);
    void RemoveGuidFromTile(const WorldCellCoord& cell, const GUID& guid);
    OfpaTileDescriptor BuildTileDescriptor(const WorldCellCoord& cell, const TileRecord& tile) const;
    uint64_t ComputeTileDigest(const TileRecord& tile) const;

    double m_CellSizeMeters = 64.0;
    PartitionMode m_Mode = PartitionMode::Grid2D;
    std::string m_RootDir = "Actors";

    // Ordered maps guarantee deterministic GUID and cell iteration across platforms and insertion orders.
    std::map<GUID, OfpaActorEntry> m_Actors;
    std::map<WorldCellCoord, TileRecord> m_Tiles;
    std::unordered_map<std::string, GUID> m_LowerPathOwners;
};

} // namespace GameEngine::Scene
