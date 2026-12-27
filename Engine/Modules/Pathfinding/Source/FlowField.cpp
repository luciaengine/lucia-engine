#include "Pathfinding/FlowField.h"
#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <queue>

namespace GameEngine::Pathfinding
{
namespace
{

constexpr float32 kSqrt2 = 1.41421356237f;
constexpr float32 kEpsilon = 1.0e-5f;

struct NeighborOffset
{
    int32 Dx;
    int32 Dz;
    float32 Distance;
    bool IsDiagonal;
};

constexpr std::array<NeighborOffset, 8> kNeighbors = {{
    {1, 0, 1.0f, false},
    {-1, 0, 1.0f, false},
    {0, 1, 1.0f, false},
    {0, -1, 1.0f, false},
    {1, 1, kSqrt2, true},
    {-1, 1, kSqrt2, true},
    {1, -1, kSqrt2, true},
    {-1, -1, kSqrt2, true},
}};

struct QueueEntry
{
    float32 Cost;
    uint32 Index;

    bool operator>(const QueueEntry& other) const
    {
        return Cost > other.Cost;
    }
};

} // namespace

FlowField::FlowField(const FlowFieldConfig& config)
{
    Resize(config);
}

void FlowField::Resize(const FlowFieldConfig& config)
{
    m_Config = config;
    if (m_Config.CellSize <= kEpsilon)
    {
        m_Config.CellSize = 1.0f;
    }

    const size_t count = static_cast<size_t>(m_Config.Width) * static_cast<size_t>(m_Config.Height);
    m_Costs.assign(count, 1);
    m_Integration.assign(count, kUnreachableCost);
    m_Directions.assign(count, Mathematics::Vector2{0.0f, 0.0f});
}

bool FlowField::IsInBounds(int32 x, int32 z) const
{
    return x >= 0 && z >= 0 &&
           static_cast<uint32>(x) < m_Config.Width &&
           static_cast<uint32>(z) < m_Config.Height;
}

void FlowField::ClearCosts(uint8 cost)
{
    std::fill(m_Costs.begin(), m_Costs.end(), cost);
}

void FlowField::SetCost(uint32 x, uint32 z, uint8 cost)
{
    if (!IsInBounds(static_cast<int32>(x), static_cast<int32>(z)))
    {
        return;
    }
    m_Costs[CellIndex(x, z)] = cost;
}

void FlowField::SetBlocked(uint32 x, uint32 z, bool blocked)
{
    SetCost(x, z, blocked ? kBlockedCost : 1);
}

uint8 FlowField::GetCost(uint32 x, uint32 z) const
{
    if (!IsInBounds(static_cast<int32>(x), static_cast<int32>(z)))
    {
        return kBlockedCost;
    }
    return m_Costs[CellIndex(x, z)];
}

bool FlowField::IsBlocked(uint32 x, uint32 z) const
{
    return GetCost(x, z) == kBlockedCost;
}

void FlowField::SetCostGrid(std::span<const uint8> costs)
{
    const size_t copyCount = std::min(costs.size(), m_Costs.size());
    std::copy_n(costs.data(), copyCount, m_Costs.data());
}

void FlowField::BuildSingleTarget(uint32 targetX, uint32 targetZ)
{
    const FlowFieldCell cell{targetX, targetZ};
    Build(std::span<const FlowFieldCell>(&cell, 1));
}

void FlowField::Build(std::span<const FlowFieldCell> targets)
{
    const size_t cellCount = m_Costs.size();
    m_Integration.assign(cellCount, kUnreachableCost);
    m_Directions.assign(cellCount, Mathematics::Vector2{0.0f, 0.0f});

    if (cellCount == 0 || targets.empty())
    {
        return;
    }

    // 1. Multi-source Dijkstra integration field.
    std::priority_queue<QueueEntry, std::vector<QueueEntry>, std::greater<QueueEntry>> frontier;
    for (const FlowFieldCell& target : targets)
    {
        if (!IsInBounds(static_cast<int32>(target.X), static_cast<int32>(target.Z)))
        {
            continue;
        }
        const uint32 index = CellIndex(target.X, target.Z);
        if (m_Costs[index] == kBlockedCost)
        {
            continue;
        }
        if (m_Integration[index] > 0.0f)
        {
            m_Integration[index] = 0.0f;
            frontier.push(QueueEntry{0.0f, index});
        }
    }

    while (!frontier.empty())
    {
        const QueueEntry current = frontier.top();
        frontier.pop();

        if (current.Cost > m_Integration[current.Index])
        {
            continue;
        }

        const int32 cx = static_cast<int32>(current.Index % m_Config.Width);
        const int32 cz = static_cast<int32>(current.Index / m_Config.Width);

        for (const NeighborOffset& offset : kNeighbors)
        {
            const int32 nx = cx + offset.Dx;
            const int32 nz = cz + offset.Dz;
            if (!IsInBounds(nx, nz))
            {
                continue;
            }

            const uint32 neighborIndex = CellIndex(static_cast<uint32>(nx), static_cast<uint32>(nz));
            const uint8 neighborCost = m_Costs[neighborIndex];
            if (neighborCost == kBlockedCost)
            {
                continue;
            }

            // Prevent diagonal corner cutting across blocked cardinal neighbors.
            if (offset.IsDiagonal)
            {
                if (IsBlocked(static_cast<uint32>(cx + offset.Dx), static_cast<uint32>(cz)) ||
                    IsBlocked(static_cast<uint32>(cx), static_cast<uint32>(cz + offset.Dz)))
                {
                    continue;
                }
            }

            const float32 stepCost = static_cast<float32>(std::max<uint8>(neighborCost, 1)) * offset.Distance;
            const float32 newCost = current.Cost + stepCost;
            if (newCost < m_Integration[neighborIndex])
            {
                m_Integration[neighborIndex] = newCost;
                frontier.push(QueueEntry{newCost, neighborIndex});
            }
        }
    }

    // 2. Normalized steepest-descent steering direction field.
    for (uint32 z = 0; z < m_Config.Height; ++z)
    {
        for (uint32 x = 0; x < m_Config.Width; ++x)
        {
            const uint32 index = CellIndex(x, z);
            const float32 selfCost = m_Integration[index];
            if (m_Costs[index] == kBlockedCost || !std::isfinite(selfCost) || selfCost <= 0.0f)
            {
                continue;
            }

            float32 bestCost = selfCost;
            int32 bestDx = 0;
            int32 bestDz = 0;
            bool bestIsDiagonal = true;

            for (const NeighborOffset& offset : kNeighbors)
            {
                const int32 nx = static_cast<int32>(x) + offset.Dx;
                const int32 nz = static_cast<int32>(z) + offset.Dz;
                if (!IsInBounds(nx, nz))
                {
                    continue;
                }

                const uint32 neighborIndex = CellIndex(static_cast<uint32>(nx), static_cast<uint32>(nz));
                if (m_Costs[neighborIndex] == kBlockedCost)
                {
                    continue;
                }

                if (offset.IsDiagonal)
                {
                    if (IsBlocked(static_cast<uint32>(static_cast<int32>(x) + offset.Dx), z) ||
                        IsBlocked(x, static_cast<uint32>(static_cast<int32>(z) + offset.Dz)))
                    {
                        continue;
                    }
                }

                const float32 candidateCost = m_Integration[neighborIndex];
                if (!std::isfinite(candidateCost))
                {
                    continue;
                }

                const bool strictlyBetter = candidateCost + kEpsilon < bestCost;
                const bool tiePreferCardinal =
                    std::abs(candidateCost - bestCost) <= kEpsilon &&
                    (bestDx != 0 || bestDz != 0) &&
                    bestIsDiagonal && !offset.IsDiagonal;

                if (strictlyBetter || tiePreferCardinal)
                {
                    bestCost = candidateCost;
                    bestDx = offset.Dx;
                    bestDz = offset.Dz;
                    bestIsDiagonal = offset.IsDiagonal;
                }
            }

            if (bestDx != 0 || bestDz != 0)
            {
                const float32 invLen = 1.0f / std::sqrt(static_cast<float32>(bestDx * bestDx + bestDz * bestDz));
                m_Directions[index] = Mathematics::Vector2{static_cast<float32>(bestDx) * invLen,
                                                           static_cast<float32>(bestDz) * invLen};
            }
        }
    }
}

float32 FlowField::GetIntegrationCost(uint32 x, uint32 z) const
{
    if (!IsInBounds(static_cast<int32>(x), static_cast<int32>(z)))
    {
        return kUnreachableCost;
    }
    return m_Integration[CellIndex(x, z)];
}

bool FlowField::IsReachable(uint32 x, uint32 z) const
{
    return std::isfinite(GetIntegrationCost(x, z));
}

Mathematics::Vector2 FlowField::GetDirection(uint32 x, uint32 z) const
{
    if (!IsInBounds(static_cast<int32>(x), static_cast<int32>(z)))
    {
        return {};
    }
    return m_Directions[CellIndex(x, z)];
}

Mathematics::Vector3 FlowField::GetDirection3D(uint32 x, uint32 z) const
{
    const Mathematics::Vector2 dir = GetDirection(x, z);
    return Mathematics::Vector3{dir.x, 0.0f, dir.y};
}

bool FlowField::WorldToCell(const Mathematics::Vector3& worldPosition, uint32& outX, uint32& outZ) const
{
    if (m_Config.Width == 0 || m_Config.Height == 0)
    {
        return false;
    }
    const float32 localX = (worldPosition.x - m_Config.Origin.x) / m_Config.CellSize;
    const float32 localZ = (worldPosition.z - m_Config.Origin.z) / m_Config.CellSize;
    const int32 cx = static_cast<int32>(std::floor(localX));
    const int32 cz = static_cast<int32>(std::floor(localZ));
    if (!IsInBounds(cx, cz))
    {
        return false;
    }
    outX = static_cast<uint32>(cx);
    outZ = static_cast<uint32>(cz);
    return true;
}

Mathematics::Vector3 FlowField::CellToWorldCenter(uint32 x, uint32 z) const
{
    return Mathematics::Vector3{
        m_Config.Origin.x + (static_cast<float32>(x) + 0.5f) * m_Config.CellSize,
        m_Config.Origin.y,
        m_Config.Origin.z + (static_cast<float32>(z) + 0.5f) * m_Config.CellSize,
    };
}

Mathematics::Vector2 FlowField::SampleDirection(const Mathematics::Vector3& worldPosition) const
{
    if (m_Config.Width == 0 || m_Config.Height == 0)
    {
        return {};
    }

    uint32 selfX = 0;
    uint32 selfZ = 0;
    if (!WorldToCell(worldPosition, selfX, selfZ))
    {
        return {};
    }

    const uint32 selfIndex = CellIndex(selfX, selfZ);
    if (m_Costs[selfIndex] == kBlockedCost || !std::isfinite(m_Integration[selfIndex]) || m_Integration[selfIndex] <= 0.0f)
    {
        return {};
    }

    // Continuous coordinate centered on cell centers (cell (0,0) center is at 0.0, 0.0).
    const float32 gx = (worldPosition.x - m_Config.Origin.x) / m_Config.CellSize - 0.5f;
    const float32 gz = (worldPosition.z - m_Config.Origin.z) / m_Config.CellSize - 0.5f;

    const int32 x0 = static_cast<int32>(std::floor(gx));
    const int32 z0 = static_cast<int32>(std::floor(gz));
    const float32 tx = Math::Clamp01(gx - static_cast<float32>(x0));
    const float32 tz = Math::Clamp01(gz - static_cast<float32>(z0));

    const std::array<int32, 4> xs = {x0, x0 + 1, x0, x0 + 1};
    const std::array<int32, 4> zs = {z0, z0, z0 + 1, z0 + 1};
    const std::array<float32, 4> weights = {
        (1.0f - tx) * (1.0f - tz),
        tx * (1.0f - tz),
        (1.0f - tx) * tz,
        tx * tz,
    };

    float32 sumX = 0.0f;
    float32 sumZ = 0.0f;
    float32 totalWeight = 0.0f;

    for (size_t i = 0; i < 4; ++i)
    {
        if (weights[i] <= 0.0f || !IsInBounds(xs[i], zs[i]))
        {
            continue;
        }
        const uint32 index = CellIndex(static_cast<uint32>(xs[i]), static_cast<uint32>(zs[i]));
        if (m_Costs[index] == kBlockedCost || !std::isfinite(m_Integration[index]))
        {
            continue;
        }
        const Mathematics::Vector2 dir = m_Directions[index];
        if (dir.x == 0.0f && dir.y == 0.0f)
        {
            continue;
        }
        sumX += dir.x * weights[i];
        sumZ += dir.y * weights[i];
        totalWeight += weights[i];
    }

    if (totalWeight <= kEpsilon)
    {
        return m_Directions[selfIndex];
    }

    const float32 len = std::sqrt(sumX * sumX + sumZ * sumZ);
    if (len <= kEpsilon)
    {
        return m_Directions[selfIndex];
    }
    return Mathematics::Vector2{sumX / len, sumZ / len};
}

Mathematics::Vector3 FlowField::SampleDirection3D(const Mathematics::Vector3& worldPosition) const
{
    const Mathematics::Vector2 dir = SampleDirection(worldPosition);
    return Mathematics::Vector3{dir.x, 0.0f, dir.y};
}

} // namespace GameEngine::Pathfinding
