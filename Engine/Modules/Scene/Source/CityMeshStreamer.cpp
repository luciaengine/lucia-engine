#include "Scene/CityMeshStreamer.h"

#include <algorithm>
#include <chrono>
#include <cmath>

namespace GameEngine::Scene
{
namespace
{

constexpr float kMinFalloffEpsilon = 1e-3f;

} // namespace

CityMeshStreamer::CityMeshStreamer(CityMeshStreamerConfig config)
    : m_Config(config)
    , m_GlobalEstimatedMs(std::max(0.0, config.InitialEstimatedChunkMs))
{
}

void CityMeshStreamer::SetRebuildCallback(CityChunkRebuildCallback callback)
{
    m_RebuildCallback = std::move(callback);
}

void CityMeshStreamer::SetConfig(const CityMeshStreamerConfig& config)
{
    m_Config = config;
    if (m_GlobalEstimatedMs <= 0.0)
    {
        m_GlobalEstimatedMs = std::max(0.0, config.InitialEstimatedChunkMs);
    }
}

uint64 CityMeshStreamer::MarkDirty(CityChunkCoord coord,
                                   CityChunkDirtyFlags dirtyFlags,
                                   bool urgent)
{
    if (dirtyFlags == CityChunkDirtyFlags::None)
    {
        return 0u;
    }

    auto [it, inserted] = m_Chunks.emplace(coord, ChunkRecord{});
    ChunkRecord& chunk = it->second;
    if (inserted)
    {
        chunk.Coord = coord;
    }

    if (chunk.Pending)
    {
        ++chunk.StaleRevisionsSuperseded;
    }
    else
    {
        chunk.FirstDirtyFrame = m_CurrentFrame;
        chunk.Pending = true;
    }

    ++chunk.LatestRevision;
    chunk.PendingDirtyFlags |= dirtyFlags;
    chunk.LastDirtyFrame = m_CurrentFrame;
    chunk.Urgent = chunk.Urgent || urgent;
    return chunk.LatestRevision;
}

bool CityMeshStreamer::SubmitRevision(CityChunkCoord coord,
                                      uint64 revision,
                                      CityChunkDirtyFlags dirtyFlags,
                                      bool urgent)
{
    if (dirtyFlags == CityChunkDirtyFlags::None || revision == 0u)
    {
        ++m_PendingSkippedStale;
        return false;
    }

    auto [it, inserted] = m_Chunks.emplace(coord, ChunkRecord{});
    ChunkRecord& chunk = it->second;
    if (inserted)
    {
        chunk.Coord = coord;
    }

    if (revision <= chunk.LatestRevision || revision <= chunk.RebuiltRevision)
    {
        ++m_PendingSkippedStale;
        return false;
    }

    if (chunk.Pending)
    {
        ++chunk.StaleRevisionsSuperseded;
    }
    else
    {
        chunk.FirstDirtyFrame = m_CurrentFrame;
        chunk.Pending = true;
    }

    chunk.LatestRevision = revision;
    chunk.PendingDirtyFlags |= dirtyFlags;
    chunk.LastDirtyFrame = m_CurrentFrame;
    chunk.Urgent = chunk.Urgent || urgent;
    return true;
}

bool CityMeshStreamer::CancelChunk(CityChunkCoord coord)
{
    auto it = m_Chunks.find(coord);
    if (it == m_Chunks.end() || !it->second.Pending)
    {
        return false;
    }

    ChunkRecord& chunk = it->second;
    chunk.Pending = false;
    chunk.PendingDirtyFlags = CityChunkDirtyFlags::None;
    chunk.Urgent = false;
    chunk.RebuiltRevision = chunk.LatestRevision;
    chunk.StaleRevisionsSuperseded = 0u;
    ++m_TotalCancelled;
    return true;
}

bool CityMeshStreamer::RemoveChunk(CityChunkCoord coord)
{
    auto it = m_Chunks.find(coord);
    if (it == m_Chunks.end())
    {
        return false;
    }

    if (it->second.Pending)
    {
        ++m_TotalCancelled;
    }
    m_Chunks.erase(it);
    return true;
}

void CityMeshStreamer::Clear()
{
    m_Chunks.clear();
    m_CurrentFrame = 0u;
    m_PendingSkippedStale = 0u;
    m_TotalRebuilt = 0u;
    m_TotalSkippedStale = 0u;
    m_TotalCancelled = 0u;
    m_GlobalEstimatedMs = std::max(0.0, m_Config.InitialEstimatedChunkMs);
    m_LastTelemetry = CityMeshStreamTelemetry{};
}

CityMeshStreamTelemetry CityMeshStreamer::Step(double frameBudgetMs, const CityMeshViewState& view)
{
    CityMeshStreamTelemetry telemetry{};
    telemetry.FrameIndex = m_CurrentFrame;
    const double clampedBudgetMs = std::max(0.0, frameBudgetMs);

    telemetry.SkippedStale = m_PendingSkippedStale;
    m_PendingSkippedStale = 0u;

    Vector<ScoredCandidate> candidates;
    candidates.reserve(m_Chunks.size());

    for (auto& [coord, chunk] : m_Chunks)
    {
        (void)coord;
        if (chunk.StaleRevisionsSuperseded > 0u)
        {
            telemetry.SkippedStale += chunk.StaleRevisionsSuperseded;
            chunk.StaleRevisionsSuperseded = 0u;
        }

        if (!chunk.Pending || chunk.LatestRevision <= chunk.RebuiltRevision)
        {
            chunk.Pending = false;
            continue;
        }

        const uint64 ageFrames = m_CurrentFrame >= chunk.FirstDirtyFrame
                                     ? (m_CurrentFrame - chunk.FirstDirtyFrame)
                                     : 0u;
        bool inFrustum = false;
        float distance = 0.0f;
        const float priority = ScoreChunk(chunk.Coord, view, ageFrames, chunk.Urgent, &inFrustum, &distance);
        const bool starving =
            m_Config.StarvationAgeFrames > 0u && ageFrames >= m_Config.StarvationAgeFrames;

        ScoredCandidate candidate{};
        candidate.Coord = chunk.Coord;
        candidate.Priority = priority;
        candidate.Distance = distance;
        candidate.AgeFrames = ageFrames;
        candidate.Urgent = chunk.Urgent;
        candidate.Starving = starving;
        candidate.InFrustum = inFrustum;
        candidates.push_back(candidate);
    }

    std::sort(candidates.begin(), candidates.end(), [](const ScoredCandidate& a, const ScoredCandidate& b) {
        if (a.Urgent != b.Urgent)
        {
            return a.Urgent > b.Urgent;
        }
        if (a.Starving != b.Starving)
        {
            return a.Starving > b.Starving;
        }
        if (a.Priority != b.Priority)
        {
            return a.Priority > b.Priority;
        }
        if (a.AgeFrames != b.AgeFrames)
        {
            return a.AgeFrames > b.AgeFrames;
        }
        if (a.Distance != b.Distance)
        {
            return a.Distance < b.Distance;
        }
        if (a.Coord.X != b.Coord.X)
        {
            return a.Coord.X < b.Coord.X;
        }
        return a.Coord.Z < b.Coord.Z;
    });

    const double safetyFactor = std::max(0.0, m_Config.CostSafetyFactor);

    for (size_t i = 0u; i < candidates.size(); ++i)
    {
        const ScoredCandidate& candidate = candidates[i];
        auto chunkIt = m_Chunks.find(candidate.Coord);
        if (chunkIt == m_Chunks.end() || !chunkIt->second.Pending)
        {
            continue;
        }

        ChunkRecord& chunk = chunkIt->second;
        const double estimatedMs = GetEstimatedChunkCostMs(candidate.Coord) * safetyFactor;
        const double remainingMs = std::max(0.0, clampedBudgetMs - telemetry.SpentMs);

        bool canExecute = false;
        if (clampedBudgetMs <= 0.0)
        {
            canExecute = false;
        }
        else if (telemetry.RebuiltThisFrame == 0u && telemetry.FailedThisFrame == 0u)
        {
            canExecute = m_Config.GuaranteeForwardProgress || estimatedMs <= remainingMs;
        }
        else
        {
            canExecute = telemetry.SpentMs < clampedBudgetMs && estimatedMs <= remainingMs;
        }

        if (!canExecute)
        {
            telemetry.DroppedOrDeferred += (candidates.size() - i);
            break;
        }

        CityChunkRebuildRequest request{};
        request.Coord = chunk.Coord;
        request.Revision = chunk.LatestRevision;
        request.DirtyFlags = chunk.PendingDirtyFlags;
        request.Urgent = chunk.Urgent;
        request.InFrustum = candidate.InFrustum;
        request.AgeFrames = candidate.AgeFrames;
        request.RemainingBudgetMs = remainingMs;

        CityChunkRebuildResult result{};
        const auto start = std::chrono::steady_clock::now();
        if (m_RebuildCallback)
        {
            result = m_RebuildCallback(request);
        }
        else
        {
            result.Success = true;
            result.MeasuredMs = m_GlobalEstimatedMs;
        }
        const auto end = std::chrono::steady_clock::now();

        const double measuredMs = result.MeasuredMs >= 0.0
                                      ? result.MeasuredMs
                                      : std::chrono::duration<double, std::milli>(end - start).count();

        telemetry.SpentMs += measuredMs;
        UpdateCostEstimate(chunk, measuredMs);

        if (result.Success)
        {
            chunk.RebuiltRevision = request.Revision;
            chunk.PendingDirtyFlags = CityChunkDirtyFlags::None;
            chunk.Pending = false;
            chunk.Urgent = false;
            ++telemetry.RebuiltThisFrame;
            ++m_TotalRebuilt;
        }
        else
        {
            ++telemetry.FailedThisFrame;
            ++telemetry.DroppedOrDeferred;
        }
    }

    for (const auto& [coord, chunk] : m_Chunks)
    {
        (void)coord;
        if (chunk.Pending && chunk.LatestRevision > chunk.RebuiltRevision)
        {
            ++telemetry.PendingChunks;
            const uint64 ageFrames = m_CurrentFrame >= chunk.FirstDirtyFrame
                                         ? (m_CurrentFrame - chunk.FirstDirtyFrame)
                                         : 0u;
            telemetry.MaxAgeFrames = std::max(telemetry.MaxAgeFrames, ageFrames);
        }
    }

    m_TotalSkippedStale += telemetry.SkippedStale;
    telemetry.EstimatedChunkMs = m_GlobalEstimatedMs;
    m_LastTelemetry = telemetry;
    ++m_CurrentFrame;
    return telemetry;
}

Mathematics::AABB CityMeshStreamer::ComputeChunkBounds(CityChunkCoord coord) const
{
    const float size = std::max(m_Config.ChunkSizeMeters, kMinFalloffEpsilon);
    const float minX = static_cast<float>(coord.X) * size;
    const float minZ = static_cast<float>(coord.Z) * size;
    return Mathematics::AABB{
        Mathematics::Vector3{minX, m_Config.ChunkMinY, minZ},
        Mathematics::Vector3{minX + size, m_Config.ChunkMaxY, minZ + size}};
}

float CityMeshStreamer::ScoreChunk(CityChunkCoord coord,
                                   const CityMeshViewState& view,
                                   uint64 ageFrames,
                                   bool urgent,
                                   bool* outInFrustum,
                                   float* outDistance) const
{
    const Mathematics::AABB bounds = ComputeChunkBounds(coord);
    const Mathematics::Vector3 center = (bounds.min + bounds.max) * 0.5f;
    const float distance = (center - view.CameraPosition).Length();

    const bool inFrustum = view.HasFrustum && !view.FrustumPlanes.empty() &&
                           IsAabbInFrustum(bounds, view.FrustumPlanes);

    if (outInFrustum)
    {
        *outInFrustum = inFrustum;
    }
    if (outDistance)
    {
        *outDistance = distance;
    }

    const float falloff = std::max(m_Config.DistanceFalloffMeters, kMinFalloffEpsilon);
    const float distanceTerm = m_Config.DistanceWeight * (1.0f / (1.0f + distance / falloff));
    const float frustumTerm = inFrustum ? m_Config.FrustumBoost : 0.0f;
    const float ageTerm = std::min(m_Config.MaxAgeBoost,
                                   static_cast<float>(ageFrames) * std::max(0.0f, m_Config.AgeWeightPerFrame));
    const float urgentTerm = urgent ? m_Config.UrgentBoost : 0.0f;

    return distanceTerm + frustumTerm + ageTerm + urgentTerm;
}

bool CityMeshStreamer::GetChunkState(CityChunkCoord coord, CityChunkStateSnapshot& outSnapshot) const
{
    auto it = m_Chunks.find(coord);
    if (it == m_Chunks.end())
    {
        return false;
    }

    const ChunkRecord& chunk = it->second;
    outSnapshot.Coord = chunk.Coord;
    outSnapshot.LatestRevision = chunk.LatestRevision;
    outSnapshot.RebuiltRevision = chunk.RebuiltRevision;
    outSnapshot.PendingDirtyFlags = chunk.PendingDirtyFlags;
    outSnapshot.FirstDirtyFrame = chunk.FirstDirtyFrame;
    outSnapshot.LastDirtyFrame = chunk.LastDirtyFrame;
    outSnapshot.Pending = chunk.Pending;
    outSnapshot.Urgent = chunk.Urgent;
    outSnapshot.LastRebuildMs = chunk.LastRebuildMs;
    return true;
}

size_t CityMeshStreamer::GetPendingCount() const
{
    size_t count = 0u;
    for (const auto& [coord, chunk] : m_Chunks)
    {
        (void)coord;
        if (chunk.Pending && chunk.LatestRevision > chunk.RebuiltRevision)
        {
            ++count;
        }
    }
    return count;
}

double CityMeshStreamer::GetEstimatedChunkCostMs(CityChunkCoord coord) const
{
    auto it = m_Chunks.find(coord);
    if (it != m_Chunks.end() && it->second.LastRebuildMs > 0.0)
    {
        return 0.5 * it->second.LastRebuildMs + 0.5 * m_GlobalEstimatedMs;
    }
    return m_GlobalEstimatedMs;
}

bool CityMeshStreamer::IsAabbInFrustum(const Mathematics::AABB& bounds,
                                       std::span<const Mathematics::Plane> planes) const
{
    for (const Mathematics::Plane& plane : planes)
    {
        const Mathematics::Vector3 positiveVertex{
            plane.normal.x >= 0.0f ? bounds.max.x : bounds.min.x,
            plane.normal.y >= 0.0f ? bounds.max.y : bounds.min.y,
            plane.normal.z >= 0.0f ? bounds.max.z : bounds.min.z};
        if (Mathematics::Vector3::Dot(plane.normal, positiveVertex) + plane.d < 0.0f)
        {
            return false;
        }
    }
    return true;
}

void CityMeshStreamer::UpdateCostEstimate(ChunkRecord& chunk, double measuredMs)
{
    const double maxHint = std::max(0.0, m_Config.MaxSingleChunkMsHint);
    const double clamped = std::clamp(measuredMs, 0.0, maxHint > 0.0 ? maxHint : measuredMs);
    chunk.LastRebuildMs = clamped;

    const double alpha = std::clamp(m_Config.CostEmaAlpha, 0.01, 1.0);
    m_GlobalEstimatedMs = alpha * clamped + (1.0 - alpha) * m_GlobalEstimatedMs;
}

} // namespace GameEngine::Scene
