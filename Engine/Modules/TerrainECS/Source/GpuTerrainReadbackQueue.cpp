// SPDX-License-Identifier: MIT
// Clean-room C++20 implementation inspired by the design concept of snapshot-frozen
// asynchronous GPU terrain height readback queues (design reference: /gpu-terrain-readback-queries).
// No external code, shaders, or assets were copied.

#include "TerrainECS/GpuTerrainReadbackQueue.h"

#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace GameEngine::TerrainECS
{
namespace
{

constexpr float32 kMinTileSize = 1.0e-4f;
constexpr uint32 kMinSamplesPerSide = 2u;

bool TileCoordLess(const TerrainTileIndexEntry& a, const TerrainTileIndexEntry& b)
{
    if (a.TileZ != b.TileZ)
        return a.TileZ < b.TileZ;
    return a.TileX < b.TileX;
}

bool ValidateAndSortTiles(const TerrainReadbackSnapshotDesc& desc,
                          std::span<const TerrainTileIndexEntry> rawTiles,
                          std::vector<TerrainTileIndexEntry>& outSorted,
                          uint32& outRequiredHeightCount)
{
    if (!std::isfinite(desc.TileSize) || desc.TileSize < kMinTileSize)
        return false;
    if (desc.SamplesPerSide < kMinSamplesPerSide)
        return false;
    if (!std::isfinite(desc.FallbackHeight))
        return false;

    const uint64 tileSampleCount = static_cast<uint64>(desc.SamplesPerSide) *
                                   static_cast<uint64>(desc.SamplesPerSide);
    if (tileSampleCount > static_cast<uint64>(std::numeric_limits<uint32>::max()))
        return false;

    outSorted.assign(rawTiles.begin(), rawTiles.end());
    std::sort(outSorted.begin(), outSorted.end(), TileCoordLess);

    uint64 maxRequired = 0u;
    for (size_t i = 0; i < outSorted.size(); ++i)
    {
        const TerrainTileIndexEntry& entry = outSorted[i];
        if (!std::isfinite(entry.BaseHeight) || !std::isfinite(entry.HeightScale))
            return false;
        // Reject duplicate coordinates so binary lookup is deterministic.
        if (i > 0 && outSorted[i - 1].TileX == entry.TileX && outSorted[i - 1].TileZ == entry.TileZ)
            return false;
        const uint64 endOffset = static_cast<uint64>(entry.HeightBufferOffset) + tileSampleCount;
        if (endOffset > static_cast<uint64>(std::numeric_limits<uint32>::max()))
            return false;
        maxRequired = std::max(maxRequired, endOffset);
    }

    outRequiredHeightCount = static_cast<uint32>(maxRequired);
    return true;
}

} // namespace

TerrainReadbackSnapshot::TerrainReadbackSnapshot(uint64 generation,
                                                 const TerrainReadbackSnapshotDesc& desc,
                                                 std::vector<TerrainTileIndexEntry> sortedTiles,
                                                 std::vector<float32> heights)
    : m_Generation(generation)
    , m_Desc(desc)
    , m_SortedTiles(std::move(sortedTiles))
    , m_Heights(std::move(heights))
{
}

const TerrainTileIndexEntry* TerrainReadbackSnapshot::FindTile(int32 tileX, int32 tileZ) const
{
    TerrainTileIndexEntry key{};
    key.TileX = tileX;
    key.TileZ = tileZ;

    const auto it = std::lower_bound(m_SortedTiles.begin(), m_SortedTiles.end(), key, TileCoordLess);
    if (it == m_SortedTiles.end() || it->TileX != tileX || it->TileZ != tileZ)
        return nullptr;
    return &(*it);
}

bool TerrainReadbackSnapshot::SampleTileBilinear(const TerrainTileIndexEntry& tile,
                                                 float32 localU,
                                                 float32 localV,
                                                 float32& outHeight,
                                                 bool& outNonFinite) const
{
    outNonFinite = false;
    const uint32 side = m_Desc.SamplesPerSide;
    const uint64 sampleCount = static_cast<uint64>(side) * static_cast<uint64>(side);
    const uint64 offset = static_cast<uint64>(tile.HeightBufferOffset);
    if (offset + sampleCount > static_cast<uint64>(m_Heights.size()))
        return false;

    const float32 maxIndex = static_cast<float32>(side - 1u);
    const float32 gx = Math::Clamp01(localU) * maxIndex;
    const float32 gz = Math::Clamp01(localV) * maxIndex;

    const uint32 i0 = std::min(static_cast<uint32>(gx), side - 1u);
    const uint32 j0 = std::min(static_cast<uint32>(gz), side - 1u);
    const uint32 i1 = std::min(i0 + 1u, side - 1u);
    const uint32 j1 = std::min(j0 + 1u, side - 1u);

    const float32 fx = gx - static_cast<float32>(i0);
    const float32 fz = gz - static_cast<float32>(j0);

    const size_t base = static_cast<size_t>(offset);
    const float32 h00 = m_Heights[base + static_cast<size_t>(j0) * side + i0];
    const float32 h10 = m_Heights[base + static_cast<size_t>(j0) * side + i1];
    const float32 h01 = m_Heights[base + static_cast<size_t>(j1) * side + i0];
    const float32 h11 = m_Heights[base + static_cast<size_t>(j1) * side + i1];

    if (!std::isfinite(h00) || !std::isfinite(h10) || !std::isfinite(h01) || !std::isfinite(h11))
    {
        outNonFinite = true;
        return false;
    }

    const float32 rawHeight = Math::Lerp(Math::Lerp(h00, h10, fx),
                                         Math::Lerp(h01, h11, fx),
                                         fz);
    const float32 scaledHeight = tile.BaseHeight + rawHeight * tile.HeightScale;
    if (!std::isfinite(scaledHeight))
    {
        outNonFinite = true;
        return false;
    }

    outHeight = scaledHeight;
    return true;
}

TerrainReadbackSnapshot::HeightQueryResult TerrainReadbackSnapshot::QueryHeight(float32 worldX,
                                                                                float32 worldZ) const
{
    HeightQueryResult result{};
    result.Height = m_Desc.FallbackHeight;

    if (!std::isfinite(worldX) || !std::isfinite(worldZ) || m_Desc.TileSize < kMinTileSize || m_Desc.SamplesPerSide < kMinSamplesPerSide)
    {
        result.NonFiniteSample = !std::isfinite(worldX) || !std::isfinite(worldZ);
        return result;
    }

    const float64 invTile = 1.0 / static_cast<float64>(m_Desc.TileSize);
    const float64 tileCoordX = static_cast<float64>(worldX) * invTile;
    const float64 tileCoordZ = static_cast<float64>(worldZ) * invTile;

    int32 tileX = 0;
    int32 tileZ = 0;
    if (!Math::TryFloorToInteger(tileCoordX, tileX) || !Math::TryFloorToInteger(tileCoordZ, tileZ))
        return result;

    result.TileX = tileX;
    result.TileZ = tileZ;

    const TerrainTileIndexEntry* tile = FindTile(tileX, tileZ);
    if (tile == nullptr)
        return result;

    const float32 localU = static_cast<float32>(tileCoordX - static_cast<float64>(tileX));
    const float32 localV = static_cast<float32>(tileCoordZ - static_cast<float64>(tileZ));

    float32 sampledHeight = m_Desc.FallbackHeight;
    bool nonFinite = false;
    if (!SampleTileBilinear(*tile, localU, localV, sampledHeight, nonFinite))
    {
        result.NonFiniteSample = nonFinite;
        return result;
    }

    result.Height = sampledHeight;
    result.Hit = true;
    return result;
}

Mathematics::Vector3 TerrainReadbackSnapshot::SampleNormal(float32 worldX,
                                                           float32 worldZ,
                                                           float32 sampleSpacing) const
{
    const Mathematics::Vector3 kUp(0.0f, 1.0f, 0.0f);
    if (!std::isfinite(worldX) || !std::isfinite(worldZ) || m_Desc.TileSize < kMinTileSize || m_Desc.SamplesPerSide < kMinSamplesPerSide)
        return kUp;

    float32 step = sampleSpacing;
    if (!std::isfinite(step) || step <= 0.0f)
        step = m_Desc.TileSize / static_cast<float32>(m_Desc.SamplesPerSide - 1u);

    const HeightQueryResult center = QueryHeight(worldX, worldZ);
    const HeightQueryResult right = QueryHeight(worldX + step, worldZ);
    const HeightQueryResult left = QueryHeight(worldX - step, worldZ);
    const HeightQueryResult forward = QueryHeight(worldX, worldZ + step);
    const HeightQueryResult back = QueryHeight(worldX, worldZ - step);

    float32 dhdx = 0.0f;
    if (right.Hit && left.Hit)
        dhdx = (right.Height - left.Height) / (2.0f * step);
    else if (right.Hit && center.Hit)
        dhdx = (right.Height - center.Height) / step;
    else if (center.Hit && left.Hit)
        dhdx = (center.Height - left.Height) / step;

    float32 dhdz = 0.0f;
    if (forward.Hit && back.Hit)
        dhdz = (forward.Height - back.Height) / (2.0f * step);
    else if (forward.Hit && center.Hit)
        dhdz = (forward.Height - center.Height) / step;
    else if (center.Hit && back.Hit)
        dhdz = (center.Height - back.Height) / step;

    if (!std::isfinite(dhdx) || !std::isfinite(dhdz))
        return kUp;

    return Mathematics::Vector3(-dhdx, 1.0f, -dhdz).NormalizeOr(kUp);
}

GpuTerrainReadbackQueue::GpuTerrainReadbackQueue(const GpuTerrainReadbackQueueConfig& config)
    : m_Config(config)
{
    m_Config.MaxPendingRequests = std::max(1u, m_Config.MaxPendingRequests);
    if (!std::isfinite(m_Config.InitialFallbackHeight))
        m_Config.InitialFallbackHeight = 0.0f;
}

uint64 GpuTerrainReadbackQueue::ScheduleReadback(const TerrainReadbackSnapshotDesc& desc,
                                                 std::span<const TerrainTileIndexEntry> tiles)
{
    std::vector<TerrainTileIndexEntry> sortedTiles;
    uint32 requiredHeights = 0u;
    if (!ValidateAndSortTiles(desc, tiles, sortedTiles, requiredHeights))
    {
        m_RejectedRequestCount.fetch_add(1u, std::memory_order_relaxed);
        return kInvalidRequestId;
    }

    PendingRequest request{};
    request.Desc = desc;
    request.FrozenSortedTiles = std::move(sortedTiles);
    request.RequiredHeightCount = requiredHeights;

    std::lock_guard<std::mutex> lock(m_QueueMutex);
    request.RequestId = m_NextRequestId++;
    while (m_PendingRequests.size() >= static_cast<size_t>(m_Config.MaxPendingRequests))
    {
        m_PendingRequests.pop_front();
        m_EvictedRequestCount.fetch_add(1u, std::memory_order_relaxed);
    }

    const uint64 assignedId = request.RequestId;
    m_PendingRequests.push_back(std::move(request));
    return assignedId;
}

bool GpuTerrainReadbackQueue::CompleteReadback(uint64 requestId, std::span<const float32> heightBuffer)
{
    std::vector<float32> empty;
    return CompleteReadbackImpl(requestId, std::move(empty), true, heightBuffer);
}

bool GpuTerrainReadbackQueue::CompleteReadback(uint64 requestId, std::vector<float32>&& heightBuffer)
{
    return CompleteReadbackImpl(requestId, std::move(heightBuffer), false, std::span<const float32>{});
}

bool GpuTerrainReadbackQueue::CompleteReadbackImpl(uint64 requestId,
                                                   std::vector<float32>&& heights,
                                                   bool isCopyCheck,
                                                   std::span<const float32> copySource)
{
    if (requestId == kInvalidRequestId)
    {
        m_RejectedRequestCount.fetch_add(1u, std::memory_order_relaxed);
        return false;
    }

    PendingRequest matched{};
    {
        std::lock_guard<std::mutex> lock(m_QueueMutex);
        if (requestId <= m_LastCompletedRequestId)
        {
            m_StaleDroppedCount.fetch_add(1u, std::memory_order_relaxed);
            return false;
        }

        auto it = std::find_if(m_PendingRequests.begin(), m_PendingRequests.end(),
                               [requestId](const PendingRequest& req) { return req.RequestId == requestId; });
        if (it == m_PendingRequests.end())
        {
            m_RejectedRequestCount.fetch_add(1u, std::memory_order_relaxed);
            return false;
        }

        const size_t providedCount = isCopyCheck ? copySource.size() : heights.size();
        if (providedCount < static_cast<size_t>(it->RequiredHeightCount))
        {
            m_RejectedRequestCount.fetch_add(1u, std::memory_order_relaxed);
            return false;
        }

        matched = std::move(*it);

        // Discard the matched request and any older still-pending requests since monotonic publish
        // prevents older readbacks from superseding a newer published snapshot.
        auto eraseEnd = std::next(it);
        const size_t supersededCount = static_cast<size_t>(std::distance(m_PendingRequests.begin(), it));
        if (supersededCount > 0u)
            m_StaleDroppedCount.fetch_add(static_cast<uint64>(supersededCount), std::memory_order_relaxed);
        m_PendingRequests.erase(m_PendingRequests.begin(), eraseEnd);
        m_LastCompletedRequestId = requestId;
    }

    if (isCopyCheck)
        heights.assign(copySource.begin(), copySource.end());

    {
        std::lock_guard<std::mutex> lock(m_PublishMutex);
        const uint64 nextGen = m_PublishedGeneration.load(std::memory_order_relaxed) + 1u;
        auto snapshot = std::make_shared<TerrainReadbackSnapshot>(nextGen,
                                                                  matched.Desc,
                                                                  std::move(matched.FrozenSortedTiles),
                                                                  std::move(heights));
        m_PublishedSnapshot = std::move(snapshot);
        m_PublishedGeneration.store(nextGen, std::memory_order_release);
    }

    m_CompletedRequestCount.fetch_add(1u, std::memory_order_relaxed);
    return true;
}

std::shared_ptr<const TerrainReadbackSnapshot> GpuTerrainReadbackQueue::AcquireSnapshot() const
{
    std::lock_guard<std::mutex> lock(m_PublishMutex);
    return m_PublishedSnapshot;
}

float32 GpuTerrainReadbackQueue::SampleHeight(float32 worldX, float32 worldZ, bool* outHit) const
{
    m_TotalQueries.fetch_add(1u, std::memory_order_relaxed);
    const std::shared_ptr<const TerrainReadbackSnapshot> snapshot = AcquireSnapshot();
    if (!snapshot)
    {
        m_MissQueries.fetch_add(1u, std::memory_order_relaxed);
        if (outHit != nullptr)
            *outHit = false;
        return m_Config.InitialFallbackHeight;
    }

    const TerrainReadbackSnapshot::HeightQueryResult result = snapshot->QueryHeight(worldX, worldZ);
    if (result.NonFiniteSample)
        m_NonFiniteQueries.fetch_add(1u, std::memory_order_relaxed);
    if (result.Hit)
        m_HitQueries.fetch_add(1u, std::memory_order_relaxed);
    else
        m_MissQueries.fetch_add(1u, std::memory_order_relaxed);

    if (outHit != nullptr)
        *outHit = result.Hit;
    return result.Height;
}

Mathematics::Vector3 GpuTerrainReadbackQueue::SampleNormal(float32 worldX,
                                                           float32 worldZ,
                                                           float32 sampleSpacing) const
{
    m_TotalQueries.fetch_add(1u, std::memory_order_relaxed);
    const std::shared_ptr<const TerrainReadbackSnapshot> snapshot = AcquireSnapshot();
    if (!snapshot)
    {
        m_MissQueries.fetch_add(1u, std::memory_order_relaxed);
        return Mathematics::Vector3(0.0f, 1.0f, 0.0f);
    }

    const TerrainReadbackSnapshot::HeightQueryResult center = snapshot->QueryHeight(worldX, worldZ);
    if (center.NonFiniteSample)
        m_NonFiniteQueries.fetch_add(1u, std::memory_order_relaxed);
    if (center.Hit)
        m_HitQueries.fetch_add(1u, std::memory_order_relaxed);
    else
        m_MissQueries.fetch_add(1u, std::memory_order_relaxed);

    return snapshot->SampleNormal(worldX, worldZ, sampleSpacing);
}

void GpuTerrainReadbackQueue::ClearPending()
{
    std::lock_guard<std::mutex> lock(m_QueueMutex);
    m_PendingRequests.clear();
}

void GpuTerrainReadbackQueue::Reset()
{
    {
        std::lock_guard<std::mutex> lock(m_QueueMutex);
        m_PendingRequests.clear();
        m_LastCompletedRequestId = 0u;
    }
    {
        std::lock_guard<std::mutex> lock(m_PublishMutex);
        m_PublishedSnapshot.reset();
        m_PublishedGeneration.store(0u, std::memory_order_release);
    }
}

TerrainReadbackDiagnostics GpuTerrainReadbackQueue::GetDiagnostics() const
{
    TerrainReadbackDiagnostics diag{};
    {
        std::lock_guard<std::mutex> lock(m_QueueMutex);
        diag.PendingRequestCount = static_cast<uint32>(m_PendingRequests.size());
    }
    {
        std::lock_guard<std::mutex> lock(m_PublishMutex);
        if (m_PublishedSnapshot)
        {
            diag.PublishedGeneration = m_PublishedSnapshot->GetGeneration();
            diag.PublishedTileCount = m_PublishedSnapshot->GetTileCount();
        }
    }

    diag.EvictedRequestCount = m_EvictedRequestCount.load(std::memory_order_relaxed);
    diag.CompletedRequestCount = m_CompletedRequestCount.load(std::memory_order_relaxed);
    diag.RejectedRequestCount = m_RejectedRequestCount.load(std::memory_order_relaxed);
    diag.StaleDroppedCount = m_StaleDroppedCount.load(std::memory_order_relaxed);
    diag.TotalQueries = m_TotalQueries.load(std::memory_order_relaxed);
    diag.HitQueries = m_HitQueries.load(std::memory_order_relaxed);
    diag.MissQueries = m_MissQueries.load(std::memory_order_relaxed);
    diag.NonFiniteQueries = m_NonFiniteQueries.load(std::memory_order_relaxed);
    return diag;
}

} // namespace GameEngine::TerrainECS
