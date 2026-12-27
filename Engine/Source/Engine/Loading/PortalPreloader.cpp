#include "Engine/Loading/PortalPreloader.h"
#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <unordered_set>

namespace GameEngine::Loading
{
namespace
{

constexpr float kMinDistanceEpsilon = 1e-5f;
constexpr float kMinRadiusEpsilon = 1e-3f;

float ComputePriorityScore(const PortalDescriptor& descriptor, float distance, float facingDot)
{
    const float safeRadius = std::max(descriptor.PreloadRadius, kMinRadiusEpsilon);
    const float distanceFactor = 1.0f - Math::Clamp01(distance / safeRadius);
    const float facingFactor = Math::Clamp01(0.5f * (facingDot + 1.0f));
    const float baseWeight = std::max(0.0f, descriptor.BasePriority);
    return baseWeight * (0.25f + 0.55f * distanceFactor + 0.20f * facingFactor);
}

bool IsDestinationActiveState(PortalPreloadState state)
{
    return state == PortalPreloadState::Queued ||
           state == PortalPreloadState::Preparing ||
           state == PortalPreloadState::Ready;
}

} // namespace

bool IsValidPortalStateTransition(PortalPreloadState from, PortalPreloadState to)
{
    switch (from)
    {
    case PortalPreloadState::Idle:
        return to == PortalPreloadState::Queued || to == PortalPreloadState::Cancelled;
    case PortalPreloadState::Queued:
        return to == PortalPreloadState::Preparing ||
               to == PortalPreloadState::Cancelled ||
               to == PortalPreloadState::Failed ||
               to == PortalPreloadState::Idle;
    case PortalPreloadState::Preparing:
        return to == PortalPreloadState::Ready ||
               to == PortalPreloadState::Cancelled ||
               to == PortalPreloadState::Failed;
    case PortalPreloadState::Ready:
        return to == PortalPreloadState::Committed ||
               to == PortalPreloadState::Cancelled ||
               to == PortalPreloadState::Idle;
    case PortalPreloadState::Committed:
        return to == PortalPreloadState::Idle;
    case PortalPreloadState::Cancelled:
        return to == PortalPreloadState::Queued || to == PortalPreloadState::Idle;
    case PortalPreloadState::Failed:
        return to == PortalPreloadState::Idle;
    }
    return false;
}

PortalPreloader::PortalPreloader(PortalPreloaderConfig config)
    : m_Config(config)
{
}

void PortalPreloader::SetCallbacks(PortalPrepareStepCallback prepareStep,
                                   PortalReleaseCallback onRelease,
                                   PortalCommitCallback onCommit)
{
    m_PrepareStep = std::move(prepareStep);
    m_OnRelease = std::move(onRelease);
    m_OnCommit = std::move(onCommit);
}

void PortalPreloader::SetConfig(const PortalPreloaderConfig& config)
{
    m_Config = config;
    EnforceBudgets(false);
}

bool PortalPreloader::RegisterOrUpdatePortal(const PortalDescriptor& descriptor)
{
    if (descriptor.Id == kInvalidPortalId || descriptor.DestinationKey.empty())
    {
        return false;
    }

    std::string oldDestinationKey;
    auto existingIt = m_Portals.find(descriptor.Id);
    if (existingIt != m_Portals.end())
    {
        oldDestinationKey = existingIt->second.Descriptor.DestinationKey;
        existingIt->second.Descriptor = descriptor;
        existingIt->second.Descriptor.TotalStages = std::max(1u, descriptor.TotalStages);
        existingIt->second.Descriptor.EvictRadius =
            std::max(descriptor.EvictRadius, descriptor.PreloadRadius);
        existingIt->second.HoldCancelled = false;
    }
    else
    {
        PortalRecord record{};
        record.Descriptor = descriptor;
        record.Descriptor.TotalStages = std::max(1u, descriptor.TotalStages);
        record.Descriptor.EvictRadius =
            std::max(descriptor.EvictRadius, descriptor.PreloadRadius);
        m_Portals.emplace(descriptor.Id, std::move(record));
    }

    EnsureDestination(descriptor.DestinationKey,
                      descriptor.EstimatedMemoryBytes,
                      std::max(1u, descriptor.TotalStages));

    if (!oldDestinationKey.empty() && oldDestinationKey != descriptor.DestinationKey)
    {
        RecomputeDestinationAggregates();
        RemoveOrphanDestinationIfUnused(oldDestinationKey);
    }
    else
    {
        RecomputeDestinationAggregates();
    }

    if (m_HasViewerState)
    {
        UpdateViewer(m_ViewerPosition, m_ViewerForward);
    }
    return true;
}

bool PortalPreloader::RemovePortal(PortalId id)
{
    auto it = m_Portals.find(id);
    if (it == m_Portals.end())
    {
        return false;
    }

    const std::string destinationKey = it->second.Descriptor.DestinationKey;
    m_Portals.erase(it);
    RecomputeDestinationAggregates();
    RemoveOrphanDestinationIfUnused(destinationKey);
    return true;
}

void PortalPreloader::Clear()
{
    for (auto& [key, destination] : m_Destinations)
    {
        (void)key;
        if (destination.CancelFlag)
        {
            destination.CancelFlag->store(true, std::memory_order_release);
        }
        if (m_OnRelease &&
            (destination.State == PortalPreloadState::Ready ||
             destination.State == PortalPreloadState::Preparing ||
             destination.ActualMemoryBytes > 0u))
        {
            m_OnRelease(destination.Key, destination.Generation);
        }
    }

    m_Portals.clear();
    m_Destinations.clear();
    m_CurrentFrame = 0u;
    m_PeakMemoryBytes = 0u;
    m_TotalEvictions = 0u;
    m_TotalCommits = 0u;
    m_TotalZeroStallCommits = 0u;
    m_TotalStalledCommits = 0u;
    m_TotalStepsExecuted = 0u;
    m_LastTickSpentMs = 0.0;
    m_HasViewerState = false;
}

void PortalPreloader::UpdateViewer(const Mathematics::Vector3& viewerPosition,
                                   const Mathematics::Vector3& viewerForward)
{
    m_ViewerPosition = viewerPosition;
    m_ViewerForward = viewerForward.NormalizeOr(Mathematics::Vector3{0.0f, 0.0f, 1.0f});
    m_HasViewerState = true;

    for (auto& [id, portal] : m_Portals)
    {
        (void)id;
        const auto destIt = m_Destinations.find(portal.Descriptor.DestinationKey);
        const bool isHeldActive =
            destIt != m_Destinations.end() && IsDestinationActiveState(destIt->second.State);

        const Mathematics::Vector3 toPortal = portal.Descriptor.Position - m_ViewerPosition;
        const float distance = toPortal.Length();
        portal.Distance = distance;

        float facingDot = 1.0f;
        if (distance > kMinDistanceEpsilon)
        {
            const Mathematics::Vector3 dir = toPortal * (1.0f / distance);
            facingDot = Mathematics::Vector3::Dot(m_ViewerForward, dir);
        }
        portal.FacingDot = facingDot;

        const float activeRadius =
            isHeldActive ? std::max(portal.Descriptor.EvictRadius, portal.Descriptor.PreloadRadius)
                         : portal.Descriptor.PreloadRadius;
        portal.InRadius = distance <= activeRadius;

        const bool closeBypass =
            portal.Descriptor.BypassFacingWhenClose && distance <= portal.Descriptor.CloseOverrideRadius;
        portal.InFacingCone =
            !portal.Descriptor.RequireFacing || closeBypass || facingDot >= portal.Descriptor.FacingConeCosine;

        portal.Eligible =
            portal.Descriptor.Enabled && !portal.HoldCancelled && portal.InRadius && portal.InFacingCone;
        portal.PriorityScore = ComputePriorityScore(portal.Descriptor, distance, facingDot);

        if (portal.Eligible)
        {
            portal.LastEligibleFrame = m_CurrentFrame;
        }
    }

    RecomputeDestinationAggregates();

    // Queue newly eligible destinations and allow cancelled destinations to return to Idle once out of range.
    for (auto& [key, destination] : m_Destinations)
    {
        (void)key;
        if (destination.EligiblePortalCount > 0u)
        {
            if (destination.State == PortalPreloadState::Idle)
            {
                TransitionDestination(destination, PortalPreloadState::Queued);
            }
        }
        else if (destination.State == PortalPreloadState::Cancelled &&
                 destination.ReferencingPortalCount > 0u)
        {
            bool anyInRadius = false;
            for (const auto& [portalId, portal] : m_Portals)
            {
                (void)portalId;
                if (portal.Descriptor.DestinationKey == destination.Key &&
                    portal.Descriptor.Enabled && !portal.HoldCancelled && portal.InRadius)
                {
                    anyInRadius = true;
                    break;
                }
            }
            if (!anyInRadius)
            {
                ReleaseAndResetDestination(destination, PortalPreloadState::Idle);
            }
        }
    }

    UpdatePeakMemory();
    EnforceBudgets(false);
}

bool PortalPreloader::StepDestination(std::string_view destinationKey, double budgetMs)
{
    auto it = m_Destinations.find(std::string(destinationKey));
    if (it == m_Destinations.end())
    {
        return false;
    }

    DestinationRecord& destination = it->second;
    if (destination.State != PortalPreloadState::Queued &&
        destination.State != PortalPreloadState::Preparing)
    {
        return false;
    }

    double measuredMs = 0.0;
    const bool stepped = AdvanceDestinationStep(destination, std::max(0.0, budgetMs), measuredMs, nullptr);
    if (stepped)
    {
        m_LastTickSpentMs = measuredMs;
        UpdatePeakMemory();
        EnforceBudgets(false);
    }
    return stepped;
}

bool PortalPreloader::StepHighestPriority(double budgetMs)
{
    DestinationRecord* best = nullptr;
    for (auto& [key, destination] : m_Destinations)
    {
        (void)key;
        if (destination.State != PortalPreloadState::Queued &&
            destination.State != PortalPreloadState::Preparing)
        {
            continue;
        }
        if (destination.State == PortalPreloadState::Queued &&
            CountDestinationsInState(PortalPreloadState::Preparing) >= m_Config.MaxConcurrentPreparing)
        {
            continue;
        }

        if (!best)
        {
            best = &destination;
            continue;
        }

        const bool destCancel = destination.CancelRequested;
        const bool bestCancel = best->CancelRequested;
        if (destCancel != bestCancel)
        {
            if (destCancel)
            {
                best = &destination;
            }
            continue;
        }
        if (destination.BestPriorityScore != best->BestPriorityScore)
        {
            if (destination.BestPriorityScore > best->BestPriorityScore)
            {
                best = &destination;
            }
            continue;
        }
        if (destination.ClosestDistance != best->ClosestDistance)
        {
            if (destination.ClosestDistance < best->ClosestDistance)
            {
                best = &destination;
            }
            continue;
        }
        if (destination.Key < best->Key)
        {
            best = &destination;
        }
    }

    if (!best)
    {
        return false;
    }

    double measuredMs = 0.0;
    const bool stepped = AdvanceDestinationStep(*best, std::max(0.0, budgetMs), measuredMs, nullptr);
    if (stepped)
    {
        m_LastTickSpentMs = measuredMs;
        UpdatePeakMemory();
        EnforceBudgets(false);
    }
    return stepped;
}

PortalTickResult PortalPreloader::Tick(double budgetMs)
{
    PortalTickResult result{};
    const double clampedBudgetMs = std::max(0.0, budgetMs);
    ++m_CurrentFrame;

    if (m_HasViewerState)
    {
        RecomputeDestinationAggregates();
    }

    result.Evictions = EnforceBudgets(true);

    if (clampedBudgetMs <= 0.0)
    {
        m_LastTickSpentMs = 0.0;
        return result;
    }

    std::unordered_set<std::string> stalledZeroProgressKeys;

    while (true)
    {
        if (result.StepsExecuted > 0u && result.SpentMs >= clampedBudgetMs)
        {
            break;
        }

        const double remainingMs = std::max(0.0, clampedBudgetMs - result.SpentMs);
        if (result.StepsExecuted == 0u &&
            !m_Config.AllowSingleStepOverBudget &&
            m_Config.DefaultStepCostMs > remainingMs)
        {
            break;
        }

        const size_t activePreparing = CountDestinationsInState(PortalPreloadState::Preparing);

        DestinationRecord* chosen = nullptr;
        for (auto& [key, destination] : m_Destinations)
        {
            if (stalledZeroProgressKeys.contains(key))
            {
                continue;
            }

            const bool isPreparing = destination.State == PortalPreloadState::Preparing;
            const bool isQueued = destination.State == PortalPreloadState::Queued;
            if (!isPreparing && !isQueued)
            {
                continue;
            }
            if (isQueued && activePreparing >= m_Config.MaxConcurrentPreparing)
            {
                continue;
            }

            if (!chosen)
            {
                chosen = &destination;
                continue;
            }

            if (destination.CancelRequested != chosen->CancelRequested)
            {
                if (destination.CancelRequested)
                {
                    chosen = &destination;
                }
                continue;
            }
            if (isPreparing != (chosen->State == PortalPreloadState::Preparing))
            {
                if (isPreparing)
                {
                    chosen = &destination;
                }
                continue;
            }
            if (destination.BestPriorityScore != chosen->BestPriorityScore)
            {
                if (destination.BestPriorityScore > chosen->BestPriorityScore)
                {
                    chosen = &destination;
                }
                continue;
            }
            if (destination.ClosestDistance != chosen->ClosestDistance)
            {
                if (destination.ClosestDistance < chosen->ClosestDistance)
                {
                    chosen = &destination;
                }
                continue;
            }
            if (destination.Key < chosen->Key)
            {
                chosen = &destination;
            }
        }

        if (!chosen)
        {
            break;
        }

        const uint32_t stagesBefore = chosen->CompletedStages;
        const std::string chosenKey = chosen->Key;
        double measuredMs = 0.0;

        if (!AdvanceDestinationStep(*chosen, remainingMs, measuredMs, &result))
        {
            stalledZeroProgressKeys.insert(chosenKey);
            continue;
        }

        result.SpentMs += measuredMs;
        UpdatePeakMemory();

        if (chosen->State == PortalPreloadState::Preparing &&
            chosen->CompletedStages == stagesBefore &&
            measuredMs <= 0.0)
        {
            stalledZeroProgressKeys.insert(chosenKey);
        }

        if (chosen->State == PortalPreloadState::Ready ||
            chosen->State == PortalPreloadState::Cancelled ||
            chosen->State == PortalPreloadState::Failed)
        {
            result.Evictions += EnforceBudgets(false);
        }
    }

    m_LastTickSpentMs = result.SpentMs;
    return result;
}

bool PortalPreloader::RequestCancelPortal(PortalId id)
{
    auto it = m_Portals.find(id);
    if (it == m_Portals.end())
    {
        return false;
    }

    it->second.HoldCancelled = true;
    const std::string destinationKey = it->second.Descriptor.DestinationKey;
    RecomputeDestinationAggregates();

    auto destIt = m_Destinations.find(destinationKey);
    if (destIt != m_Destinations.end() && destIt->second.EligiblePortalCount == 0u)
    {
        RequestCancelDestination(destinationKey);
    }
    return true;
}

bool PortalPreloader::RequestCancelDestination(std::string_view destinationKey)
{
    auto it = m_Destinations.find(std::string(destinationKey));
    if (it == m_Destinations.end())
    {
        return false;
    }

    DestinationRecord& destination = it->second;
    switch (destination.State)
    {
    case PortalPreloadState::Idle:
        TransitionDestination(destination, PortalPreloadState::Cancelled);
        return true;

    case PortalPreloadState::Queued:
    case PortalPreloadState::Ready:
        ReleaseAndResetDestination(destination, PortalPreloadState::Cancelled);
        return true;

    case PortalPreloadState::Preparing:
        destination.CancelRequested = true;
        if (destination.CancelFlag)
        {
            destination.CancelFlag->store(true, std::memory_order_release);
        }
        return true;

    case PortalPreloadState::Committed:
    case PortalPreloadState::Cancelled:
    case PortalPreloadState::Failed:
        return false;
    }
    return false;
}

bool PortalPreloader::ResetDestination(std::string_view destinationKey)
{
    auto it = m_Destinations.find(std::string(destinationKey));
    if (it == m_Destinations.end())
    {
        return false;
    }

    DestinationRecord& destination = it->second;
    if (destination.State == PortalPreloadState::Preparing)
    {
        // Cooperative cancellation must finish before resetting an in-flight destination.
        return false;
    }

    if (destination.State == PortalPreloadState::Queued ||
        destination.State == PortalPreloadState::Ready)
    {
        ReleaseAndResetDestination(destination, PortalPreloadState::Idle);
    }
    else if (destination.State != PortalPreloadState::Idle)
    {
        destination.CompletedStages = 0u;
        destination.ActualMemoryBytes = 0u;
        destination.CancelRequested = false;
        destination.ErrorMessage.clear();
        if (destination.CancelFlag)
        {
            destination.CancelFlag->store(false, std::memory_order_release);
        }
        TransitionDestination(destination, PortalPreloadState::Idle);
    }
    else
    {
        destination.CompletedStages = 0u;
        destination.ActualMemoryBytes = 0u;
        destination.CancelRequested = false;
        destination.ErrorMessage.clear();
    }

    for (auto& [portalId, portal] : m_Portals)
    {
        (void)portalId;
        if (portal.Descriptor.DestinationKey == destination.Key)
        {
            portal.HoldCancelled = false;
        }
    }

    RecomputeDestinationAggregates();
    return true;
}

PortalCommitResult PortalPreloader::CommitPortal(PortalId id)
{
    PortalCommitResult commitResult{};
    commitResult.Id = id;

    auto portalIt = m_Portals.find(id);
    if (portalIt == m_Portals.end())
    {
        return commitResult;
    }

    auto destIt = m_Destinations.find(portalIt->second.Descriptor.DestinationKey);
    if (destIt == m_Destinations.end())
    {
        return commitResult;
    }

    DestinationRecord& destination = destIt->second;
    commitResult.DestinationKey = destination.Key;
    commitResult.State = destination.State;
    commitResult.Generation = destination.Generation;
    commitResult.MemoryBytes = destination.EffectiveMemoryBytes();

    ++m_TotalCommits;

    if (destination.State == PortalPreloadState::Ready && !destination.CancelRequested)
    {
        const uint64_t committedGeneration = destination.Generation;
        const std::string committedKey = destination.Key;
        TransitionDestination(destination, PortalPreloadState::Committed);
        destination.ActualMemoryBytes = 0u;

        commitResult.Success = true;
        commitResult.ZeroStall = true;
        commitResult.State = PortalPreloadState::Committed;
        ++m_TotalZeroStallCommits;

        if (m_OnCommit)
        {
            m_OnCommit(committedKey, committedGeneration);
        }
        return commitResult;
    }

    ++m_TotalStalledCommits;
    return commitResult;
}

std::optional<PortalStatusInfo> PortalPreloader::GetPortalInfo(PortalId id) const
{
    auto portalIt = m_Portals.find(id);
    if (portalIt == m_Portals.end())
    {
        return std::nullopt;
    }

    const PortalRecord& portal = portalIt->second;
    PortalStatusInfo info{};
    info.Id = portal.Descriptor.Id;
    info.DestinationKey = portal.Descriptor.DestinationKey;
    info.Distance = portal.Distance;
    info.FacingDot = portal.FacingDot;
    info.PriorityScore = portal.PriorityScore;
    info.InRadius = portal.InRadius;
    info.InFacingCone = portal.InFacingCone;
    info.Eligible = portal.Eligible;
    info.TotalStages = std::max(1u, portal.Descriptor.TotalStages);

    auto destIt = m_Destinations.find(portal.Descriptor.DestinationKey);
    if (destIt != m_Destinations.end())
    {
        const DestinationRecord& dest = destIt->second;
        info.State = dest.State;
        info.IsDeduplicated = dest.ReferencingPortalCount > 1u;
        info.CancelRequested = dest.CancelRequested;
        info.CompletedStages = dest.CompletedStages;
        info.TotalStages = std::max(1u, dest.TotalStages);
        info.Progress = dest.State == PortalPreloadState::Ready ||
                                dest.State == PortalPreloadState::Committed
                            ? 1.0f
                            : std::clamp(static_cast<float>(dest.CompletedStages) /
                                             static_cast<float>(info.TotalStages),
                                         0.0f, 1.0f);
        info.MemoryBytes = dest.EffectiveMemoryBytes();
        info.ErrorMessage = dest.ErrorMessage;
    }

    return info;
}

std::optional<DestinationStatusInfo> PortalPreloader::GetDestinationInfo(std::string_view destinationKey) const
{
    auto it = m_Destinations.find(std::string(destinationKey));
    if (it == m_Destinations.end())
    {
        return std::nullopt;
    }

    const DestinationRecord& dest = it->second;
    DestinationStatusInfo info{};
    info.DestinationKey = dest.Key;
    info.State = dest.State;
    info.Generation = dest.Generation;
    info.ReferencingPortalCount = dest.ReferencingPortalCount;
    info.EligiblePortalCount = dest.EligiblePortalCount;
    info.BestPriorityScore = dest.BestPriorityScore;
    info.ClosestDistance = dest.ClosestDistance;
    info.LastEligibleFrame = dest.LastEligibleFrame;
    info.CompletedStages = dest.CompletedStages;
    info.TotalStages = std::max(1u, dest.TotalStages);
    info.Progress = dest.State == PortalPreloadState::Ready ||
                            dest.State == PortalPreloadState::Committed
                        ? 1.0f
                        : std::clamp(static_cast<float>(dest.CompletedStages) /
                                         static_cast<float>(info.TotalStages),
                                     0.0f, 1.0f);
    info.MemoryBytes = dest.EffectiveMemoryBytes();
    info.CancelRequested = dest.CancelRequested;
    info.ErrorMessage = dest.ErrorMessage;
    return info;
}

std::optional<PortalId> PortalPreloader::FindBestReadyPortal() const
{
    const PortalRecord* best = nullptr;
    for (const auto& [id, portal] : m_Portals)
    {
        (void)id;
        auto destIt = m_Destinations.find(portal.Descriptor.DestinationKey);
        if (destIt == m_Destinations.end() || destIt->second.State != PortalPreloadState::Ready)
        {
            continue;
        }
        if (!best ||
            portal.PriorityScore > best->PriorityScore ||
            (portal.PriorityScore == best->PriorityScore && portal.Distance < best->Distance) ||
            (portal.PriorityScore == best->PriorityScore && portal.Distance == best->Distance &&
             portal.Descriptor.Id < best->Descriptor.Id))
        {
            best = &portal;
        }
    }

    if (!best)
    {
        return std::nullopt;
    }
    return best->Descriptor.Id;
}

PortalPreloaderStats PortalPreloader::GetStats() const
{
    PortalPreloaderStats stats{};
    stats.RegisteredPortals = m_Portals.size();
    stats.UniqueDestinations = m_Destinations.size();
    stats.PeakMemoryBytes = m_PeakMemoryBytes;
    stats.TotalEvictions = m_TotalEvictions;
    stats.TotalCommits = m_TotalCommits;
    stats.TotalZeroStallCommits = m_TotalZeroStallCommits;
    stats.TotalStalledCommits = m_TotalStalledCommits;
    stats.TotalStepsExecuted = m_TotalStepsExecuted;
    stats.LastTickSpentMs = m_LastTickSpentMs;

    for (const auto& [key, dest] : m_Destinations)
    {
        (void)key;
        if (dest.ReferencingPortalCount > 1u)
        {
            stats.TotalDeduplicatedPortals += (dest.ReferencingPortalCount - 1u);
        }

        switch (dest.State)
        {
        case PortalPreloadState::Idle:
            break;
        case PortalPreloadState::Queued:
            ++stats.QueuedCount;
            stats.ReservedMemoryBytes += dest.EffectiveMemoryBytes();
            break;
        case PortalPreloadState::Preparing:
            ++stats.PreparingCount;
            stats.ReservedMemoryBytes += dest.EffectiveMemoryBytes();
            break;
        case PortalPreloadState::Ready:
            ++stats.ReadyCount;
            stats.ReservedMemoryBytes += dest.EffectiveMemoryBytes();
            break;
        case PortalPreloadState::Committed:
            ++stats.CommittedCount;
            break;
        case PortalPreloadState::Cancelled:
            ++stats.CancelledCount;
            break;
        case PortalPreloadState::Failed:
            ++stats.FailedCount;
            break;
        }
    }

    return stats;
}

PortalPreloader::DestinationRecord& PortalPreloader::EnsureDestination(const std::string& destinationKey,
                                                                       uint64_t estimatedMemoryBytes,
                                                                       uint32_t totalStages)
{
    auto [it, inserted] = m_Destinations.emplace(destinationKey, DestinationRecord{});
    DestinationRecord& dest = it->second;
    if (inserted)
    {
        dest.Key = destinationKey;
        dest.EstimatedMemoryBytes = estimatedMemoryBytes;
        dest.TotalStages = std::max(1u, totalStages);
        dest.CancelFlag = std::make_shared<std::atomic<bool>>(false);
    }
    else
    {
        dest.EstimatedMemoryBytes = std::max(dest.EstimatedMemoryBytes, estimatedMemoryBytes);
        dest.TotalStages = std::max(dest.TotalStages, std::max(1u, totalStages));
    }
    return dest;
}

void PortalPreloader::RecomputeDestinationAggregates()
{
    for (auto& [key, dest] : m_Destinations)
    {
        (void)key;
        dest.ReferencingPortalCount = 0u;
        dest.EligiblePortalCount = 0u;
        dest.BestPriorityScore = -1.0f;
        dest.ClosestDistance = std::numeric_limits<float>::infinity();
        dest.BestPortalId = kInvalidPortalId;
    }

    for (const auto& [portalId, portal] : m_Portals)
    {
        (void)portalId;
        auto destIt = m_Destinations.find(portal.Descriptor.DestinationKey);
        if (destIt == m_Destinations.end())
        {
            continue;
        }

        DestinationRecord& dest = destIt->second;
        if (dest.ReferencingPortalCount == 0u)
        {
            dest.EstimatedMemoryBytes = 0u;
            dest.TotalStages = 1u;
        }
        ++dest.ReferencingPortalCount;
        dest.EstimatedMemoryBytes = std::max(dest.EstimatedMemoryBytes, portal.Descriptor.EstimatedMemoryBytes);
        dest.TotalStages = std::max(dest.TotalStages, std::max(1u, portal.Descriptor.TotalStages));

        if (portal.Distance < dest.ClosestDistance)
        {
            dest.ClosestDistance = portal.Distance;
        }

        if (portal.Eligible)
        {
            ++dest.EligiblePortalCount;
            dest.LastEligibleFrame = std::max(dest.LastEligibleFrame, portal.LastEligibleFrame);
            if (portal.PriorityScore > dest.BestPriorityScore ||
                (portal.PriorityScore == dest.BestPriorityScore &&
                 (dest.BestPortalId == kInvalidPortalId || portal.Descriptor.Id < dest.BestPortalId)))
            {
                dest.BestPriorityScore = portal.PriorityScore;
                dest.BestPortalId = portal.Descriptor.Id;
            }
        }
    }

    for (auto& [key, dest] : m_Destinations)
    {
        (void)key;
        if (!std::isfinite(dest.ClosestDistance))
        {
            dest.ClosestDistance = 0.0f;
        }
        if (dest.BestPriorityScore < 0.0f)
        {
            dest.BestPriorityScore = 0.0f;
        }
    }
}

void PortalPreloader::TransitionDestination(DestinationRecord& destination, PortalPreloadState target)
{
    if (destination.State == target)
    {
        return;
    }
    if (!IsValidPortalStateTransition(destination.State, target))
    {
        return;
    }
    destination.State = target;
}

void PortalPreloader::ReleaseAndResetDestination(DestinationRecord& destination, PortalPreloadState target)
{
    const bool hadPreparedState = destination.State == PortalPreloadState::Ready ||
                                  destination.State == PortalPreloadState::Preparing ||
                                  destination.CompletedStages > 0u ||
                                  destination.ActualMemoryBytes > 0u;
    const uint64_t releasedGeneration = destination.Generation;

    if (destination.CancelFlag)
    {
        destination.CancelFlag->store(true, std::memory_order_release);
    }

    destination.CompletedStages = 0u;
    destination.ActualMemoryBytes = 0u;
    destination.CancelRequested = false;
    destination.ErrorMessage.clear();
    TransitionDestination(destination, target);

    if (hadPreparedState && m_OnRelease)
    {
        m_OnRelease(destination.Key, releasedGeneration);
    }
}

bool PortalPreloader::AdvanceDestinationStep(DestinationRecord& destination,
                                             double budgetMs,
                                             double& outMeasuredMs,
                                             PortalTickResult* tickResult)
{
    outMeasuredMs = 0.0;

    if (destination.State == PortalPreloadState::Queued)
    {
        if (destination.CancelRequested)
        {
            ReleaseAndResetDestination(destination, PortalPreloadState::Cancelled);
            if (tickResult)
            {
                ++tickResult->DestinationsCancelled;
            }
            return true;
        }
        ++destination.Generation;
        destination.CompletedStages = 0u;
        destination.ActualMemoryBytes = 0u;
        destination.ErrorMessage.clear();
        if (!destination.CancelFlag)
        {
            destination.CancelFlag = std::make_shared<std::atomic<bool>>(false);
        }
        else
        {
            destination.CancelFlag->store(false, std::memory_order_release);
        }
        TransitionDestination(destination, PortalPreloadState::Preparing);
    }

    if (destination.State != PortalPreloadState::Preparing)
    {
        return false;
    }

    PortalPrepareContext context{};
    context.DestinationKey = destination.Key;
    context.StageIndex = destination.CompletedStages;
    context.TotalStages = std::max(1u, destination.TotalStages);
    context.BudgetMs = budgetMs;
    context.CancelRequested = destination.CancelFlag.get();
    context.Generation = destination.Generation;

    PortalStepResult stepResult{};
    const auto start = std::chrono::steady_clock::now();
    if (m_PrepareStep)
    {
        stepResult = m_PrepareStep(context);
    }
    else
    {
        if (destination.CancelRequested)
        {
            stepResult.Status = PortalStepStatus::Cancelled;
        }
        else
        {
            const uint32_t nextCompleted = std::min(context.TotalStages, destination.CompletedStages + 1u);
            stepResult.Status = (nextCompleted >= context.TotalStages) ? PortalStepStatus::Completed
                                                                       : PortalStepStatus::InProgress;
            stepResult.StagesCompleted = 1u;
            stepResult.MeasuredMs = m_Config.DefaultStepCostMs;
        }
    }
    const auto end = std::chrono::steady_clock::now();

    if (stepResult.MeasuredMs >= 0.0)
    {
        outMeasuredMs = stepResult.MeasuredMs;
    }
    else
    {
        outMeasuredMs = std::chrono::duration<double, std::milli>(end - start).count();
    }

    if (stepResult.MemoryBytesUsed > 0u)
    {
        destination.ActualMemoryBytes = stepResult.MemoryBytesUsed;
    }

    ++m_TotalStepsExecuted;
    if (tickResult)
    {
        ++tickResult->StepsExecuted;
    }

    if (destination.CancelRequested || stepResult.Status == PortalStepStatus::Cancelled)
    {
        ReleaseAndResetDestination(destination, PortalPreloadState::Cancelled);
        if (tickResult)
        {
            ++tickResult->DestinationsCancelled;
        }
        return true;
    }

    switch (stepResult.Status)
    {
    case PortalStepStatus::InProgress:
    {
        const uint32_t maxStages = std::max(1u, destination.TotalStages);
        const uint32_t next = destination.CompletedStages + stepResult.StagesCompleted;
        destination.CompletedStages = std::min(maxStages, next);
        return true;
    }
    case PortalStepStatus::Completed:
        destination.CompletedStages = std::max(1u, destination.TotalStages);
        TransitionDestination(destination, PortalPreloadState::Ready);
        if (tickResult)
        {
            ++tickResult->DestinationsCompleted;
        }
        return true;
    case PortalStepStatus::Failed:
    {
        std::string errorMessage = std::move(stepResult.ErrorMessage);
        ReleaseAndResetDestination(destination, PortalPreloadState::Failed);
        destination.ErrorMessage = std::move(errorMessage);
        if (tickResult)
        {
            ++tickResult->DestinationsFailed;
        }
        return true;
    }
    case PortalStepStatus::Cancelled:
        ReleaseAndResetDestination(destination, PortalPreloadState::Cancelled);
        if (tickResult)
        {
            ++tickResult->DestinationsCancelled;
        }
        return true;
    }

    return true;
}

uint32_t PortalPreloader::EnforceBudgets(bool advanceStaleCheck)
{
    uint32_t evicted = 0u;

    // 1. Drop queued destinations that are no longer eligible (left eviction radius or disabled).
    for (auto& [key, dest] : m_Destinations)
    {
        (void)key;
        if (dest.State == PortalPreloadState::Queued && dest.EligiblePortalCount == 0u)
        {
            ReleaseAndResetDestination(dest, PortalPreloadState::Idle);
            ++evicted;
            ++m_TotalEvictions;
        }
    }

    // 2. Evict stale Ready destinations that have remained ineligible past StaleEvictFrames.
    if (advanceStaleCheck && m_Config.StaleEvictFrames > 0u)
    {
        for (auto& [key, dest] : m_Destinations)
        {
            (void)key;
            if (dest.State == PortalPreloadState::Ready &&
                dest.EligiblePortalCount == 0u &&
                m_CurrentFrame >= dest.LastEligibleFrame &&
                (m_CurrentFrame - dest.LastEligibleFrame) >= m_Config.StaleEvictFrames)
            {
                ReleaseAndResetDestination(dest, PortalPreloadState::Idle);
                ++evicted;
                ++m_TotalEvictions;
            }
        }
    }

    auto pickWorstEvictable = [&](bool allowQueued, bool allowEligibleReady) -> DestinationRecord* {
        DestinationRecord* worst = nullptr;
        for (auto& [key, dest] : m_Destinations)
        {
            (void)key;
            const bool isReady = dest.State == PortalPreloadState::Ready;
            const bool isQueued = dest.State == PortalPreloadState::Queued;
            if (!isReady && !(allowQueued && isQueued))
            {
                continue;
            }
            if (isReady && !allowEligibleReady && dest.EligiblePortalCount > 0u)
            {
                continue;
            }

            if (!worst)
            {
                worst = &dest;
                continue;
            }

            // Prefer evicting ineligible before eligible.
            const bool destIneligible = dest.EligiblePortalCount == 0u;
            const bool worstIneligible = worst->EligiblePortalCount == 0u;
            if (destIneligible != worstIneligible)
            {
                if (destIneligible)
                {
                    worst = &dest;
                }
                continue;
            }
            // Prefer evicting older last-eligible frame.
            if (dest.LastEligibleFrame != worst->LastEligibleFrame)
            {
                if (dest.LastEligibleFrame < worst->LastEligibleFrame)
                {
                    worst = &dest;
                }
                continue;
            }
            // Prefer evicting lower priority.
            if (dest.BestPriorityScore != worst->BestPriorityScore)
            {
                if (dest.BestPriorityScore < worst->BestPriorityScore)
                {
                    worst = &dest;
                }
                continue;
            }
            // Prefer evicting farther distance.
            if (dest.ClosestDistance != worst->ClosestDistance)
            {
                if (dest.ClosestDistance > worst->ClosestDistance)
                {
                    worst = &dest;
                }
                continue;
            }
            // Deterministic tie-breaker.
            if (dest.Key > worst->Key)
            {
                worst = &dest;
            }
        }
        return worst;
    };

    // 3. Enforce maximum Ready destination count.
    while (CountDestinationsInState(PortalPreloadState::Ready) > m_Config.MaxReadyDestinations)
    {
        DestinationRecord* victim = pickWorstEvictable(false, true);
        if (!victim)
        {
            break;
        }
        ReleaseAndResetDestination(*victim, PortalPreloadState::Idle);
        ++evicted;
        ++m_TotalEvictions;
    }

    // 4. Enforce memory budget: ineligible Ready -> ineligible Queued -> eligible Ready -> cancel Preparing.
    while (ComputeReservedMemoryBytes() > m_Config.MemoryBudgetBytes)
    {
        DestinationRecord* victim = pickWorstEvictable(false, false);
        if (!victim)
        {
            victim = pickWorstEvictable(true, false);
        }
        if (!victim)
        {
            victim = pickWorstEvictable(false, true);
        }
        if (!victim)
        {
            victim = pickWorstEvictable(true, true);
        }
        if (victim)
        {
            ReleaseAndResetDestination(*victim, PortalPreloadState::Idle);
            ++evicted;
            ++m_TotalEvictions;
            continue;
        }

        // Only Preparing destinations remain over budget: request cooperative cancellation on the lowest priority one.
        DestinationRecord* cancelVictim = nullptr;
        for (auto& [key, dest] : m_Destinations)
        {
            (void)key;
            if (dest.State != PortalPreloadState::Preparing || dest.CancelRequested)
            {
                continue;
            }
            if (!cancelVictim ||
                (dest.EligiblePortalCount == 0u && cancelVictim->EligiblePortalCount > 0u) ||
                ((dest.EligiblePortalCount == 0u) == (cancelVictim->EligiblePortalCount == 0u) &&
                 dest.BestPriorityScore < cancelVictim->BestPriorityScore))
            {
                cancelVictim = &dest;
            }
        }
        if (cancelVictim)
        {
            cancelVictim->CancelRequested = true;
            if (cancelVictim->CancelFlag)
            {
                cancelVictim->CancelFlag->store(true, std::memory_order_release);
            }
        }
        break;
    }

    return evicted;
}

uint64_t PortalPreloader::ComputeReservedMemoryBytes() const
{
    uint64_t total = 0u;
    for (const auto& [key, dest] : m_Destinations)
    {
        (void)key;
        if (IsDestinationActiveState(dest.State))
        {
            total += dest.EffectiveMemoryBytes();
        }
    }
    return total;
}

size_t PortalPreloader::CountDestinationsInState(PortalPreloadState state) const
{
    size_t count = 0u;
    for (const auto& [key, dest] : m_Destinations)
    {
        (void)key;
        if (dest.State == state)
        {
            ++count;
        }
    }
    return count;
}

void PortalPreloader::UpdatePeakMemory()
{
    m_PeakMemoryBytes = std::max(m_PeakMemoryBytes, ComputeReservedMemoryBytes());
}

void PortalPreloader::RemoveOrphanDestinationIfUnused(const std::string& destinationKey)
{
    auto it = m_Destinations.find(destinationKey);
    if (it == m_Destinations.end())
    {
        return;
    }

    DestinationRecord& dest = it->second;
    if (dest.ReferencingPortalCount > 0u)
    {
        return;
    }

    if (dest.State == PortalPreloadState::Preparing)
    {
        dest.CancelRequested = true;
        if (dest.CancelFlag)
        {
            dest.CancelFlag->store(true, std::memory_order_release);
        }
        return;
    }

    if (dest.State == PortalPreloadState::Ready && m_OnRelease)
    {
        m_OnRelease(dest.Key, dest.Generation);
    }

    m_Destinations.erase(it);
}

} // namespace GameEngine::Loading
