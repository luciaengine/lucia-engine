#pragma once

// Clean-room C++20 implementation of background portal destination preloading.
// Design reference (concept only, no third-party code copied):
//   https://blueprintbin.com/portal-preloading

#include "Core/EngineAPI.h"
#include "Mathematics/Vector3.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace GameEngine::Loading
{

using PortalId = uint64_t;
inline constexpr PortalId kInvalidPortalId = 0u;

/// Lifecycle state for a portal destination preload operation.
enum class PortalPreloadState : uint8_t
{
    Idle = 0,
    Queued,
    Preparing,
    Ready,
    Committed,
    Cancelled,
    Failed
};

/// Result returned by a pluggable preparation stage step.
enum class PortalStepStatus : uint8_t
{
    InProgress = 0, // Stage still has remaining work; keep in Preparing.
    Completed,      // All preparation work finished; transition to Ready.
    Cancelled,      // Cooperative cancellation acknowledged; transition to Cancelled.
    Failed          // Unrecoverable preparation error; transition to Failed.
};

/// Authoring and gating parameters for a single registered portal.
struct PortalDescriptor
{
    PortalId Id = kInvalidPortalId;
    std::string DestinationKey;
    Mathematics::Vector3 Position{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 Normal{0.0f, 0.0f, 1.0f};
    float PreloadRadius = 30.0f;
    float EvictRadius = 45.0f;
    float FacingConeCosine = 0.0f;
    float BasePriority = 1.0f;
    uint64_t EstimatedMemoryBytes = 0u;
    uint32_t TotalStages = 1u;
    bool Enabled = true;
    bool RequireFacing = true;
    bool BypassFacingWhenClose = true;
    float CloseOverrideRadius = 5.0f;
};

/// Configuration controlling memory budgets, concurrency, and eviction.
struct PortalPreloaderConfig
{
    uint64_t MemoryBudgetBytes = 256ull * 1024ull * 1024ull;
    uint32_t MaxConcurrentPreparing = 2u;
    uint32_t MaxReadyDestinations = 4u;
    uint64_t StaleEvictFrames = 300u;
    double DefaultStepCostMs = 0.0;
    bool AllowSingleStepOverBudget = true;
};

/// Context passed into the pluggable preparation step runner.
struct PortalPrepareContext
{
    std::string_view DestinationKey;
    uint32_t StageIndex = 0u;
    uint32_t TotalStages = 1u;
    double BudgetMs = 0.0;
    const std::atomic<bool>* CancelRequested = nullptr;
    uint64_t Generation = 0u;
};

/// Outcome of one incremental preparation step.
struct PortalStepResult
{
    PortalStepStatus Status = PortalStepStatus::InProgress;
    uint32_t StagesCompleted = 1u;
    uint64_t MemoryBytesUsed = 0u;
    // If >= 0.0, charges this exact deterministic duration (ms). If < 0.0, uses wall clock elapsed time.
    double MeasuredMs = -1.0;
    std::string ErrorMessage;
};

using PortalPrepareStepCallback = std::function<PortalStepResult(const PortalPrepareContext& context)>;
using PortalReleaseCallback = std::function<void(std::string_view destinationKey, uint64_t generation)>;
using PortalCommitCallback = std::function<void(std::string_view destinationKey, uint64_t generation)>;

/// Read-only snapshot of a registered portal and its linked destination state.
struct PortalStatusInfo
{
    PortalId Id = kInvalidPortalId;
    std::string DestinationKey;
    PortalPreloadState State = PortalPreloadState::Idle;
    float Distance = 0.0f;
    float FacingDot = 0.0f;
    float PriorityScore = 0.0f;
    bool InRadius = false;
    bool InFacingCone = false;
    bool Eligible = false;
    bool IsDeduplicated = false;
    bool CancelRequested = false;
    float Progress = 0.0f;
    uint32_t CompletedStages = 0u;
    uint32_t TotalStages = 1u;
    uint64_t MemoryBytes = 0u;
    std::string ErrorMessage;
};

/// Read-only snapshot of a deduplicated destination entry.
struct DestinationStatusInfo
{
    std::string DestinationKey;
    PortalPreloadState State = PortalPreloadState::Idle;
    uint64_t Generation = 0u;
    size_t ReferencingPortalCount = 0u;
    size_t EligiblePortalCount = 0u;
    float BestPriorityScore = 0.0f;
    float ClosestDistance = 0.0f;
    uint64_t LastEligibleFrame = 0u;
    uint32_t CompletedStages = 0u;
    uint32_t TotalStages = 1u;
    float Progress = 0.0f;
    uint64_t MemoryBytes = 0u;
    bool CancelRequested = false;
    std::string ErrorMessage;
};

/// Result of attempting to commit a portal transition.
struct PortalCommitResult
{
    bool Success = false;
    bool ZeroStall = false;
    PortalId Id = kInvalidPortalId;
    std::string DestinationKey;
    PortalPreloadState State = PortalPreloadState::Idle;
    uint64_t Generation = 0u;
    uint64_t MemoryBytes = 0u;
};

/// Summary returned by a budgeted Tick call.
struct PortalTickResult
{
    uint32_t StepsExecuted = 0u;
    uint32_t DestinationsCompleted = 0u;
    uint32_t DestinationsCancelled = 0u;
    uint32_t DestinationsFailed = 0u;
    uint32_t Evictions = 0u;
    double SpentMs = 0.0;
};

/// Aggregate diagnostics for monitoring portal preload residency and activity.
struct PortalPreloaderStats
{
    size_t RegisteredPortals = 0u;
    size_t UniqueDestinations = 0u;
    size_t QueuedCount = 0u;
    size_t PreparingCount = 0u;
    size_t ReadyCount = 0u;
    size_t CommittedCount = 0u;
    size_t CancelledCount = 0u;
    size_t FailedCount = 0u;
    uint64_t ReservedMemoryBytes = 0u;
    uint64_t PeakMemoryBytes = 0u;
    uint64_t TotalEvictions = 0u;
    uint64_t TotalDeduplicatedPortals = 0u;
    uint64_t TotalCommits = 0u;
    uint64_t TotalZeroStallCommits = 0u;
    uint64_t TotalStalledCommits = 0u;
    uint64_t TotalStepsExecuted = 0u;
    double LastTickSpentMs = 0.0;
};

/// Validates explicit transitions of the portal preload state machine.
GE_API bool IsValidPortalStateTransition(PortalPreloadState from, PortalPreloadState to);

/// Manages background preloading of portal destination environments while keeping the active scene interactive.
/// Deterministic by design: owns no background threads and advances exclusively through Step*/Tick calls.
class PortalPreloader
{
  public:
    GE_API explicit PortalPreloader(PortalPreloaderConfig config = {});

    GE_API void SetCallbacks(PortalPrepareStepCallback prepareStep,
                             PortalReleaseCallback onRelease = {},
                             PortalCommitCallback onCommit = {});

    GE_API void SetConfig(const PortalPreloaderConfig& config);
    const PortalPreloaderConfig& GetConfig() const { return m_Config; }

    /// Registers or updates a portal descriptor. Returns false for kInvalidPortalId or empty DestinationKey.
    GE_API bool RegisterOrUpdatePortal(const PortalDescriptor& descriptor);

    /// Removes a portal by id. Unreferenced destinations are released/cancelled cleanly.
    GE_API bool RemovePortal(PortalId id);

    /// Removes all portals and releases all tracked destination states.
    GE_API void Clear();

    /// Re-evaluates distance, facing-cone gating, deduplicated destination priority, queuing, and eviction.
    GE_API void UpdateViewer(const Mathematics::Vector3& viewerPosition,
                             const Mathematics::Vector3& viewerForward);

    /// Executes one deterministic preparation step on the named destination if it is Queued or Preparing.
    GE_API bool StepDestination(std::string_view destinationKey, double budgetMs = 0.0);

    /// Executes one deterministic preparation step on the highest-priority runnable destination.
    GE_API bool StepHighestPriority(double budgetMs = 0.0);

    /// Advances the frame counter, enforces eviction budgets, and runs preparation steps within budgetMs.
    GE_API PortalTickResult Tick(double budgetMs);

    /// Cooperatively requests cancellation of a portal's preload hold.
    /// If no other portal keeps the destination active, the destination itself begins cooperative cancellation.
    GE_API bool RequestCancelPortal(PortalId id);

    /// Cooperatively requests cancellation of a destination directly.
    /// Queued and Ready entries transition immediately to Cancelled; Preparing sets CancelRequested until acknowledged.
    GE_API bool RequestCancelDestination(std::string_view destinationKey);

    /// Resets a Cancelled, Failed, Committed, or Idle destination back to Idle with zero progress.
    GE_API bool ResetDestination(std::string_view destinationKey);

    /// Performs an instant zero-stall handoff when the portal's destination is Ready.
    /// Never blocks when the destination is not Ready (reports ZeroStall = false and current state).
    GE_API PortalCommitResult CommitPortal(PortalId id);

    GE_API std::optional<PortalStatusInfo> GetPortalInfo(PortalId id) const;
    GE_API std::optional<DestinationStatusInfo> GetDestinationInfo(std::string_view destinationKey) const;
    GE_API std::optional<PortalId> FindBestReadyPortal() const;
    GE_API PortalPreloaderStats GetStats() const;

    uint64_t GetCurrentFrame() const { return m_CurrentFrame; }

  private:
    struct PortalRecord
    {
        PortalDescriptor Descriptor{};
        float Distance = 0.0f;
        float FacingDot = 0.0f;
        float PriorityScore = 0.0f;
        bool InRadius = false;
        bool InFacingCone = false;
        bool Eligible = false;
        bool HoldCancelled = false;
        uint64_t LastEligibleFrame = 0u;
    };

    struct DestinationRecord
    {
        std::string Key;
        PortalPreloadState State = PortalPreloadState::Idle;
        uint64_t Generation = 0u;
        uint32_t CompletedStages = 0u;
        uint32_t TotalStages = 1u;
        uint64_t EstimatedMemoryBytes = 0u;
        uint64_t ActualMemoryBytes = 0u;
        uint64_t LastEligibleFrame = 0u;
        size_t ReferencingPortalCount = 0u;
        size_t EligiblePortalCount = 0u;
        float BestPriorityScore = 0.0f;
        float ClosestDistance = 0.0f;
        PortalId BestPortalId = kInvalidPortalId;
        std::shared_ptr<std::atomic<bool>> CancelFlag;
        bool CancelRequested = false;
        std::string ErrorMessage;

        uint64_t EffectiveMemoryBytes() const
        {
            return ActualMemoryBytes > 0u ? ActualMemoryBytes : EstimatedMemoryBytes;
        }
    };

    DestinationRecord& EnsureDestination(const std::string& destinationKey,
                                         uint64_t estimatedMemoryBytes,
                                         uint32_t totalStages);
    void RecomputeDestinationAggregates();
    void TransitionDestination(DestinationRecord& destination, PortalPreloadState target);
    void ReleaseAndResetDestination(DestinationRecord& destination, PortalPreloadState target);
    bool AdvanceDestinationStep(DestinationRecord& destination, double budgetMs, double& outMeasuredMs,
                                PortalTickResult* tickResult);
    uint32_t EnforceBudgets(bool advanceStaleCheck);
    uint64_t ComputeReservedMemoryBytes() const;
    size_t CountDestinationsInState(PortalPreloadState state) const;
    void UpdatePeakMemory();
    void RemoveOrphanDestinationIfUnused(const std::string& destinationKey);

    PortalPreloaderConfig m_Config{};
    PortalPrepareStepCallback m_PrepareStep;
    PortalReleaseCallback m_OnRelease;
    PortalCommitCallback m_OnCommit;

    std::unordered_map<PortalId, PortalRecord> m_Portals;
    std::unordered_map<std::string, DestinationRecord> m_Destinations;

    Mathematics::Vector3 m_ViewerPosition{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 m_ViewerForward{0.0f, 0.0f, 1.0f};
    bool m_HasViewerState = false;

    uint64_t m_CurrentFrame = 0u;
    uint64_t m_PeakMemoryBytes = 0u;
    uint64_t m_TotalEvictions = 0u;
    uint64_t m_TotalCommits = 0u;
    uint64_t m_TotalZeroStallCommits = 0u;
    uint64_t m_TotalStalledCommits = 0u;
    uint64_t m_TotalStepsExecuted = 0u;
    double m_LastTickSpentMs = 0.0;
};

} // namespace GameEngine::Loading
