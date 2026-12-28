#include "Networking/ReplicationGraph.h"

#include "Mathematics/Interpolation.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Networking
{
namespace
{

constexpr float32 kMinCellSizeMeters = 1.0f;
constexpr int64 kMaxCellQuerySpan = 32; // Safety bound when radius >> cellSize (falls back to all occupied cells).

uint64 MixCellCoord(int64 v)
{
    return Hashing::SplitMix64(static_cast<uint64>(v));
}

} // namespace

size_t ReplicationGraph::CellKeyHash::operator()(const CellKey& key) const noexcept
{
    uint64 h = MixCellCoord(key.X);
    h = Hashing::HashCombine(h, MixCellCoord(key.Y));
    h = Hashing::HashCombine(h, MixCellCoord(key.Z));
    return static_cast<size_t>(h);
}

ReplicationGraph::ReplicationGraph(const ReplicationGraphConfig& config)
{
    Configure(config);
}

void ReplicationGraph::Configure(const ReplicationGraphConfig& config)
{
    const bool cellSizeChanged =
        std::fabs(config.CellSizeMeters - m_Config.CellSizeMeters) > 1.0e-4f;

    m_Config = config;
    m_Config.CellSizeMeters = std::max(kMinCellSizeMeters, m_Config.CellSizeMeters);
    m_Config.DefaultInterestRadius = std::max(0.0f, m_Config.DefaultInterestRadius);
    m_InvCellSize = 1.0 / static_cast<float64>(m_Config.CellSizeMeters);
    NormalizeTiers();

    if (cellSizeChanged && !m_Entities.empty())
    {
        m_Cells.clear();
        for (auto& [netId, stored] : m_Entities)
        {
            if (!stored.Node.AlwaysRelevant)
            {
                stored.Cell = ComputeCell(stored.Node.Position);
                stored.InSpatialGrid = true;
                InsertIntoCell(stored.Cell, netId);
            }
            else
            {
                stored.InSpatialGrid = false;
            }
        }
    }
}

void ReplicationGraph::NormalizeTiers()
{
    if (!m_Config.EnableDistanceTiers)
    {
        m_Config.Tiers.clear();
        return;
    }

    if (m_Config.Tiers.empty())
    {
        const float32 r = (m_Config.DefaultInterestRadius > 0.0f) ? m_Config.DefaultInterestRadius : 150.0f;
        m_Config.Tiers = {
            ReplicationFrequencyTier{std::min(25.0f, r), 1u, 4.0f},
            ReplicationFrequencyTier{std::min(75.0f, r), 2u, 2.0f},
            ReplicationFrequencyTier{r, 4u, 1.0f},
        };
    }

    for (ReplicationFrequencyTier& tier : m_Config.Tiers)
    {
        tier.MaxDistance = std::max(0.0f, tier.MaxDistance);
        tier.TickInterval = std::max(1u, tier.TickInterval);
        tier.PriorityMultiplier = std::max(0.01f, tier.PriorityMultiplier);
    }

    std::sort(m_Config.Tiers.begin(), m_Config.Tiers.end(),
              [](const ReplicationFrequencyTier& a, const ReplicationFrequencyTier& b) {
                  return a.MaxDistance < b.MaxDistance;
              });
}

void ReplicationGraph::Clear()
{
    m_Entities.clear();
    m_Cells.clear();
    m_AlwaysRelevantIds.clear();
    m_Peers.clear();
}

ReplicationGraph::CellKey ReplicationGraph::ComputeCell(
    const Mathematics::WorldPosition& position) const
{
    const float64 fx = std::floor(position.X * m_InvCellSize);
    const float64 fy = std::floor(position.Y * m_InvCellSize);
    const float64 fz = std::floor(position.Z * m_InvCellSize);
    constexpr float64 kMinCoord = -1.0e15;
    constexpr float64 kMaxCoord = 1.0e15;
    return CellKey{
        static_cast<int64>(std::clamp(std::isfinite(fx) ? fx : 0.0, kMinCoord, kMaxCoord)),
        static_cast<int64>(std::clamp(std::isfinite(fy) ? fy : 0.0, kMinCoord, kMaxCoord)),
        static_cast<int64>(std::clamp(std::isfinite(fz) ? fz : 0.0, kMinCoord, kMaxCoord)),
    };
}

void ReplicationGraph::InsertIntoCell(const CellKey& cell, uint64 netId)
{
    m_Cells[cell].push_back(netId);
}

void ReplicationGraph::EraseFromCell(const CellKey& cell, uint64 netId)
{
    const auto it = m_Cells.find(cell);
    if (it == m_Cells.end())
        return;

    std::vector<uint64>& bucket = it->second;
    for (size_t i = 0u; i < bucket.size(); ++i)
    {
        if (bucket[i] == netId)
        {
            bucket[i] = bucket.back();
            bucket.pop_back();
            break;
        }
    }
    if (bucket.empty())
        m_Cells.erase(it);
}

void ReplicationGraph::UpsertEntity(const ReplicationEntityNode& node)
{
    if (node.NetId == 0ull)
        return;

    auto it = m_Entities.find(node.NetId);
    if (it == m_Entities.end())
    {
        StoredEntity entry{};
        entry.Node = node;
        if (node.AlwaysRelevant)
        {
            m_AlwaysRelevantIds.push_back(node.NetId);
            entry.InSpatialGrid = false;
        }
        else
        {
            entry.Cell = ComputeCell(node.Position);
            entry.InSpatialGrid = true;
            InsertIntoCell(entry.Cell, node.NetId);
        }
        m_Entities.emplace(node.NetId, entry);
        return;
    }

    StoredEntity& entry = it->second;
    const bool wasAlwaysRelevant = entry.Node.AlwaysRelevant;
    entry.Node = node;

    if (node.AlwaysRelevant)
    {
        if (!wasAlwaysRelevant)
        {
            if (entry.InSpatialGrid)
            {
                EraseFromCell(entry.Cell, node.NetId);
                entry.InSpatialGrid = false;
            }
            m_AlwaysRelevantIds.push_back(node.NetId);
        }
    }
    else
    {
        if (wasAlwaysRelevant)
        {
            const auto arIt = std::find(m_AlwaysRelevantIds.begin(), m_AlwaysRelevantIds.end(), node.NetId);
            if (arIt != m_AlwaysRelevantIds.end())
            {
                *arIt = m_AlwaysRelevantIds.back();
                m_AlwaysRelevantIds.pop_back();
            }
        }
        const CellKey newCell = ComputeCell(node.Position);
        if (!entry.InSpatialGrid)
        {
            entry.Cell = newCell;
            entry.InSpatialGrid = true;
            InsertIntoCell(newCell, node.NetId);
        }
        else if (!(entry.Cell == newCell))
        {
            EraseFromCell(entry.Cell, node.NetId);
            entry.Cell = newCell;
            InsertIntoCell(newCell, node.NetId);
        }
    }
}

bool ReplicationGraph::RemoveEntity(uint64 netId)
{
    const auto it = m_Entities.find(netId);
    if (it == m_Entities.end())
        return false;

    const StoredEntity& entry = it->second;
    if (entry.Node.AlwaysRelevant)
    {
        const auto arIt = std::find(m_AlwaysRelevantIds.begin(), m_AlwaysRelevantIds.end(), netId);
        if (arIt != m_AlwaysRelevantIds.end())
        {
            *arIt = m_AlwaysRelevantIds.back();
            m_AlwaysRelevantIds.pop_back();
        }
    }
    else if (entry.InSpatialGrid)
    {
        EraseFromCell(entry.Cell, netId);
    }

    m_Entities.erase(it);
    for (auto& [peerId, peer] : m_Peers)
    {
        (void)peerId;
        peer.EntityStates.erase(netId);
    }
    return true;
}

void ReplicationGraph::RemovePeer(uint32 peerId)
{
    m_Peers.erase(peerId);
}

void ReplicationGraph::RemovePeerEntity(uint32 peerId, uint64 netId)
{
    if (const auto it = m_Peers.find(peerId); it != m_Peers.end())
        it->second.EntityStates.erase(netId);
}

void ReplicationGraph::SetPeerOrigin(uint32 peerId, const Mathematics::WorldPosition& origin)
{
    PeerData& peer = m_Peers[peerId];
    peer.Origin = origin;
    peer.HasOrigin = true;
}

void ReplicationGraph::ClearPeerOrigin(uint32 peerId)
{
    if (const auto it = m_Peers.find(peerId); it != m_Peers.end())
        it->second.HasOrigin = false;
}

bool ReplicationGraph::GetPeerOrigin(uint32 peerId, Mathematics::WorldPosition& outOrigin) const
{
    const auto it = m_Peers.find(peerId);
    if (it == m_Peers.end() || !it->second.HasOrigin)
        return false;
    outOrigin = it->second.Origin;
    return true;
}

const ReplicationFrequencyTier& ReplicationGraph::ResolveTier(float32 distance,
                                                              float32 activeRadius,
                                                              bool alwaysRelevant) const
{
    static constexpr ReplicationFrequencyTier kAlwaysTier{0.0f, 1u, 4.0f};
    static constexpr ReplicationFrequencyTier kDefaultSingleTier{0.0f, 1u, 1.0f};
    if (alwaysRelevant)
        return kAlwaysTier;
    if (!m_Config.EnableDistanceTiers || m_Config.Tiers.empty())
        return kDefaultSingleTier;

    for (const ReplicationFrequencyTier& tier : m_Config.Tiers)
    {
        if (distance <= tier.MaxDistance)
            return tier;
    }
    (void)activeRadius;
    return m_Config.Tiers.back();
}

void ReplicationGraph::QueryRelevantForPeer(uint32 peerId,
                                            uint32 currentTick,
                                            float32 interestRadiusOverride,
                                            ReplicationQueryResult& outResult)
{
    outResult.Candidates.clear();
    outResult.SpatialCellsVisited = 0u;
    outResult.EntitiesScanned = 0u;

    PeerData& peer = m_Peers[peerId];
    const float32 activeRadius =
        (interestRadiusOverride >= 0.0f) ? interestRadiusOverride : m_Config.DefaultInterestRadius;
    const bool useSpatialFilter = peer.HasOrigin && activeRadius > 0.0f;
    const float64 radiusSq = static_cast<float64>(activeRadius) * static_cast<float64>(activeRadius);

    auto evaluateEntity = [&](const StoredEntity& stored, bool forceRelevant)
    {
        ++outResult.EntitiesScanned;

        float64 distance = 0.0;
        if (peer.HasOrigin)
        {
            const Mathematics::Vector3F64 offset = stored.Node.Position.ExactOffsetFrom(peer.Origin);
            const float64 distSq = offset.X * offset.X + offset.Y * offset.Y + offset.Z * offset.Z;
            if (!forceRelevant && useSpatialFilter && distSq > radiusSq)
                return;
            distance = std::sqrt(distSq);
        }

        const float32 distF32 = static_cast<float32>(distance);
        const ReplicationFrequencyTier& tier =
            ResolveTier(distF32, activeRadius, stored.Node.AlwaysRelevant);

        PeerEntityState& state = peer.EntityStates[stored.Node.NetId];
        const float32 baseWeight =
            std::max(1.0f, static_cast<float32>(stored.Node.Priority)) / 128.0f;
        const float32 proximityBoost =
            (activeRadius > 0.0f && !stored.Node.AlwaysRelevant)
                ? (1.0f + Math::Clamp01(1.0f - (distF32 / activeRadius)))
                : 1.5f;
        if (!state.HasBeenTouched || state.LastTouchedTick != currentTick)
        {
            state.AccumulatedPriority += baseWeight * tier.PriorityMultiplier * proximityBoost;
            state.LastTouchedTick = currentTick;
            state.HasBeenTouched = true;
        }

        const bool dueByTier =
            !state.HasBeenSent || (currentTick >= state.LastSentTick &&
                                   (currentTick - state.LastSentTick) >= tier.TickInterval);

        ReplicationCandidate candidate{};
        candidate.NetId = stored.Node.NetId;
        candidate.Distance = distF32;
        candidate.AccumulatedPriority = state.AccumulatedPriority;
        candidate.TickInterval = tier.TickInterval;
        candidate.AlwaysRelevant = stored.Node.AlwaysRelevant;
        candidate.DueForUpdate = dueByTier;
        outResult.Candidates.push_back(candidate);
    };

    if (!useSpatialFilter)
    {
        outResult.SpatialCellsVisited = static_cast<uint32>(m_Cells.size());
        outResult.Candidates.reserve(m_Entities.size());
        for (const auto& [netId, stored] : m_Entities)
        {
            (void)netId;
            evaluateEntity(stored, true);
        }
    }
    else
    {
        // Always evaluate globally relevant entities without touching distant spatial cells.
        for (uint64 netId : m_AlwaysRelevantIds)
        {
            if (const auto it = m_Entities.find(netId); it != m_Entities.end())
                evaluateEntity(it->second, true);
        }

        const int64 cellSpan = static_cast<int64>(std::ceil(
            static_cast<float64>(activeRadius) * m_InvCellSize));
        if (cellSpan <= kMaxCellQuerySpan)
        {
            const CellKey center = ComputeCell(peer.Origin);
            const int64 minX = center.X - cellSpan;
            const int64 maxX = center.X + cellSpan;
            const int64 minY = center.Y - cellSpan;
            const int64 maxY = center.Y + cellSpan;
            const int64 minZ = center.Z - cellSpan;
            const int64 maxZ = center.Z + cellSpan;

            for (int64 cz = minZ; cz <= maxZ; ++cz)
            {
                for (int64 cy = minY; cy <= maxY; ++cy)
                {
                    for (int64 cx = minX; cx <= maxX; ++cx)
                    {
                        const CellKey key{cx, cy, cz};
                        ++outResult.SpatialCellsVisited;
                        const auto cellIt = m_Cells.find(key);
                        if (cellIt == m_Cells.end())
                            continue;
                        for (uint64 netId : cellIt->second)
                        {
                            if (const auto entIt = m_Entities.find(netId); entIt != m_Entities.end())
                                evaluateEntity(entIt->second, false);
                        }
                    }
                }
            }
        }
        else
        {
            // When radius spans far more cells than a local window, visit only occupied cells.
            for (const auto& [key, bucket] : m_Cells)
            {
                (void)key;
                ++outResult.SpatialCellsVisited;
                for (uint64 netId : bucket)
                {
                    if (const auto entIt = m_Entities.find(netId); entIt != m_Entities.end())
                        evaluateEntity(entIt->second, false);
                }
            }
        }
    }

    std::sort(outResult.Candidates.begin(), outResult.Candidates.end(),
              [](const ReplicationCandidate& a, const ReplicationCandidate& b) {
                  if (a.DueForUpdate != b.DueForUpdate)
                      return a.DueForUpdate;
                  if (a.AccumulatedPriority != b.AccumulatedPriority)
                      return a.AccumulatedPriority > b.AccumulatedPriority;
                  return a.NetId < b.NetId;
              });
}

void ReplicationGraph::MarkEntitySent(uint32 peerId, uint64 netId, uint32 sentTick)
{
    PeerEntityState& state = m_Peers[peerId].EntityStates[netId];
    state.AccumulatedPriority = 0.0f;
    state.LastSentTick = sentTick;
    state.LastTouchedTick = sentTick;
    state.HasBeenSent = true;
    state.HasBeenTouched = true;
}

float32 ReplicationGraph::GetAccumulatedPriority(uint32 peerId, uint64 netId) const
{
    const auto peerIt = m_Peers.find(peerId);
    if (peerIt == m_Peers.end())
        return 0.0f;
    const auto entIt = peerIt->second.EntityStates.find(netId);
    return (entIt != peerIt->second.EntityStates.end()) ? entIt->second.AccumulatedPriority : 0.0f;
}

bool ReplicationGraph::IsEntityInRangeForPeer(uint32 peerId,
                                              uint64 netId,
                                              float32 interestRadiusOverride) const
{
    const auto entIt = m_Entities.find(netId);
    if (entIt == m_Entities.end())
        return false;
    if (entIt->second.Node.AlwaysRelevant)
        return true;

    const auto peerIt = m_Peers.find(peerId);
    if (peerIt == m_Peers.end() || !peerIt->second.HasOrigin)
        return true;

    const float32 activeRadius =
        (interestRadiusOverride >= 0.0f) ? interestRadiusOverride : m_Config.DefaultInterestRadius;
    if (activeRadius <= 0.0f)
        return true;

    const Mathematics::Vector3F64 offset =
        entIt->second.Node.Position.ExactOffsetFrom(peerIt->second.Origin);
    const float64 distSq = offset.X * offset.X + offset.Y * offset.Y + offset.Z * offset.Z;
    return distSq <= static_cast<float64>(activeRadius) * static_cast<float64>(activeRadius);
}

std::vector<uint64> ReplicationGraph::SelectWithinBudget(
    const std::vector<ReplicationCandidate>& candidates,
    const std::vector<uint32>& estimatedBytes,
    uint32 byteBudget)
{
    std::vector<uint64> selected;
    const size_t count = std::min(candidates.size(), estimatedBytes.size());
    selected.reserve(count);

    uint64 usedBytes = 0ull;
    for (size_t i = 0u; i < count; ++i)
    {
        if (!candidates[i].DueForUpdate)
            continue;
        if (byteBudget > 0u && !selected.empty() &&
            usedBytes + static_cast<uint64>(estimatedBytes[i]) > static_cast<uint64>(byteBudget))
        {
            continue;
        }
        selected.push_back(candidates[i].NetId);
        usedBytes += static_cast<uint64>(estimatedBytes[i]);
    }
    return selected;
}

} // namespace GameEngine::Networking
