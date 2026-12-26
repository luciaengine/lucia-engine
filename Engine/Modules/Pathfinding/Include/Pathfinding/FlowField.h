#pragma once

#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"
#include "Types/Types.h"

#include <limits>
#include <span>
#include <vector>

namespace GameEngine::Pathfinding
{

/// Grid configuration for a 2D XZ flow field.
struct FlowFieldConfig
{
    uint32 Width = 0;
    uint32 Height = 0;
    float32 CellSize = 1.0f;
    Mathematics::Vector3 Origin{0.0f, 0.0f, 0.0f};
};

/// Integer grid coordinate (X, Z) used for target specification.
struct FlowFieldCell
{
    uint32 X = 0;
    uint32 Z = 0;
};

/// Multi-target Dijkstra integration field and normalized steering direction field over a 2D cost grid.
class FlowField
{
public:
    static constexpr uint8 kBlockedCost = 255;
    static constexpr float32 kUnreachableCost = std::numeric_limits<float32>::infinity();

    FlowField() = default;
    explicit FlowField(const FlowFieldConfig& config);

    void Resize(const FlowFieldConfig& config);

    uint32 GetWidth() const { return m_Config.Width; }
    uint32 GetHeight() const { return m_Config.Height; }
    float32 GetCellSize() const { return m_Config.CellSize; }
    const Mathematics::Vector3& GetOrigin() const { return m_Config.Origin; }

    bool IsInBounds(int32 x, int32 z) const;
    uint32 CellIndex(uint32 x, uint32 z) const { return z * m_Config.Width + x; }

    void ClearCosts(uint8 cost = 1);
    void SetCost(uint32 x, uint32 z, uint8 cost);
    void SetBlocked(uint32 x, uint32 z, bool blocked);
    uint8 GetCost(uint32 x, uint32 z) const;
    bool IsBlocked(uint32 x, uint32 z) const;
    void SetCostGrid(std::span<const uint8> costs);

    /// Computes integration distances from all valid non-blocked target cells and builds the direction field.
    void Build(std::span<const FlowFieldCell> targets);
    void BuildSingleTarget(uint32 targetX, uint32 targetZ);

    float32 GetIntegrationCost(uint32 x, uint32 z) const;
    bool IsReachable(uint32 x, uint32 z) const;
    /// Returns the normalized XZ steering direction stored at `(x, z)` packed as `(dirX, dirZ)`.
    Mathematics::Vector2 GetDirection(uint32 x, uint32 z) const;
    Mathematics::Vector3 GetDirection3D(uint32 x, uint32 z) const;

    bool WorldToCell(const Mathematics::Vector3& worldPosition, uint32& outX, uint32& outZ) const;
    Mathematics::Vector3 CellToWorldCenter(uint32 x, uint32 z) const;

    /// Bilinearly samples the steering direction field at `worldPosition`, ignoring blocked/unreachable corners.
    /// Returns `(dirX, dirZ)` normalized, or `(0, 0)` when unreachable or directly on a target cell.
    Mathematics::Vector2 SampleDirection(const Mathematics::Vector3& worldPosition) const;
    Mathematics::Vector3 SampleDirection3D(const Mathematics::Vector3& worldPosition) const;

private:
    FlowFieldConfig m_Config;
    std::vector<uint8> m_Costs;
    std::vector<float32> m_Integration;
    std::vector<Mathematics::Vector2> m_Directions;
};

} // namespace GameEngine::Pathfinding
