#include "Engine/Loading/PortalPreloader.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

using namespace GameEngine::Loading;
using GameEngine::Mathematics::Vector3;

namespace
{

PortalDescriptor MakePortal(PortalId id,
                            const std::string& destination,
                            const Vector3& position,
                            float preloadRadius = 30.0f,
                            float evictRadius = 45.0f,
                            uint64_t memoryBytes = 1024u,
                            uint32_t totalStages = 1u)
{
    PortalDescriptor desc{};
    desc.Id = id;
    desc.DestinationKey = destination;
    desc.Position = position;
    desc.PreloadRadius = preloadRadius;
    desc.EvictRadius = evictRadius;
    desc.FacingConeCosine = 0.5f; // 60-degree half-angle
    desc.BasePriority = 1.0f;
    desc.EstimatedMemoryBytes = memoryBytes;
    desc.TotalStages = totalStages;
    desc.Enabled = true;
    desc.RequireFacing = true;
    desc.BypassFacingWhenClose = true;
    desc.CloseOverrideRadius = 5.0f;
    return desc;
}

TEST(PortalPreloaderTests, StateMachineTransitionValidation)
{
    EXPECT_TRUE(IsValidPortalStateTransition(PortalPreloadState::Idle, PortalPreloadState::Queued));
    EXPECT_TRUE(IsValidPortalStateTransition(PortalPreloadState::Queued, PortalPreloadState::Preparing));
    EXPECT_TRUE(IsValidPortalStateTransition(PortalPreloadState::Preparing, PortalPreloadState::Ready));
    EXPECT_TRUE(IsValidPortalStateTransition(PortalPreloadState::Ready, PortalPreloadState::Committed));
    EXPECT_TRUE(IsValidPortalStateTransition(PortalPreloadState::Preparing, PortalPreloadState::Cancelled));
    EXPECT_TRUE(IsValidPortalStateTransition(PortalPreloadState::Preparing, PortalPreloadState::Failed));
    EXPECT_TRUE(IsValidPortalStateTransition(PortalPreloadState::Ready, PortalPreloadState::Idle));
    EXPECT_TRUE(IsValidPortalStateTransition(PortalPreloadState::Cancelled, PortalPreloadState::Queued));

    EXPECT_FALSE(IsValidPortalStateTransition(PortalPreloadState::Idle, PortalPreloadState::Committed));
    EXPECT_FALSE(IsValidPortalStateTransition(PortalPreloadState::Idle, PortalPreloadState::Ready));
    EXPECT_FALSE(IsValidPortalStateTransition(PortalPreloadState::Committed, PortalPreloadState::Ready));
    EXPECT_FALSE(IsValidPortalStateTransition(PortalPreloadState::Committed, PortalPreloadState::Preparing));
    EXPECT_FALSE(IsValidPortalStateTransition(PortalPreloadState::Failed, PortalPreloadState::Ready));
    EXPECT_FALSE(IsValidPortalStateTransition(PortalPreloadState::Failed, PortalPreloadState::Committed));
}

TEST(PortalPreloaderTests, RejectsInvalidPortalRegistrations)
{
    PortalPreloader preloader;

    PortalDescriptor invalidId = MakePortal(kInvalidPortalId, "Scenes/Hall.scene", Vector3{0.0f, 0.0f, 10.0f});
    EXPECT_FALSE(preloader.RegisterOrUpdatePortal(invalidId));

    PortalDescriptor emptyDest = MakePortal(1u, "", Vector3{0.0f, 0.0f, 10.0f});
    EXPECT_FALSE(preloader.RegisterOrUpdatePortal(emptyDest));

    PortalDescriptor valid = MakePortal(1u, "Scenes/Hall.scene", Vector3{0.0f, 0.0f, 10.0f});
    EXPECT_TRUE(preloader.RegisterOrUpdatePortal(valid));
    EXPECT_EQ(preloader.GetStats().RegisteredPortals, 1u);
    EXPECT_EQ(preloader.GetStats().UniqueDestinations, 1u);
}

TEST(PortalPreloaderTests, DistanceAndFacingConeGatingWithCloseOverrideAndHysteresis)
{
    PortalPreloader preloader;
    ASSERT_TRUE(preloader.RegisterOrUpdatePortal(
        MakePortal(1u, "Scenes/North.scene", Vector3{0.0f, 0.0f, 20.0f}, 30.0f, 45.0f)));

    // Looking south (away from portal) at 20m -> outside facing cone, stays Idle.
    preloader.UpdateViewer(Vector3{0.0f, 0.0f, 0.0f}, Vector3{0.0f, 0.0f, -1.0f});
    auto info = preloader.GetPortalInfo(1u);
    ASSERT_TRUE(info.has_value());
    EXPECT_TRUE(info->InRadius);
    EXPECT_FALSE(info->InFacingCone);
    EXPECT_FALSE(info->Eligible);
    EXPECT_EQ(info->State, PortalPreloadState::Idle);

    // Close override: looking away at 3m still becomes eligible and queues.
    preloader.UpdateViewer(Vector3{0.0f, 0.0f, 17.0f}, Vector3{0.0f, 0.0f, -1.0f});
    info = preloader.GetPortalInfo(1u);
    ASSERT_TRUE(info.has_value());
    EXPECT_TRUE(info->InFacingCone);
    EXPECT_TRUE(info->Eligible);
    EXPECT_EQ(info->State, PortalPreloadState::Queued);

    // Hysteresis: move back to 35m (between PreloadRadius=30 and EvictRadius=45) while facing portal -> stays Queued.
    preloader.UpdateViewer(Vector3{0.0f, 0.0f, -15.0f}, Vector3{0.0f, 0.0f, 1.0f});
    info = preloader.GetPortalInfo(1u);
    ASSERT_TRUE(info.has_value());
    EXPECT_TRUE(info->InRadius);
    EXPECT_EQ(info->State, PortalPreloadState::Queued);

    // Move beyond EvictRadius (50m) -> drops back to Idle.
    preloader.UpdateViewer(Vector3{0.0f, 0.0f, -30.0f}, Vector3{0.0f, 0.0f, 1.0f});
    info = preloader.GetPortalInfo(1u);
    ASSERT_TRUE(info.has_value());
    EXPECT_FALSE(info->InRadius);
    EXPECT_EQ(info->State, PortalPreloadState::Idle);
}

TEST(PortalPreloaderTests, PriorityOrderingSelectsCloserAndHigherWeightPortal)
{
    PortalPreloader preloader;
    PortalPreloaderConfig cfg{};
    cfg.MaxConcurrentPreparing = 1u;
    preloader.SetConfig(cfg);

    std::vector<std::string> steppedKeys;
    preloader.SetCallbacks([&](const PortalPrepareContext& ctx) {
        steppedKeys.emplace_back(ctx.DestinationKey);
        return PortalStepResult{PortalStepStatus::Completed, 1u, 1024u, 1.0, {}};
    });

    PortalDescriptor farPortal = MakePortal(1u, "Scenes/Far.scene", Vector3{0.0f, 0.0f, 25.0f});
    PortalDescriptor nearPortal = MakePortal(2u, "Scenes/Near.scene", Vector3{0.0f, 0.0f, 8.0f});
    PortalDescriptor weightedPortal = MakePortal(3u, "Scenes/Important.scene", Vector3{0.0f, 0.0f, 15.0f});
    weightedPortal.BasePriority = 3.0f;

    ASSERT_TRUE(preloader.RegisterOrUpdatePortal(farPortal));
    ASSERT_TRUE(preloader.RegisterOrUpdatePortal(nearPortal));
    ASSERT_TRUE(preloader.RegisterOrUpdatePortal(weightedPortal));

    preloader.UpdateViewer(Vector3{0.0f, 0.0f, 0.0f}, Vector3{0.0f, 0.0f, 1.0f});

    ASSERT_TRUE(preloader.StepHighestPriority());
    ASSERT_TRUE(preloader.StepHighestPriority());
    ASSERT_TRUE(preloader.StepHighestPriority());

    ASSERT_EQ(steppedKeys.size(), 3u);
    EXPECT_EQ(steppedKeys[0], "Scenes/Important.scene");
    EXPECT_EQ(steppedKeys[1], "Scenes/Near.scene");
    EXPECT_EQ(steppedKeys[2], "Scenes/Far.scene");
}

TEST(PortalPreloaderTests, DuplicateDestinationDeduplicationSharesSinglePreparationAndMemory)
{
    PortalPreloader preloader;
    int stepCalls = 0;
    preloader.SetCallbacks([&](const PortalPrepareContext&) {
        ++stepCalls;
        return PortalStepResult{PortalStepStatus::Completed, 1u, 4096u, 1.0, {}};
    });

    ASSERT_TRUE(preloader.RegisterOrUpdatePortal(
        MakePortal(10u, "Scenes/Courtyard.scene", Vector3{-2.0f, 0.0f, 12.0f}, 30.0f, 45.0f, 4096u)));
    ASSERT_TRUE(preloader.RegisterOrUpdatePortal(
        MakePortal(11u, "Scenes/Courtyard.scene", Vector3{2.0f, 0.0f, 10.0f}, 30.0f, 45.0f, 4096u)));

    preloader.UpdateViewer(Vector3{0.0f, 0.0f, 0.0f}, Vector3{0.0f, 0.0f, 1.0f});

    const PortalPreloaderStats statsBefore = preloader.GetStats();
    EXPECT_EQ(statsBefore.RegisteredPortals, 2u);
    EXPECT_EQ(statsBefore.UniqueDestinations, 1u);
    EXPECT_EQ(statsBefore.TotalDeduplicatedPortals, 1u);
    EXPECT_EQ(statsBefore.ReservedMemoryBytes, 4096u); // Counted once, not doubled.

    const auto infoA = preloader.GetPortalInfo(10u);
    const auto infoB = preloader.GetPortalInfo(11u);
    ASSERT_TRUE(infoA.has_value());
    ASSERT_TRUE(infoB.has_value());
    EXPECT_TRUE(infoA->IsDeduplicated);
    EXPECT_TRUE(infoB->IsDeduplicated);

    const PortalTickResult tick = preloader.Tick(5.0);
    EXPECT_EQ(tick.StepsExecuted, 1u);
    EXPECT_EQ(tick.DestinationsCompleted, 1u);
    EXPECT_EQ(stepCalls, 1);

    // Removing one portal keeps the shared Ready destination alive for the remaining portal.
    EXPECT_TRUE(preloader.RemovePortal(10u));
    const auto remaining = preloader.GetPortalInfo(11u);
    ASSERT_TRUE(remaining.has_value());
    EXPECT_EQ(remaining->State, PortalPreloadState::Ready);
    EXPECT_FALSE(remaining->IsDeduplicated);
}

TEST(PortalPreloaderTests, IncrementalStepRunnerAndBudgetedTick)
{
    PortalPreloader preloader;
    int stageInvocations = 0;
    preloader.SetCallbacks([&](const PortalPrepareContext& ctx) {
        ++stageInvocations;
        const bool done = (ctx.StageIndex + 1u) >= ctx.TotalStages;
        return PortalStepResult{
            done ? PortalStepStatus::Completed : PortalStepStatus::InProgress,
            1u,
            (ctx.StageIndex + 1u) * 1000u,
            2.0, // Deterministic 2ms per stage
            {}};
    });

    ASSERT_TRUE(preloader.RegisterOrUpdatePortal(
        MakePortal(1u, "Scenes/Tower.scene", Vector3{0.0f, 0.0f, 10.0f}, 30.0f, 45.0f, 3000u, 3u)));
    preloader.UpdateViewer(Vector3{0.0f, 0.0f, 0.0f}, Vector3{0.0f, 0.0f, 1.0f});

    // Budget 4.0ms executes exactly 2 stages (2.0ms + 2.0ms).
    const PortalTickResult tick1 = preloader.Tick(4.0);
    EXPECT_EQ(tick1.StepsExecuted, 2u);
    EXPECT_EQ(tick1.DestinationsCompleted, 0u);
    EXPECT_DOUBLE_EQ(tick1.SpentMs, 4.0);

    auto info = preloader.GetPortalInfo(1u);
    ASSERT_TRUE(info.has_value());
    EXPECT_EQ(info->State, PortalPreloadState::Preparing);
    EXPECT_EQ(info->CompletedStages, 2u);
    EXPECT_NEAR(info->Progress, 2.0f / 3.0f, 1e-5f);
    EXPECT_EQ(info->MemoryBytes, 2000u);

    // Next tick completes stage 3 and transitions to Ready.
    const PortalTickResult tick2 = preloader.Tick(4.0);
    EXPECT_EQ(tick2.StepsExecuted, 1u);
    EXPECT_EQ(tick2.DestinationsCompleted, 1u);
    EXPECT_DOUBLE_EQ(tick2.SpentMs, 2.0);
    EXPECT_EQ(stageInvocations, 3);

    info = preloader.GetPortalInfo(1u);
    ASSERT_TRUE(info.has_value());
    EXPECT_EQ(info->State, PortalPreloadState::Ready);
    EXPECT_FLOAT_EQ(info->Progress, 1.0f);
    EXPECT_EQ(info->MemoryBytes, 3000u);
}

TEST(PortalPreloaderTests, ZeroStallCommitHandoffAndNotReadyRejection)
{
    PortalPreloader preloader;
    int commitCallbacks = 0;
    std::string committedKey;
    preloader.SetCallbacks(
        [](const PortalPrepareContext& ctx) {
            return PortalStepResult{
                ctx.StageIndex == 0u ? PortalStepStatus::InProgress : PortalStepStatus::Completed,
                1u, 2048u, 1.0, {}};
        },
        {},
        [&](std::string_view key, uint64_t) {
            ++commitCallbacks;
            committedKey = std::string(key);
        });

    ASSERT_TRUE(preloader.RegisterOrUpdatePortal(
        MakePortal(7u, "Scenes/Vault.scene", Vector3{0.0f, 0.0f, 10.0f}, 30.0f, 45.0f, 2048u, 2u)));
    preloader.UpdateViewer(Vector3{0.0f, 0.0f, 0.0f}, Vector3{0.0f, 0.0f, 1.0f});

    ASSERT_TRUE(preloader.StepDestination("Scenes/Vault.scene"));
    const PortalCommitResult earlyCommit = preloader.CommitPortal(7u);
    EXPECT_FALSE(earlyCommit.Success);
    EXPECT_FALSE(earlyCommit.ZeroStall);
    EXPECT_EQ(earlyCommit.State, PortalPreloadState::Preparing);
    EXPECT_EQ(commitCallbacks, 0);

    ASSERT_TRUE(preloader.StepDestination("Scenes/Vault.scene"));
    const auto bestReady = preloader.FindBestReadyPortal();
    ASSERT_TRUE(bestReady.has_value());
    EXPECT_EQ(*bestReady, 7u);

    const PortalCommitResult readyCommit = preloader.CommitPortal(7u);
    EXPECT_TRUE(readyCommit.Success);
    EXPECT_TRUE(readyCommit.ZeroStall);
    EXPECT_EQ(readyCommit.State, PortalPreloadState::Committed);
    EXPECT_EQ(readyCommit.DestinationKey, "Scenes/Vault.scene");
    EXPECT_EQ(readyCommit.MemoryBytes, 2048u);
    EXPECT_EQ(commitCallbacks, 1);
    EXPECT_EQ(committedKey, "Scenes/Vault.scene");
    EXPECT_EQ(preloader.GetStats().ReservedMemoryBytes, 0u);
    EXPECT_EQ(preloader.GetStats().TotalZeroStallCommits, 1u);
    EXPECT_EQ(preloader.GetStats().TotalStalledCommits, 1u);
}

TEST(PortalPreloaderTests, CooperativeCancellationOnPreparingQueuedAndReady)
{
    PortalPreloader preloader;
    bool observedCancelFlag = false;
    int releaseCount = 0;

    preloader.SetCallbacks(
        [&](const PortalPrepareContext& ctx) {
            if (ctx.CancelRequested && ctx.CancelRequested->load())
            {
                observedCancelFlag = true;
            }
            // Even if callback reports Completed, pending cooperative cancel must win.
            return PortalStepResult{PortalStepStatus::Completed, 1u, 1024u, 1.0, {}};
        },
        [&](std::string_view, uint64_t) { ++releaseCount; });

    ASSERT_TRUE(preloader.RegisterOrUpdatePortal(
        MakePortal(1u, "Scenes/A.scene", Vector3{0.0f, 0.0f, 10.0f}, 30.0f, 45.0f, 1024u, 2u)));
    ASSERT_TRUE(preloader.RegisterOrUpdatePortal(
        MakePortal(2u, "Scenes/B.scene", Vector3{0.0f, 0.0f, 12.0f}, 30.0f, 45.0f, 1024u, 1u)));
    preloader.UpdateViewer(Vector3{0.0f, 0.0f, 0.0f}, Vector3{0.0f, 0.0f, 1.0f});

    // Cancel B while still Queued -> immediate Cancelled.
    ASSERT_TRUE(preloader.RequestCancelDestination("Scenes/B.scene"));
    auto infoB = preloader.GetDestinationInfo("Scenes/B.scene");
    ASSERT_TRUE(infoB.has_value());
    EXPECT_EQ(infoB->State, PortalPreloadState::Cancelled);

    // Move A into Preparing via multi-stage callback override.
    preloader.SetCallbacks(
        [&](const PortalPrepareContext& ctx) {
            if (ctx.CancelRequested && ctx.CancelRequested->load())
            {
                observedCancelFlag = true;
            }
            return PortalStepResult{
                ctx.StageIndex == 0u ? PortalStepStatus::InProgress : PortalStepStatus::Completed,
                1u, 1024u, 1.0, {}};
        },
        [&](std::string_view, uint64_t) { ++releaseCount; });

    ASSERT_TRUE(preloader.StepDestination("Scenes/A.scene"));
    ASSERT_TRUE(preloader.RequestCancelDestination("Scenes/A.scene"));
    auto infoA = preloader.GetDestinationInfo("Scenes/A.scene");
    ASSERT_TRUE(infoA.has_value());
    EXPECT_EQ(infoA->State, PortalPreloadState::Preparing);
    EXPECT_TRUE(infoA->CancelRequested);

    ASSERT_TRUE(preloader.StepDestination("Scenes/A.scene"));
    EXPECT_TRUE(observedCancelFlag);
    infoA = preloader.GetDestinationInfo("Scenes/A.scene");
    ASSERT_TRUE(infoA.has_value());
    EXPECT_EQ(infoA->State, PortalPreloadState::Cancelled);
    EXPECT_EQ(releaseCount, 1);
}

TEST(PortalPreloaderTests, FailureTransitionsAndExplicitReset)
{
    PortalPreloader preloader;
    preloader.SetCallbacks([](const PortalPrepareContext&) {
        return PortalStepResult{PortalStepStatus::Failed, 0u, 0u, 0.5, "Missing archive"};
    });

    ASSERT_TRUE(preloader.RegisterOrUpdatePortal(
        MakePortal(1u, "Scenes/Broken.scene", Vector3{0.0f, 0.0f, 10.0f})));
    preloader.UpdateViewer(Vector3{0.0f, 0.0f, 0.0f}, Vector3{0.0f, 0.0f, 1.0f});

    const PortalTickResult tick = preloader.Tick(5.0);
    EXPECT_EQ(tick.DestinationsFailed, 1u);

    auto info = preloader.GetDestinationInfo("Scenes/Broken.scene");
    ASSERT_TRUE(info.has_value());
    EXPECT_EQ(info->State, PortalPreloadState::Failed);
    EXPECT_EQ(info->ErrorMessage, "Missing archive");

    // Failed state does not auto-retry during UpdateViewer/Tick.
    preloader.UpdateViewer(Vector3{0.0f, 0.0f, 0.0f}, Vector3{0.0f, 0.0f, 1.0f});
    EXPECT_EQ(preloader.Tick(5.0).StepsExecuted, 0u);

    // Explicit reset returns destination to Idle so it can queue again.
    ASSERT_TRUE(preloader.ResetDestination("Scenes/Broken.scene"));
    info = preloader.GetDestinationInfo("Scenes/Broken.scene");
    ASSERT_TRUE(info.has_value());
    EXPECT_EQ(info->State, PortalPreloadState::Idle);
    EXPECT_TRUE(info->ErrorMessage.empty());
}

TEST(PortalPreloaderTests, EvictionUnderMemoryBudgetAndStaleFrameThreshold)
{
    PortalPreloaderConfig cfg{};
    cfg.MemoryBudgetBytes = 200u;
    cfg.MaxConcurrentPreparing = 2u;
    cfg.MaxReadyDestinations = 4u;
    cfg.StaleEvictFrames = 3u;

    PortalPreloader preloader(cfg);
    std::vector<std::string> released;
    preloader.SetCallbacks(
        [](const PortalPrepareContext&) {
            return PortalStepResult{PortalStepStatus::Completed, 1u, 100u, 1.0, {}};
        },
        [&](std::string_view key, uint64_t) { released.emplace_back(key); });

    ASSERT_TRUE(preloader.RegisterOrUpdatePortal(
        MakePortal(1u, "Scenes/One.scene", Vector3{0.0f, 0.0f, 10.0f}, 20.0f, 40.0f, 100u)));
    ASSERT_TRUE(preloader.RegisterOrUpdatePortal(
        MakePortal(2u, "Scenes/Two.scene", Vector3{0.0f, 0.0f, 15.0f}, 20.0f, 40.0f, 100u)));
    preloader.UpdateViewer(Vector3{0.0f, 0.0f, 0.0f}, Vector3{0.0f, 0.0f, 1.0f});

    EXPECT_EQ(preloader.Tick(5.0).DestinationsCompleted, 2u);
    EXPECT_EQ(preloader.GetStats().ReadyCount, 2u);
    EXPECT_EQ(preloader.GetStats().ReservedMemoryBytes, 200u);

    // Turn away from One while keeping Two eligible first, then add Three so eviction picks ineligible One.
    ASSERT_TRUE(preloader.RegisterOrUpdatePortal(
        MakePortal(1u, "Scenes/One.scene", Vector3{0.0f, 0.0f, -25.0f}, 20.0f, 40.0f, 100u)));
    preloader.UpdateViewer(Vector3{0.0f, 0.0f, 0.0f}, Vector3{0.0f, 0.0f, 1.0f});
    ASSERT_TRUE(preloader.RegisterOrUpdatePortal(
        MakePortal(3u, "Scenes/Three.scene", Vector3{0.0f, 0.0f, 8.0f}, 20.0f, 40.0f, 100u)));

    EXPECT_EQ(preloader.GetDestinationInfo("Scenes/One.scene")->State, PortalPreloadState::Idle);
    EXPECT_EQ(preloader.GetDestinationInfo("Scenes/Two.scene")->State, PortalPreloadState::Ready);
    EXPECT_GE(preloader.GetStats().TotalEvictions, 1u);
    ASSERT_FALSE(released.empty());
    EXPECT_EQ(released.front(), "Scenes/One.scene");

    // Complete Three, then turn completely away and tick past StaleEvictFrames to evict stale Ready entries.
    EXPECT_EQ(preloader.Tick(5.0).DestinationsCompleted, 1u);
    preloader.UpdateViewer(Vector3{0.0f, 0.0f, 0.0f}, Vector3{0.0f, 0.0f, -1.0f});
    for (int i = 0; i < 4; ++i)
    {
        preloader.Tick(1.0);
    }
    EXPECT_EQ(preloader.GetStats().ReadyCount, 0u);
    EXPECT_EQ(preloader.GetStats().ReservedMemoryBytes, 0u);
}

TEST(PortalPreloaderTests, ConcurrencyCapAndZeroProgressCallbackSafety)
{
    PortalPreloaderConfig cfg{};
    cfg.MaxConcurrentPreparing = 1u;
    PortalPreloader preloader(cfg);

    int calls = 0;
    preloader.SetCallbacks([&](const PortalPrepareContext&) {
        ++calls;
        // Returns InProgress with 0 stages completed and 0.0ms measured cost; Tick must not hang.
        return PortalStepResult{PortalStepStatus::InProgress, 0u, 100u, 0.0, {}};
    });

    ASSERT_TRUE(preloader.RegisterOrUpdatePortal(
        MakePortal(1u, "Scenes/First.scene", Vector3{0.0f, 0.0f, 5.0f})));
    ASSERT_TRUE(preloader.RegisterOrUpdatePortal(
        MakePortal(2u, "Scenes/Second.scene", Vector3{0.0f, 0.0f, 10.0f})));
    preloader.UpdateViewer(Vector3{0.0f, 0.0f, 0.0f}, Vector3{0.0f, 0.0f, 1.0f});

    const PortalTickResult tick = preloader.Tick(10.0);
    EXPECT_EQ(tick.StepsExecuted, 1u);
    EXPECT_EQ(calls, 1);
    EXPECT_EQ(preloader.GetStats().PreparingCount, 1u);
    EXPECT_EQ(preloader.GetStats().QueuedCount, 1u);
}

} // namespace
