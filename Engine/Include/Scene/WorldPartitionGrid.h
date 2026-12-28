#pragma once

#include "Mathematics/Vector3F64.h"
#include "Mathematics/WorldPosition.h"

#include <array>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::Scene
{

/// Dimensionality of the world-partition cell grid.
enum class PartitionMode : uint8_t
{
    Grid2D = 0,
    Grid3D = 1,
};

/// Independent streaming layers with per-layer radii and residency budgets.
enum class StreamingLayer : uint8_t
{
    Geometry = 0,
    Hlod = 1,
    Props = 2,
    Count = 3,
};

inline constexpr size_t kStreamingLayerCount = static_cast<size_t>(StreamingLayer::Count);

/// Explicit HLOD-to-cell streaming lifecycle states.
/// Legal forward/return flow:
///   Unloaded -> HlodOnly -> Loading -> Resident -> Unloading -> HlodOnly -> Unloaded
/// An aborted load reverts Loading -> HlodOnly (or Unloaded beyond HlodExitRadius),
/// and re-entering EnterRadius during Unloading restores Resident.
enum class WorldCellState : uint8_t
{
    Unloaded = 0,
    HlodOnly = 1,
    Loading = 2,
    Resident = 3,
    Unloading = 4,
};

/// Returns true when the cell's HLOD proxy should be rendered to avoid holes or popping.
constexpr bool IsHlodProxyVisible(WorldCellState state) noexcept
{
    return state == WorldCellState::HlodOnly ||
           state == WorldCellState::Loading ||
           state == WorldCellState::Unloading;
}

const char* StreamingLayerName(StreamingLayer layer) noexcept;
std::optional<StreamingLayer> ParseStreamingLayer(std::string_view text) noexcept;
const char* PartitionModeName(PartitionMode mode) noexcept;
std::optional<PartitionMode> ParsePartitionMode(std::string_view text) noexcept;
bool IsFinitePoint(const Mathematics::WorldPosition& point, PartitionMode mode) noexcept;
const char* WorldCellStateName(WorldCellState state) noexcept;

/// 64-bit signed spatial cell coordinate, safe at planetary world magnitudes.
struct WorldCellCoord
{
    int64_t X = 0;
    int64_t Y = 0;
    int64_t Z = 0;

    auto operator<=>(const WorldCellCoord&) const = default;
};

/// Deterministic 64-bit hash for WorldCellCoord (FNV-1a over X, Y, Z).
uint64_t HashWorldCellCoord(const WorldCellCoord& coord) noexcept;

struct WorldCellCoordHash
{
    size_t operator()(const WorldCellCoord& coord) const noexcept
    {
        return static_cast<size_t>(HashWorldCellCoord(coord));
    }
};

/// Maps a 64-bit WorldPosition onto its partition grid cell coordinate.
/// Grid2D always produces Y = 0. Non-finite coordinates clamp safely to 0.
WorldCellCoord PositionToCell(const Mathematics::WorldPosition& position,
                              double cellSizeMeters,
                              PartitionMode mode = PartitionMode::Grid2D) noexcept;

/// Returns the world-space axis-aligned minimum and maximum corners of `coord`.
/// In Grid2D, Y bounds span [minY, maxY].
void ComputeCellWorldBounds(const WorldCellCoord& coord,
                            double cellSizeMeters,
                            PartitionMode mode,
                            Mathematics::WorldPosition& outMin,
                            Mathematics::WorldPosition& outMax,
                            double minY = 0.0,
                            double maxY = 0.0) noexcept;

/// Returns all grid cells whose bounding boxes intersect the axis-aligned radius around `eye`.
std::vector<WorldCellCoord> ComputeNeighborhoodCells(const Mathematics::WorldPosition& eye,
                                                     double radiusMeters,
                                                     double cellSizeMeters,
                                                     PartitionMode mode = PartitionMode::Grid2D);

/// Per-layer radii, hysteresis margins, and streaming budgets.
struct StreamingLayerBudget
{
    double EnterRadius = 150.0;
    double ExitRadius = 185.0;
    double HlodEnterRadius = 450.0;
    double HlodExitRadius = 520.0;
    size_t MaxResidentCells = 16u;
    size_t MaxConcurrentLoads = 2u;
};

/// Configuration for a WorldPartitionGrid descriptor.
struct WorldPartitionGridConfig
{
    double CellSizeMeters = 64.0;
    PartitionMode Mode = PartitionMode::Grid2D;
    double LookAheadSeconds = 0.75;
    double MaxPredictionMeters = 256.0;
    std::array<StreamingLayerBudget, kStreamingLayerCount> LayerBudgets = {
        StreamingLayerBudget{150.0, 185.0, 450.0, 520.0, 16u, 2u}, // Geometry
        StreamingLayerBudget{450.0, 520.0, 900.0, 1024.0, 32u, 4u}, // Hlod
        StreamingLayerBudget{96.0, 120.0, 0.0, 0.0, 24u, 4u},       // Props
    };

    bool Validate(std::string* outError = nullptr) const;
};

/// Metadata describing a single registered cell within a streaming layer.
struct WorldPartitionCellDescriptor
{
    WorldCellCoord Coord{};
    StreamingLayer Layer = StreamingLayer::Geometry;
    Mathematics::WorldPosition BoundsMin{};
    Mathematics::WorldPosition BoundsMax{};
    bool HasExplicitBounds = false;
    std::string DetailAssetPath;
    std::string HlodAssetPath;
    uint64_t ContentDigest = 0u;
};

/// Emitted whenever a cell changes streaming state.
struct WorldCellTransition
{
    WorldCellCoord Coord{};
    StreamingLayer Layer = StreamingLayer::Geometry;
    WorldCellState From = WorldCellState::Unloaded;
    WorldCellState To = WorldCellState::Unloaded;
    bool HlodVisible = false;
};

/// Per-layer residency and handoff telemetry snapshot.
struct WorldLayerStats
{
    size_t UnloadedCount = 0u;
    size_t HlodOnlyCount = 0u;
    size_t LoadingCount = 0u;
    size_t ResidentCount = 0u;
    size_t UnloadingCount = 0u;
    size_t PeakResident = 0u;
    uint64_t CompletedLoads = 0u;
    uint64_t FailedLoads = 0u;
    uint64_t Evictions = 0u;
};

/// Spatial partition descriptor and HLOD-to-cell streaming handoff state machine.
/// Pure CPU / deterministic: drives state transitions for explicit cell catalogs without
/// coupling to ECS or file I/O so WorldStreamer and offline tools share one policy.
class WorldPartitionGrid
{
  public:
    WorldPartitionGrid() = default;

    /// Configures grid dimensions, mode, prediction parameters, and per-layer budgets.
    /// Clears registered cells.
    bool Configure(const WorldPartitionGridConfig& config, std::string* outError = nullptr);

    const WorldPartitionGridConfig& GetConfig() const { return m_Config; }

    /// Registers or updates a cell descriptor. Returns false if bounds or layer are invalid.
    bool RegisterCell(const WorldPartitionCellDescriptor& descriptor, std::string* outError = nullptr);

    /// Removes a registered cell. Returns true if the cell existed.
    bool UnregisterCell(StreamingLayer layer, const WorldCellCoord& coord);

    void ClearCells();

    size_t GetCellCount() const { return m_Cells.size(); }

    /// Evaluates cell distances from `eye` (with optional velocity prediction) and appends
    /// every state transition in legal order to `outTransitions`.
    /// Zero velocity suppresses lookahead (safe after teleports).
    bool Evaluate(const Mathematics::WorldPosition& eye,
                  const Mathematics::Vector3F64& velocity,
                  std::vector<WorldCellTransition>& outTransitions,
                  std::string* outError = nullptr);

    /// Completes an in-flight cell load (Loading -> Resident on success, Loading -> HlodOnly on failure).
    bool NotifyLoadComplete(StreamingLayer layer, const WorldCellCoord& coord, bool succeeded,
                            std::vector<WorldCellTransition>* outTransitions = nullptr);

    /// Completes an in-flight cell unload (Unloading -> HlodOnly, and -> Unloaded if beyond HlodExitRadius).
    bool NotifyUnloadComplete(StreamingLayer layer, const WorldCellCoord& coord,
                              std::vector<WorldCellTransition>* outTransitions = nullptr);

    WorldCellState GetCellState(StreamingLayer layer, const WorldCellCoord& coord) const;
    bool IsHlodVisible(StreamingLayer layer, const WorldCellCoord& coord) const;
    WorldLayerStats GetLayerStats(StreamingLayer layer) const;
    const WorldPartitionCellDescriptor* FindCell(StreamingLayer layer, const WorldCellCoord& coord) const;

    /// Computes exact 64-bit distance from `eye` to a cell's bounds (2D XZ in Grid2D, 3D XYZ in Grid3D).
    double DistanceToCell(const Mathematics::WorldPosition& eye, const WorldPartitionCellDescriptor& cell) const;

    /// Deterministic JSON descriptor serialization (format = 1).
    std::string SerializeJson() const;
    static bool DeserializeJson(std::string_view jsonText, WorldPartitionGrid& outGrid, std::string& outError);

  private:
    struct CellKey
    {
        StreamingLayer Layer = StreamingLayer::Geometry;
        WorldCellCoord Coord{};

        auto operator<=>(const CellKey&) const = default;
    };

    struct CellEntry
    {
        WorldPartitionCellDescriptor Descriptor{};
        WorldCellState State = WorldCellState::Unloaded;
        double LastDistance = 0.0;
        double LastPredictedDistance = 0.0;
        bool LoadFailed = false;
    };

    void EmitTransition(CellEntry& entry, WorldCellState nextState,
                        std::vector<WorldCellTransition>* outTransitions);
    void ResolveEffectiveBounds(WorldPartitionCellDescriptor& descriptor) const;
    void RefreshStats();

    WorldPartitionGridConfig m_Config{};
    std::vector<CellEntry> m_Cells;
    std::array<WorldLayerStats, kStreamingLayerCount> m_Stats{};
    bool m_Configured = false;
};

} // namespace GameEngine::Scene
