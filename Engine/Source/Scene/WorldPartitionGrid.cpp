#include "Scene/WorldPartitionGrid.h"

#include "Types/Fnv1a.h"
#include "Types/StringUtils.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <numeric>

#include <nlohmann/json.hpp>

namespace GameEngine::Scene
{
namespace
{
using Mathematics::Vector3F64;
using Mathematics::WorldPosition;

constexpr int kDescriptorFormatVersion = 1;
constexpr double kMaxSafeCellCoord = 4.6116860184273879e18; // ~INT64_MAX / 2

int64_t FloorToCellAxis(double value, double cellSizeMeters) noexcept
{
    if (!std::isfinite(value) || !std::isfinite(cellSizeMeters) || !(cellSizeMeters > 0.0))
        return 0;
    const double floored = std::floor(value / cellSizeMeters);
    const double clamped = std::clamp(floored, -kMaxSafeCellCoord, kMaxSafeCellCoord);
    return static_cast<int64_t>(clamped);
}

bool IsValidLayerIndex(StreamingLayer layer) noexcept
{
    return static_cast<size_t>(layer) < kStreamingLayerCount;
}

double ComputeBoundsDistance(const WorldPosition& eye, const WorldPosition& minB, const WorldPosition& maxB,
                             PartitionMode mode) noexcept
{
    const double dx = eye.X - std::clamp(eye.X, minB.X, maxB.X);
    const double dz = eye.Z - std::clamp(eye.Z, minB.Z, maxB.Z);
    if (mode == PartitionMode::Grid2D)
        return std::hypot(dx, dz);
    const double dy = eye.Y - std::clamp(eye.Y, minB.Y, maxB.Y);
    return std::hypot(dx, dy, dz);
}

nlohmann::json SerializePoint(const WorldPosition& point)
{
    return nlohmann::json::array({point.X, point.Y, point.Z});
}

bool DeserializePoint(const nlohmann::json& node, WorldPosition& outPoint)
{
    if (!node.is_array() || node.size() != 3u)
        return false;
    outPoint = WorldPosition{node[0].get<double>(), node[1].get<double>(), node[2].get<double>()};
    return std::isfinite(outPoint.X) && std::isfinite(outPoint.Y) && std::isfinite(outPoint.Z);
}
} // namespace

bool IsFinitePoint(const WorldPosition& point, PartitionMode mode) noexcept
{
    if (!std::isfinite(point.X) || !std::isfinite(point.Z))
        return false;
    return mode == PartitionMode::Grid2D || std::isfinite(point.Y);
}

const char* PartitionModeName(PartitionMode mode) noexcept
{
    return mode == PartitionMode::Grid3D ? "grid3d" : "grid2d";
}

std::optional<PartitionMode> ParsePartitionMode(std::string_view text) noexcept
{
    const std::string lower = ToLowerAscii(text);
    if (lower == "grid2d")
        return PartitionMode::Grid2D;
    if (lower == "grid3d")
        return PartitionMode::Grid3D;
    return std::nullopt;
}

const char* StreamingLayerName(StreamingLayer layer) noexcept
{
    switch (layer)
    {
    case StreamingLayer::Geometry: return "geometry";
    case StreamingLayer::Hlod: return "hlod";
    case StreamingLayer::Props: return "props";
    default: return "unknown";
    }
}

std::optional<StreamingLayer> ParseStreamingLayer(std::string_view text) noexcept
{
    const std::string lower = ToLowerAscii(text);
    if (lower == "geometry")
        return StreamingLayer::Geometry;
    if (lower == "hlod")
        return StreamingLayer::Hlod;
    if (lower == "props")
        return StreamingLayer::Props;
    return std::nullopt;
}

const char* WorldCellStateName(WorldCellState state) noexcept
{
    switch (state)
    {
    case WorldCellState::Unloaded: return "unloaded";
    case WorldCellState::HlodOnly: return "hlod_only";
    case WorldCellState::Loading: return "loading";
    case WorldCellState::Resident: return "resident";
    case WorldCellState::Unloading: return "unloading";
    default: return "unknown";
    }
}

uint64_t HashWorldCellCoord(const WorldCellCoord& coord) noexcept
{
    uint64_t hash = Hashing::kFnv1a64OffsetBasis;
    hash = Hashing::Fnv1a64Value(hash, coord.X);
    hash = Hashing::Fnv1a64Value(hash, coord.Y);
    hash = Hashing::Fnv1a64Value(hash, coord.Z);
    return hash;
}

WorldCellCoord PositionToCell(const WorldPosition& position, double cellSizeMeters, PartitionMode mode) noexcept
{
    WorldCellCoord coord{};
    coord.X = FloorToCellAxis(position.X, cellSizeMeters);
    coord.Y = (mode == PartitionMode::Grid3D) ? FloorToCellAxis(position.Y, cellSizeMeters) : 0;
    coord.Z = FloorToCellAxis(position.Z, cellSizeMeters);
    return coord;
}

void ComputeCellWorldBounds(const WorldCellCoord& coord, double cellSizeMeters, PartitionMode mode,
                            WorldPosition& outMin, WorldPosition& outMax, double minY, double maxY) noexcept
{
    const double minX = static_cast<double>(coord.X) * cellSizeMeters;
    const double minZ = static_cast<double>(coord.Z) * cellSizeMeters;
    if (mode == PartitionMode::Grid3D)
    {
        const double y0 = static_cast<double>(coord.Y) * cellSizeMeters;
        outMin = WorldPosition{minX, y0, minZ};
        outMax = WorldPosition{minX + cellSizeMeters, y0 + cellSizeMeters, minZ + cellSizeMeters};
    }
    else
    {
        outMin = WorldPosition{minX, minY, minZ};
        outMax = WorldPosition{minX + cellSizeMeters, maxY, minZ + cellSizeMeters};
    }
}

std::vector<WorldCellCoord> ComputeNeighborhoodCells(const WorldPosition& eye, double radiusMeters,
                                                     double cellSizeMeters, PartitionMode mode)
{
    std::vector<WorldCellCoord> result;
    if (!IsFinitePoint(eye, mode) || !std::isfinite(radiusMeters) || radiusMeters < 0.0 ||
        !std::isfinite(cellSizeMeters) || !(cellSizeMeters > 0.0))
    {
        return result;
    }

    const WorldCellCoord minCoord = PositionToCell(
        {eye.X - radiusMeters, eye.Y - radiusMeters, eye.Z - radiusMeters}, cellSizeMeters, mode);
    const WorldCellCoord maxCoord = PositionToCell(
        {eye.X + radiusMeters, eye.Y + radiusMeters, eye.Z + radiusMeters}, cellSizeMeters, mode);

    for (int64_t y = minCoord.Y; y <= maxCoord.Y; ++y)
    {
        for (int64_t z = minCoord.Z; z <= maxCoord.Z; ++z)
        {
            for (int64_t x = minCoord.X; x <= maxCoord.X; ++x)
            {
                WorldCellCoord coord{x, y, z};
                WorldPosition minB{};
                WorldPosition maxB{};
                ComputeCellWorldBounds(coord, cellSizeMeters, mode, minB, maxB);
                if (ComputeBoundsDistance(eye, minB, maxB, mode) <= radiusMeters)
                    result.push_back(coord);
            }
        }
    }
    std::sort(result.begin(), result.end());
    return result;
}

bool WorldPartitionGridConfig::Validate(std::string* outError) const
{
    auto fail = [outError](const char* msg) {
        if (outError)
            *outError = msg;
        return false;
    };

    if (!std::isfinite(CellSizeMeters) || !(CellSizeMeters > 0.0))
        return fail("CellSizeMeters must be finite and positive");
    if (!std::isfinite(LookAheadSeconds) || LookAheadSeconds < 0.0)
        return fail("LookAheadSeconds must be finite and non-negative");
    if (!std::isfinite(MaxPredictionMeters) || MaxPredictionMeters < 0.0)
        return fail("MaxPredictionMeters must be finite and non-negative");

    for (size_t i = 0u; i < kStreamingLayerCount; ++i)
    {
        const auto& b = LayerBudgets[i];
        if (!std::isfinite(b.EnterRadius) || !std::isfinite(b.ExitRadius) ||
            b.EnterRadius < 0.0 || b.ExitRadius < b.EnterRadius)
        {
            return fail("Layer ExitRadius must be finite and >= EnterRadius >= 0");
        }
        if (!std::isfinite(b.HlodEnterRadius) || !std::isfinite(b.HlodExitRadius) ||
            b.HlodEnterRadius < 0.0 || b.HlodExitRadius < b.HlodEnterRadius)
        {
            return fail("Layer HlodExitRadius must be finite and >= HlodEnterRadius >= 0");
        }
    }
    return true;
}

bool WorldPartitionGrid::Configure(const WorldPartitionGridConfig& config, std::string* outError)
{
    if (!config.Validate(outError))
        return false;
    m_Config = config;
    m_Cells.clear();
    m_Stats = {};
    m_Configured = true;
    return true;
}

void WorldPartitionGrid::ResolveEffectiveBounds(WorldPartitionCellDescriptor& descriptor) const
{
    if (m_Config.Mode == PartitionMode::Grid2D)
        descriptor.Coord.Y = 0;
    if (!descriptor.HasExplicitBounds)
    {
        ComputeCellWorldBounds(descriptor.Coord, m_Config.CellSizeMeters, m_Config.Mode,
                               descriptor.BoundsMin, descriptor.BoundsMax);
    }
}

bool WorldPartitionGrid::RegisterCell(const WorldPartitionCellDescriptor& descriptor, std::string* outError)
{
    auto fail = [outError](const char* msg) {
        if (outError)
            *outError = msg;
        return false;
    };

    if (!m_Configured)
        return fail("WorldPartitionGrid must be configured before registering cells");
    if (!IsValidLayerIndex(descriptor.Layer))
        return fail("Invalid streaming layer");

    WorldPartitionCellDescriptor copy = descriptor;
    ResolveEffectiveBounds(copy);
    if (!std::isfinite(copy.BoundsMin.X) || !std::isfinite(copy.BoundsMin.Y) || !std::isfinite(copy.BoundsMin.Z) ||
        !std::isfinite(copy.BoundsMax.X) || !std::isfinite(copy.BoundsMax.Y) || !std::isfinite(copy.BoundsMax.Z) ||
        copy.BoundsMin.X > copy.BoundsMax.X || copy.BoundsMin.Y > copy.BoundsMax.Y ||
        copy.BoundsMin.Z > copy.BoundsMax.Z)
    {
        return fail("Cell bounds must be finite and non-inverted");
    }

    auto it = std::find_if(m_Cells.begin(), m_Cells.end(), [&copy](const CellEntry& entry) {
        return entry.Descriptor.Layer == copy.Layer && entry.Descriptor.Coord == copy.Coord;
    });
    if (it != m_Cells.end())
    {
        it->Descriptor = std::move(copy);
        return true;
    }

    CellEntry entry{};
    entry.Descriptor = std::move(copy);
    m_Cells.push_back(std::move(entry));
    RefreshStats();
    return true;
}

bool WorldPartitionGrid::UnregisterCell(StreamingLayer layer, const WorldCellCoord& coord)
{
    const WorldCellCoord normalized = (m_Config.Mode == PartitionMode::Grid2D)
                                          ? WorldCellCoord{coord.X, 0, coord.Z}
                                          : coord;
    auto it = std::find_if(m_Cells.begin(), m_Cells.end(), [layer, normalized](const CellEntry& entry) {
        return entry.Descriptor.Layer == layer && entry.Descriptor.Coord == normalized;
    });
    if (it == m_Cells.end())
        return false;
    m_Cells.erase(it);
    RefreshStats();
    return true;
}

void WorldPartitionGrid::ClearCells()
{
    m_Cells.clear();
    m_Stats = {};
}

void WorldPartitionGrid::EmitTransition(CellEntry& entry, WorldCellState nextState,
                                        std::vector<WorldCellTransition>* outTransitions)
{
    if (entry.State == nextState)
        return;
    const WorldCellState prev = entry.State;
    entry.State = nextState;
    if (outTransitions)
    {
        outTransitions->push_back(WorldCellTransition{
            entry.Descriptor.Coord,
            entry.Descriptor.Layer,
            prev,
            nextState,
            IsHlodProxyVisible(nextState),
        });
    }
}

void WorldPartitionGrid::RefreshStats()
{
    for (size_t i = 0u; i < kStreamingLayerCount; ++i)
    {
        const uint64_t completed = m_Stats[i].CompletedLoads;
        const uint64_t failed = m_Stats[i].FailedLoads;
        const uint64_t evictions = m_Stats[i].Evictions;
        const size_t peak = m_Stats[i].PeakResident;
        m_Stats[i] = WorldLayerStats{};
        m_Stats[i].CompletedLoads = completed;
        m_Stats[i].FailedLoads = failed;
        m_Stats[i].Evictions = evictions;
        m_Stats[i].PeakResident = peak;
    }

    for (const CellEntry& entry : m_Cells)
    {
        const size_t layerIdx = static_cast<size_t>(entry.Descriptor.Layer);
        auto& stats = m_Stats[layerIdx];
        switch (entry.State)
        {
        case WorldCellState::Unloaded: ++stats.UnloadedCount; break;
        case WorldCellState::HlodOnly: ++stats.HlodOnlyCount; break;
        case WorldCellState::Loading: ++stats.LoadingCount; break;
        case WorldCellState::Resident: ++stats.ResidentCount; break;
        case WorldCellState::Unloading: ++stats.UnloadingCount; break;
        }
    }
    for (auto& stats : m_Stats)
        stats.PeakResident = std::max(stats.PeakResident, stats.ResidentCount);
}

double WorldPartitionGrid::DistanceToCell(const WorldPosition& eye,
                                          const WorldPartitionCellDescriptor& cell) const
{
    return ComputeBoundsDistance(eye, cell.BoundsMin, cell.BoundsMax, m_Config.Mode);
}

bool WorldPartitionGrid::Evaluate(const WorldPosition& eye,
                                  const Vector3F64& velocity,
                                  std::vector<WorldCellTransition>& outTransitions,
                                  std::string* outError)
{
    auto fail = [outError](const char* msg) {
        if (outError)
            *outError = msg;
        return false;
    };

    if (!m_Configured)
        return fail("WorldPartitionGrid is not configured");
    if (!IsFinitePoint(eye, m_Config.Mode))
        return fail("Expected finite camera position");

    const double speed = velocity.Length();
    if (!std::isfinite(speed))
        return fail("Expected finite camera velocity");

    const double lookAhead = (speed > 0.0)
                                 ? std::min(m_Config.LookAheadSeconds, m_Config.MaxPredictionMeters / speed)
                                 : 0.0;
    const WorldPosition predicted = eye + velocity * lookAhead;
    if (!IsFinitePoint(predicted, m_Config.Mode))
        return fail("Predicted camera position exceeds world bounds");

    for (CellEntry& entry : m_Cells)
    {
        entry.LastDistance = DistanceToCell(eye, entry.Descriptor);
        entry.LastPredictedDistance = DistanceToCell(predicted, entry.Descriptor);
    }

    for (size_t layerIdx = 0u; layerIdx < kStreamingLayerCount; ++layerIdx)
    {
        const auto layer = static_cast<StreamingLayer>(layerIdx);
        const StreamingLayerBudget& budget = m_Config.LayerBudgets[layerIdx];
        const bool hlodEnabled = budget.HlodEnterRadius > 0.0 || budget.HlodExitRadius > 0.0;

        std::vector<size_t> layerIndices;
        for (size_t i = 0u; i < m_Cells.size(); ++i)
        {
            if (m_Cells[i].Descriptor.Layer == layer)
                layerIndices.push_back(i);
        }

        // Deterministic priority ordering: nearest distance first, tie-broken by cell coord.
        std::sort(layerIndices.begin(), layerIndices.end(), [this](size_t lhs, size_t rhs) {
            const CellEntry& a = m_Cells[lhs];
            const CellEntry& b = m_Cells[rhs];
            const double distA = std::min(a.LastDistance, a.LastPredictedDistance);
            const double distB = std::min(b.LastDistance, b.LastPredictedDistance);
            if (distA != distB)
                return distA < distB;
            return a.Descriptor.Coord < b.Descriptor.Coord;
        });

        // Step 1: evaluate exits, cancellations, and hysteresis holds.
        size_t occupiedSlots = 0u;
        size_t activeLoads = 0u;
        size_t wantedWithinEnter = 0u;
        for (size_t idx : layerIndices)
        {
            CellEntry& entry = m_Cells[idx];
            const double distNow = entry.LastDistance;
            const double distAhead = entry.LastPredictedDistance;
            const double effectiveDist = std::min(distNow, distAhead);
            const bool insideEnter = effectiveDist <= budget.EnterRadius;
            const bool outsideExit = distNow > budget.ExitRadius && distAhead > budget.EnterRadius;
            const bool outsideHlodExit = !hlodEnabled ||
                                         (distNow > budget.HlodExitRadius && outsideExit);

            if (insideEnter && !entry.LoadFailed)
                ++wantedWithinEnter;

            if (outsideExit)
                entry.LoadFailed = false;

            switch (entry.State)
            {
            case WorldCellState::Resident:
                if (outsideExit)
                {
                    EmitTransition(entry, WorldCellState::Unloading, &outTransitions);
                }
                else
                {
                    ++occupiedSlots;
                }
                break;

            case WorldCellState::Loading:
                if (outsideExit)
                {
                    EmitTransition(entry, WorldCellState::HlodOnly, &outTransitions);
                    if (outsideHlodExit)
                        EmitTransition(entry, WorldCellState::Unloaded, &outTransitions);
                }
                else
                {
                    ++occupiedSlots;
                    ++activeLoads;
                }
                break;

            case WorldCellState::Unloading:
                if (insideEnter && occupiedSlots < budget.MaxResidentCells)
                {
                    EmitTransition(entry, WorldCellState::Resident, &outTransitions);
                    ++occupiedSlots;
                }
                break;

            case WorldCellState::HlodOnly:
                if (outsideHlodExit)
                    EmitTransition(entry, WorldCellState::Unloaded, &outTransitions);
                break;

            case WorldCellState::Unloaded:
                break;
            }
        }

        // Step 2: if resident budget is full and closer cells demand loading, evict farthest
        // cells currently in the hysteresis ring (> EnterRadius) first, then farthest overall.
        if (occupiedSlots >= budget.MaxResidentCells && wantedWithinEnter > 0u)
        {
            const size_t wantedResident = std::min(wantedWithinEnter, budget.MaxResidentCells);
            size_t residentInsideEnter = 0u;
            for (size_t idx : layerIndices)
            {
                const CellEntry& entry = m_Cells[idx];
                if ((entry.State == WorldCellState::Resident || entry.State == WorldCellState::Loading) &&
                    std::min(entry.LastDistance, entry.LastPredictedDistance) <= budget.EnterRadius)
                {
                    ++residentInsideEnter;
                }
            }
            size_t neededSlots = wantedResident > residentInsideEnter ? (wantedResident - residentInsideEnter) : 0u;
            size_t evictCount = (occupiedSlots + neededSlots > budget.MaxResidentCells)
                                    ? (occupiedSlots + neededSlots - budget.MaxResidentCells)
                                    : 0u;
            for (auto it = layerIndices.rbegin();
                 it != layerIndices.rend() && evictCount > 0u;
                 ++it)
            {
                CellEntry& entry = m_Cells[*it];
                if (entry.State == WorldCellState::Resident &&
                    std::min(entry.LastDistance, entry.LastPredictedDistance) > budget.EnterRadius)
                {
                    EmitTransition(entry, WorldCellState::Unloading, &outTransitions);
                    --occupiedSlots;
                    --evictCount;
                    ++m_Stats[layerIdx].Evictions;
                }
            }
        }

        // Step 3: promote cells strictly along Unloaded -> HlodOnly -> Loading within layer budgets.
        for (size_t idx : layerIndices)
        {
            CellEntry& entry = m_Cells[idx];
            const double distNow = entry.LastDistance;
            const double distAhead = entry.LastPredictedDistance;
            const double effectiveDist = std::min(distNow, distAhead);
            const bool insideEnter = effectiveDist <= budget.EnterRadius;
            const bool insideHlodEnter = hlodEnabled && distNow <= budget.HlodEnterRadius;

            if (entry.State == WorldCellState::Unloaded && (insideHlodEnter || insideEnter))
                EmitTransition(entry, WorldCellState::HlodOnly, &outTransitions);

            if (entry.State == WorldCellState::HlodOnly && insideEnter && !entry.LoadFailed &&
                occupiedSlots < budget.MaxResidentCells && activeLoads < budget.MaxConcurrentLoads)
            {
                EmitTransition(entry, WorldCellState::Loading, &outTransitions);
                ++occupiedSlots;
                ++activeLoads;
            }
        }
    }

    RefreshStats();
    return true;
}

bool WorldPartitionGrid::NotifyLoadComplete(StreamingLayer layer, const WorldCellCoord& coord, bool succeeded,
                                            std::vector<WorldCellTransition>* outTransitions)
{
    const WorldCellCoord normalized = (m_Config.Mode == PartitionMode::Grid2D)
                                          ? WorldCellCoord{coord.X, 0, coord.Z}
                                          : coord;
    auto it = std::find_if(m_Cells.begin(), m_Cells.end(), [layer, normalized](const CellEntry& entry) {
        return entry.Descriptor.Layer == layer && entry.Descriptor.Coord == normalized;
    });
    if (it == m_Cells.end() || it->State != WorldCellState::Loading)
        return false;

    const size_t layerIdx = static_cast<size_t>(layer);
    if (succeeded)
    {
        it->LoadFailed = false;
        EmitTransition(*it, WorldCellState::Resident, outTransitions);
        ++m_Stats[layerIdx].CompletedLoads;
    }
    else
    {
        it->LoadFailed = true;
        EmitTransition(*it, WorldCellState::HlodOnly, outTransitions);
        ++m_Stats[layerIdx].FailedLoads;
        const auto& budget = m_Config.LayerBudgets[layerIdx];
        const bool hlodEnabled = budget.HlodEnterRadius > 0.0 || budget.HlodExitRadius > 0.0;
        if (!hlodEnabled || (it->LastDistance > budget.HlodExitRadius && it->LastDistance > budget.ExitRadius))
            EmitTransition(*it, WorldCellState::Unloaded, outTransitions);
    }

    RefreshStats();
    return true;
}

bool WorldPartitionGrid::NotifyUnloadComplete(StreamingLayer layer, const WorldCellCoord& coord,
                                              std::vector<WorldCellTransition>* outTransitions)
{
    const WorldCellCoord normalized = (m_Config.Mode == PartitionMode::Grid2D)
                                          ? WorldCellCoord{coord.X, 0, coord.Z}
                                          : coord;
    auto it = std::find_if(m_Cells.begin(), m_Cells.end(), [layer, normalized](const CellEntry& entry) {
        return entry.Descriptor.Layer == layer && entry.Descriptor.Coord == normalized;
    });
    if (it == m_Cells.end() || it->State != WorldCellState::Unloading)
        return false;

    EmitTransition(*it, WorldCellState::HlodOnly, outTransitions);
    const auto& budget = m_Config.LayerBudgets[static_cast<size_t>(layer)];
    const bool hlodEnabled = budget.HlodEnterRadius > 0.0 || budget.HlodExitRadius > 0.0;
    if (!hlodEnabled || (it->LastDistance > budget.HlodExitRadius && it->LastDistance > budget.ExitRadius))
        EmitTransition(*it, WorldCellState::Unloaded, outTransitions);

    RefreshStats();
    return true;
}

WorldCellState WorldPartitionGrid::GetCellState(StreamingLayer layer, const WorldCellCoord& coord) const
{
    const WorldCellCoord normalized = (m_Config.Mode == PartitionMode::Grid2D)
                                          ? WorldCellCoord{coord.X, 0, coord.Z}
                                          : coord;
    auto it = std::find_if(m_Cells.begin(), m_Cells.end(), [layer, normalized](const CellEntry& entry) {
        return entry.Descriptor.Layer == layer && entry.Descriptor.Coord == normalized;
    });
    return (it != m_Cells.end()) ? it->State : WorldCellState::Unloaded;
}

bool WorldPartitionGrid::IsHlodVisible(StreamingLayer layer, const WorldCellCoord& coord) const
{
    return IsHlodProxyVisible(GetCellState(layer, coord));
}

WorldLayerStats WorldPartitionGrid::GetLayerStats(StreamingLayer layer) const
{
    if (!IsValidLayerIndex(layer))
        return {};
    return m_Stats[static_cast<size_t>(layer)];
}

const WorldPartitionCellDescriptor* WorldPartitionGrid::FindCell(StreamingLayer layer,
                                                                 const WorldCellCoord& coord) const
{
    const WorldCellCoord normalized = (m_Config.Mode == PartitionMode::Grid2D)
                                          ? WorldCellCoord{coord.X, 0, coord.Z}
                                          : coord;
    auto it = std::find_if(m_Cells.begin(), m_Cells.end(), [layer, normalized](const CellEntry& entry) {
        return entry.Descriptor.Layer == layer && entry.Descriptor.Coord == normalized;
    });
    return (it != m_Cells.end()) ? &it->Descriptor : nullptr;
}

std::string WorldPartitionGrid::SerializeJson() const
{
    nlohmann::json root;
    root["format"] = kDescriptorFormatVersion;
    root["cellSizeMeters"] = m_Config.CellSizeMeters;
    root["mode"] = PartitionModeName(m_Config.Mode);
    root["lookAheadSeconds"] = m_Config.LookAheadSeconds;
    root["maxPredictionMeters"] = m_Config.MaxPredictionMeters;

    nlohmann::json budgets = nlohmann::json::object();
    for (size_t i = 0u; i < kStreamingLayerCount; ++i)
    {
        const auto layer = static_cast<StreamingLayer>(i);
        const auto& b = m_Config.LayerBudgets[i];
        budgets[StreamingLayerName(layer)] = {
            {"enterRadius", b.EnterRadius},
            {"exitRadius", b.ExitRadius},
            {"hlodEnterRadius", b.HlodEnterRadius},
            {"hlodExitRadius", b.HlodExitRadius},
            {"maxResidentCells", b.MaxResidentCells},
            {"maxConcurrentLoads", b.MaxConcurrentLoads},
        };
    }
    root["layers"] = std::move(budgets);

    std::vector<size_t> order(m_Cells.size());
    std::iota(order.begin(), order.end(), 0u);
    std::sort(order.begin(), order.end(), [this](size_t lhs, size_t rhs) {
        const auto& a = m_Cells[lhs].Descriptor;
        const auto& b = m_Cells[rhs].Descriptor;
        if (a.Layer != b.Layer)
            return a.Layer < b.Layer;
        return a.Coord < b.Coord;
    });

    nlohmann::json cells = nlohmann::json::array();
    for (size_t idx : order)
    {
        const auto& d = m_Cells[idx].Descriptor;
        cells.push_back({
            {"layer", StreamingLayerName(d.Layer)},
            {"coord", {d.Coord.X, d.Coord.Y, d.Coord.Z}},
            {"boundsMin", SerializePoint(d.BoundsMin)},
            {"boundsMax", SerializePoint(d.BoundsMax)},
            {"explicitBounds", d.HasExplicitBounds},
            {"detailAsset", d.DetailAssetPath},
            {"hlodAsset", d.HlodAssetPath},
            {"contentDigest", d.ContentDigest},
        });
    }
    root["cells"] = std::move(cells);
    return root.dump(2);
}

bool WorldPartitionGrid::DeserializeJson(std::string_view jsonText, WorldPartitionGrid& outGrid,
                                         std::string& outError)
{
    outError.clear();
    try
    {
        const nlohmann::json root = nlohmann::json::parse(jsonText.begin(), jsonText.end());
        if (!root.is_object() || root.at("format").get<int>() != kDescriptorFormatVersion)
        {
            outError = "Unsupported world partition descriptor format";
            return false;
        }
        const auto modeOpt = ParsePartitionMode(root.at("mode").get<std::string>());
        if (!modeOpt.has_value())
        {
            outError = "Invalid partition mode";
            return false;
        }

        WorldPartitionGridConfig config{};
        config.CellSizeMeters = root.at("cellSizeMeters").get<double>();
        config.Mode = *modeOpt;
        config.LookAheadSeconds = root.at("lookAheadSeconds").get<double>();
        config.MaxPredictionMeters = root.at("maxPredictionMeters").get<double>();

        const auto& layers = root.at("layers");
        if (!layers.is_object())
        {
            outError = "layers must be an object";
            return false;
        }
        for (size_t i = 0u; i < kStreamingLayerCount; ++i)
        {
            const auto layer = static_cast<StreamingLayer>(i);
            const char* name = StreamingLayerName(layer);
            if (!layers.contains(name))
                continue;
            const auto& entry = layers.at(name);
            auto& b = config.LayerBudgets[i];
            b.EnterRadius = entry.at("enterRadius").get<double>();
            b.ExitRadius = entry.at("exitRadius").get<double>();
            b.HlodEnterRadius = entry.at("hlodEnterRadius").get<double>();
            b.HlodExitRadius = entry.at("hlodExitRadius").get<double>();
            b.MaxResidentCells = entry.at("maxResidentCells").get<size_t>();
            b.MaxConcurrentLoads = entry.at("maxConcurrentLoads").get<size_t>();
        }

        WorldPartitionGrid parsed;
        if (!parsed.Configure(config, &outError))
            return false;

        if (root.contains("cells"))
        {
            const auto& cells = root.at("cells");
            if (!cells.is_array())
            {
                outError = "cells must be an array";
                return false;
            }
            for (const auto& node : cells)
            {
                const auto layerOpt = ParseStreamingLayer(node.at("layer").get<std::string>());
                if (!layerOpt.has_value())
                {
                    outError = "Invalid cell streaming layer";
                    return false;
                }
                const auto& coordNode = node.at("coord");
                if (!coordNode.is_array() || coordNode.size() != 3u)
                {
                    outError = "Invalid cell coordinate";
                    return false;
                }
                WorldPartitionCellDescriptor desc{};
                desc.Layer = *layerOpt;
                desc.Coord = WorldCellCoord{
                    coordNode[0].get<int64_t>(),
                    coordNode[1].get<int64_t>(),
                    coordNode[2].get<int64_t>(),
                };
                desc.HasExplicitBounds = node.value("explicitBounds", false);
                if (!DeserializePoint(node.at("boundsMin"), desc.BoundsMin) ||
                    !DeserializePoint(node.at("boundsMax"), desc.BoundsMax))
                {
                    outError = "Invalid cell bounds";
                    return false;
                }
                desc.DetailAssetPath = node.value("detailAsset", std::string{});
                desc.HlodAssetPath = node.value("hlodAsset", std::string{});
                desc.ContentDigest = node.value("contentDigest", uint64_t{0u});
                if (!parsed.RegisterCell(desc, &outError))
                    return false;
            }
        }

        outGrid = std::move(parsed);
        return true;
    }
    catch (const nlohmann::json::exception& ex)
    {
        outError = ex.what();
        return false;
    }
}

} // namespace GameEngine::Scene
