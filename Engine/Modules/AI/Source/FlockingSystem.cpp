#include "AI/FlockingSystem.h"

#include "Types/FlatMap.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace GameEngine::AI
{
namespace
{

uint64 PackCellCoord(int32 cx, int32 cy, int32 cz)
{
    const uint64 ux = static_cast<uint64>(static_cast<uint32>(cx)) & 0x1FFFFFULL;
    const uint64 uy = static_cast<uint64>(static_cast<uint32>(cy)) & 0x1FFFFFULL;
    const uint64 uz = static_cast<uint64>(static_cast<uint32>(cz)) & 0x3FFFFFULL;
    return (ux << 43u) | (uy << 22u) | uz;
}

uint64 HashPositionToCell(const Mathematics::Vector3& pos, float32 invCellSize)
{
    const int32 cx = static_cast<int32>(std::floor(pos.x * invCellSize));
    const int32 cy = static_cast<int32>(std::floor(pos.y * invCellSize));
    const int32 cz = static_cast<int32>(std::floor(pos.z * invCellSize));
    return PackCellCoord(cx, cy, cz);
}

Mathematics::Vector3 ClampMagnitude(const Mathematics::Vector3& v, float32 maxLen)
{
    const float32 lenSq = v.LengthSquared();
    if (lenSq <= maxLen * maxLen || lenSq <= 1.0e-12f)
    {
        return v;
    }
    return v * (maxLen / std::sqrt(lenSq));
}

Mathematics::Vector3 ComputeSteerToward(const Mathematics::Vector3& desiredVel,
                                        const Mathematics::Vector3& currentVel,
                                        float32 maxForce)
{
    return ClampMagnitude(desiredVel - currentVel, maxForce);
}

} // namespace

PerchIndex::PerchIndex(float32 cellSizeMeters)
    : m_CellSize(std::max(cellSizeMeters, 0.25f))
{
}

void PerchIndex::Clear()
{
    m_Perches.clear();
}

uint32 PerchIndex::AddPerch(const Mathematics::Vector3& position,
                            const Mathematics::Vector3& normal,
                            float32 radius)
{
    PerchPoint pt;
    pt.Position = position;
    pt.Normal = normal.NormalizeOr({0.0f, 1.0f, 0.0f});
    pt.Radius = std::max(radius, 0.05f);
    pt.OccupantId = 0;
    const uint32 idx = static_cast<uint32>(m_Perches.size());
    m_Perches.push_back(pt);
    return idx;
}

uint32 PerchIndex::FindNearestFreePerch(const Mathematics::Vector3& queryPosition,
                                        float32 maxSearchRadius,
                                        float32* outDistanceSq) const
{
    const float32 maxDistSq = maxSearchRadius * maxSearchRadius;
    float32 bestDistSq = maxDistSq;
    uint32 bestIdx = kInvalidPerchIndex;

    for (uint32 i = 0; i < static_cast<uint32>(m_Perches.size()); ++i)
    {
        const PerchPoint& p = m_Perches[i];
        if (p.OccupantId != 0)
        {
            continue;
        }
        const float32 dSq = (p.Position - queryPosition).LengthSquared();
        if (dSq <= bestDistSq)
        {
            bestDistSq = dSq;
            bestIdx = i;
        }
    }

    if (outDistanceSq != nullptr)
    {
        *outDistanceSq = bestDistSq;
    }
    return bestIdx;
}

bool PerchIndex::ClaimPerch(uint32 perchIndex, uint64 agentId)
{
    if (agentId == 0 || perchIndex >= m_Perches.size())
    {
        return false;
    }
    PerchPoint& p = m_Perches[perchIndex];
    if (p.OccupantId != 0 && p.OccupantId != agentId)
    {
        return false;
    }
    p.OccupantId = agentId;
    return true;
}

void PerchIndex::ReleasePerch(uint32 perchIndex, uint64 agentId)
{
    if (perchIndex >= m_Perches.size())
    {
        return;
    }
    PerchPoint& p = m_Perches[perchIndex];
    if (p.OccupantId == agentId || agentId == 0)
    {
        p.OccupantId = 0;
    }
}

void PerchIndex::ReleaseAgent(uint64 agentId)
{
    if (agentId == 0)
    {
        return;
    }
    for (PerchPoint& p : m_Perches)
    {
        if (p.OccupantId == agentId)
        {
            p.OccupantId = 0;
        }
    }
}

size_t PerchIndex::FreePerchCount() const
{
    size_t count = 0;
    for (const PerchPoint& p : m_Perches)
    {
        if (p.OccupantId == 0)
        {
            ++count;
        }
    }
    return count;
}

FlockSimulation::FlockSimulation(const FlockSettings& settings)
    : m_Settings(settings)
{
}

void FlockSimulation::ClearAgents()
{
    m_Agents.clear();
    m_NextAgentId = 1;
}

uint64 FlockSimulation::AddAgent(const Mathematics::Vector3& position,
                                 const Mathematics::Vector3& velocity,
                                 bool allowPerching)
{
    BoidAgent agent;
    agent.Id = m_NextAgentId++;
    agent.Position = position;
    const float32 speed = velocity.Length();
    if (speed > 1.0e-5f)
    {
        agent.Velocity = velocity;
    }
    else
    {
        agent.Velocity = Mathematics::Vector3(0.0f, 0.0f, m_Settings.MinSpeed);
    }
    agent.AllowPerching = allowPerching;
    m_Agents.push_back(agent);
    return agent.Id;
}

void FlockSimulation::Step(float32 dt, const Mathematics::Vector3& windVelocity)
{
    if (dt <= 0.0f || m_Agents.empty())
    {
        return;
    }

    const float32 clampedDt = std::min(dt, 0.1f);
    m_ElapsedTime += clampedDt;

    const float32 cellSize = std::max(m_Settings.NeighborRadius, 0.5f);
    const float32 invCellSize = 1.0f / cellSize;
    const float32 sepRadSq = m_Settings.SeparationRadius * m_Settings.SeparationRadius;
    const float32 neighRadSq = m_Settings.NeighborRadius * m_Settings.NeighborRadius;

    // Spatial hash grid mapping packed cell coordinate -> agent indices.
    FlatMap<uint64, std::vector<uint32>> spatialCells;
    spatialCells.Reserve(m_Agents.size());
    for (uint32 i = 0; i < static_cast<uint32>(m_Agents.size()); ++i)
    {
        const uint64 key = HashPositionToCell(m_Agents[i].Position, invCellSize);
        spatialCells.GetOrInsert(key).push_back(i);
    }

    const auto& perches = m_Perches.GetPerches();
    std::vector<Mathematics::Vector3> accelerations(m_Agents.size(), Mathematics::Vector3{0.0f, 0.0f, 0.0f});

    for (uint32 i = 0; i < static_cast<uint32>(m_Agents.size()); ++i)
    {
        BoidAgent& self = m_Agents[i];
        self.CooldownTimer = std::max(0.0f, self.CooldownTimer - clampedDt);

        if (self.State == BoidState::Perched)
        {
            self.StateTimer -= clampedDt;
            self.Velocity = Mathematics::Vector3{0.0f, 0.0f, 0.0f};
            if (self.ClaimedPerch < perches.size())
            {
                self.Position = perches[self.ClaimedPerch].Position;
            }
            if (self.StateTimer <= 0.0f)
            {
                const Mathematics::Vector3 launchNormal =
                    (self.ClaimedPerch < perches.size()) ? perches[self.ClaimedPerch].Normal
                                                         : Mathematics::Vector3{0.0f, 1.0f, 0.0f};
                m_Perches.ReleasePerch(self.ClaimedPerch, self.Id);
                self.ClaimedPerch = kInvalidPerchIndex;
                self.State = BoidState::Flying;
                self.CooldownTimer = m_Settings.PerchCooldownSeconds;
                self.Velocity = (launchNormal + Mathematics::Vector3{0.3f, 0.7f, 0.3f}).NormalizeOr({0.0f, 1.0f, 0.0f}) *
                                std::max(m_Settings.MinSpeed, 1.0f);
            }
            continue;
        }

        // Check perch seek / arrival transitions
        if (self.AllowPerching && self.State == BoidState::Flying && self.CooldownTimer <= 0.0f &&
            m_Settings.PerchSeekRadius > 0.0f)
        {
            const uint32 freePerch = m_Perches.FindNearestFreePerch(self.Position, m_Settings.PerchSeekRadius);
            if (freePerch != kInvalidPerchIndex && m_Perches.ClaimPerch(freePerch, self.Id))
            {
                self.ClaimedPerch = freePerch;
                self.State = BoidState::ApproachingPerch;
            }
        }

        if (self.State == BoidState::ApproachingPerch)
        {
            if (self.ClaimedPerch >= perches.size() || perches[self.ClaimedPerch].OccupantId != self.Id)
            {
                self.ClaimedPerch = kInvalidPerchIndex;
                self.State = BoidState::Flying;
            }
            else
            {
                const Mathematics::Vector3 toPerch = perches[self.ClaimedPerch].Position - self.Position;
                const float32 dist = toPerch.Length();
                if (dist <= m_Settings.PerchArriveDistance)
                {
                    self.State = BoidState::Perched;
                    self.StateTimer = m_Settings.PerchDurationSeconds;
                    self.Position = perches[self.ClaimedPerch].Position;
                    self.Velocity = Mathematics::Vector3{0.0f, 0.0f, 0.0f};
                    continue;
                }
                const Mathematics::Vector3 desired = toPerch * (m_Settings.MaxSpeed / std::max(dist, 1.0e-5f));
                accelerations[i] = ComputeSteerToward(desired, self.Velocity, m_Settings.MaxForce * 1.4f);
                continue;
            }
        }

        // Flying Reynolds forces over 27 neighborhood cells
        const int32 cx = static_cast<int32>(std::floor(self.Position.x * invCellSize));
        const int32 cy = static_cast<int32>(std::floor(self.Position.y * invCellSize));
        const int32 cz = static_cast<int32>(std::floor(self.Position.z * invCellSize));

        Mathematics::Vector3 sepSum{0.0f, 0.0f, 0.0f};
        Mathematics::Vector3 alignSum{0.0f, 0.0f, 0.0f};
        Mathematics::Vector3 cohSum{0.0f, 0.0f, 0.0f};
        uint32 sepCount = 0;
        uint32 neighCount = 0;

        for (int32 dx = -1; dx <= 1; ++dx)
        {
            for (int32 dy = -1; dy <= 1; ++dy)
            {
                for (int32 dz = -1; dz <= 1; ++dz)
                {
                    const auto* bucket = spatialCells.Find(PackCellCoord(cx + dx, cy + dy, cz + dz));
                    if (bucket == nullptr)
                    {
                        continue;
                    }
                    for (uint32 otherIdx : *bucket)
                    {
                        if (otherIdx == i || m_Agents[otherIdx].State == BoidState::Perched)
                        {
                            continue;
                        }
                        const Mathematics::Vector3 diff = self.Position - m_Agents[otherIdx].Position;
                        const float32 dSq = diff.LengthSquared();
                        if (dSq > neighRadSq || dSq <= 1.0e-8f)
                        {
                            continue;
                        }
                        ++neighCount;
                        alignSum = alignSum + m_Agents[otherIdx].Velocity;
                        cohSum = cohSum + m_Agents[otherIdx].Position;
                        if (dSq < sepRadSq)
                        {
                            sepSum = sepSum + diff * (1.0f / dSq);
                            ++sepCount;
                        }
                    }
                }
            }
        }

        Mathematics::Vector3 accel{0.0f, 0.0f, 0.0f};
        if (sepCount > 0)
        {
            const Mathematics::Vector3 desiredSep =
                (sepSum * (1.0f / static_cast<float32>(sepCount))).NormalizeOr({0.0f, 1.0f, 0.0f}) *
                m_Settings.MaxSpeed;
            accel = accel + ComputeSteerToward(desiredSep, self.Velocity, m_Settings.MaxForce) *
                                m_Settings.SeparationWeight;
        }
        if (neighCount > 0)
        {
            const float32 invN = 1.0f / static_cast<float32>(neighCount);
            const Mathematics::Vector3 desiredAlign =
                (alignSum * invN).NormalizeOr(self.Velocity) * m_Settings.MaxSpeed;
            accel = accel + ComputeSteerToward(desiredAlign, self.Velocity, m_Settings.MaxForce) *
                                m_Settings.AlignmentWeight;

            const Mathematics::Vector3 centerOfMass = cohSum * invN;
            const Mathematics::Vector3 toCenter = centerOfMass - self.Position;
            if (toCenter.LengthSquared() > 1.0e-6f)
            {
                const Mathematics::Vector3 desiredCoh = toCenter.Normalize() * m_Settings.MaxSpeed;
                accel = accel + ComputeSteerToward(desiredCoh, self.Velocity, m_Settings.MaxForce) *
                                    m_Settings.CohesionWeight;
            }
        }

        // Soft containment inside bounds box
        const Mathematics::Vector3 rel = self.Position - m_Settings.BoundsCenter;
        Mathematics::Vector3 boundForce{0.0f, 0.0f, 0.0f};
        if (std::abs(rel.x) > m_Settings.BoundsHalfExtents.x)
            boundForce.x = (rel.x > 0.0f ? -1.0f : 1.0f) * (std::abs(rel.x) - m_Settings.BoundsHalfExtents.x);
        if (std::abs(rel.y) > m_Settings.BoundsHalfExtents.y)
            boundForce.y = (rel.y > 0.0f ? -1.0f : 1.0f) * (std::abs(rel.y) - m_Settings.BoundsHalfExtents.y);
        if (std::abs(rel.z) > m_Settings.BoundsHalfExtents.z)
            boundForce.z = (rel.z > 0.0f ? -1.0f : 1.0f) * (std::abs(rel.z) - m_Settings.BoundsHalfExtents.z);
        accel = accel + boundForce * m_Settings.BoundaryTurnWeight;

        // Deterministic gentle wander
        const float32 phase = static_cast<float32>(self.Id) * 1.37f + m_ElapsedTime * 1.9f;
        const Mathematics::Vector3 wander(std::sin(phase), 0.35f * std::sin(phase * 0.7f), std::cos(phase * 1.1f));
        accel = accel + wander * m_Settings.WanderStrength;

        // Wind coupling
        accel = accel + windVelocity * m_Settings.WindInfluence;
        accelerations[i] = ClampMagnitude(accel, m_Settings.MaxForce * 2.0f);
    }

    for (uint32 i = 0; i < static_cast<uint32>(m_Agents.size()); ++i)
    {
        BoidAgent& agent = m_Agents[i];
        if (agent.State == BoidState::Perched)
        {
            continue;
        }
        agent.Velocity = agent.Velocity + accelerations[i] * clampedDt;
        const float32 spd = agent.Velocity.Length();
        if (spd > 1.0e-5f)
        {
            const float32 clampedSpd = std::clamp(spd, m_Settings.MinSpeed, m_Settings.MaxSpeed);
            agent.Velocity = agent.Velocity * (clampedSpd / spd);
        }
        else
        {
            agent.Velocity = Mathematics::Vector3(0.0f, 0.0f, m_Settings.MinSpeed);
        }
        agent.Position = agent.Position + agent.Velocity * clampedDt;
    }
}

} // namespace GameEngine::AI
