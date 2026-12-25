#include "Networking/AuthorityHandoff.h"
#include "Networking/LockstepDriver.h"
#include "Networking/RewindableReplay.h"
#include "Networking/RollbackSession.h"
#include "Networking/SpectatorStream.h"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <cstring>
#include <deque>
#include <span>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::Networking;

namespace
{

// ── Deterministic 2-player toy simulation for rollback tests ─────────────────

struct ToyWorldState
{
    int32 Pos[2]{0, 0};
    int32 Vel[2]{0, 0};
    uint32 TickCounter = 0u;

    uint64 ComputeChecksum() const
    {
        const std::array<ComponentChecksum, 5> components{{
            {1u, static_cast<uint64>(static_cast<uint32>(Pos[0]))},
            {2u, static_cast<uint64>(static_cast<uint32>(Pos[1]))},
            {3u, static_cast<uint64>(static_cast<uint32>(Vel[0]))},
            {4u, static_cast<uint64>(static_cast<uint32>(Vel[1]))},
            {5u, static_cast<uint64>(TickCounter)},
        }};
        return RollbackSession::FoldComponentChecksums(components);
    }
};

class ToyRollbackSim final : public IRollbackCallbacks
{
  public:
    ToyWorldState State{};

    bool SaveState(uint32 tick, std::vector<uint8>& outBlob) override
    {
        (void)tick;
        outBlob.resize(sizeof(ToyWorldState));
        std::memcpy(outBlob.data(), &State, sizeof(ToyWorldState));
        return true;
    }

    bool LoadState(uint32 tick, std::span<const uint8> blob) override
    {
        (void)tick;
        if (blob.size() != sizeof(ToyWorldState))
        {
            return false;
        }
        std::memcpy(&State, blob.data(), sizeof(ToyWorldState));
        return true;
    }

    void AdvanceFrame(uint32 tick, std::span<const RollbackPeerInput> inputs) override
    {
        (void)tick;
        for (const RollbackPeerInput& input : inputs)
        {
            if (input.PeerId >= 2u)
            {
                continue;
            }
            const int32 action = static_cast<int32>(static_cast<int64>(input.Data.ToUint64()));
            State.Vel[input.PeerId] = State.Vel[input.PeerId] + action;
            State.Pos[input.PeerId] = State.Pos[input.PeerId] + State.Vel[input.PeerId];
        }
        ++State.TickCounter;
    }

    uint64 ComputeChecksum(uint32 tick) const override
    {
        (void)tick;
        return State.ComputeChecksum();
    }
};

RollbackInputData MakeAction(int32 action)
{
    return RollbackInputData::FromUint64(static_cast<uint64>(static_cast<int64>(action)));
}

struct DelayedPacket
{
    uint32 DeliverAtTick = 0u;
    uint32 SenderPeerId = 0u;
    uint32 InputTick = 0u;
    RollbackInputData Input{};
};

// ── Deterministic single-stream sim for rewindable replay tests ──────────────

struct ReplaySimState
{
    int64 Position = 0;
    int64 Velocity = 0;
    uint64 ChecksumSalt = 0x12345678ULL;
    std::array<uint8, 64> Padding{}; // Zero-filled compressible bytes.
};

class ToyReplaySim final : public IReplaySimulation
{
  public:
    ReplaySimState State{};

    bool SaveState(uint32 tick, std::vector<uint8>& outBlob) override
    {
        (void)tick;
        outBlob.resize(sizeof(ReplaySimState));
        std::memcpy(outBlob.data(), &State, sizeof(ReplaySimState));
        return true;
    }

    bool LoadState(uint32 tick, std::span<const uint8> blob) override
    {
        (void)tick;
        if (blob.size() != sizeof(ReplaySimState))
        {
            return false;
        }
        std::memcpy(&State, blob.data(), sizeof(ReplaySimState));
        return true;
    }

    void AdvanceFrame(uint32 tick, std::span<const uint8> inputPayload) override
    {
        int32 accel = 0;
        if (inputPayload.size() >= sizeof(int32))
        {
            std::memcpy(&accel, inputPayload.data(), sizeof(int32));
        }
        State.Velocity += static_cast<int64>(accel);
        State.Position += State.Velocity;
        State.ChecksumSalt ^= (static_cast<uint64>(tick + 1u) * 0x9e3779b97f4a7c15ULL);
    }

    uint64 ComputeChecksum(uint32 tick) const override
    {
        const std::array<ComponentChecksum, 4> components{{
            {10u, static_cast<uint64>(State.Position)},
            {11u, static_cast<uint64>(State.Velocity)},
            {12u, State.ChecksumSalt},
            {13u, static_cast<uint64>(tick)},
        }};
        return RollbackSession::FoldComponentChecksums(components);
    }
};

std::vector<uint8> EncodeAccel(int32 accel)
{
    std::vector<uint8> bytes(sizeof(int32));
    std::memcpy(bytes.data(), &accel, sizeof(int32));
    return bytes;
}

} // namespace

// ── RollbackSession Tests ────────────────────────────────────────────────────

TEST(RollbackSessionTests, TwoPeersConvergeUnderSimulatedLatencyAndMispredictions)
{
    ToyRollbackSim refSim;
    ToyRollbackSim sim0;
    ToyRollbackSim sim1;

    RollbackConfig cfg0{};
    cfg0.PeerIds = {0u, 1u};
    cfg0.LocalPeerId = 0u;
    cfg0.MaxPredictionFrames = 8u;
    cfg0.InputDelayFrames = 0u;

    RollbackConfig cfg1 = cfg0;
    cfg1.LocalPeerId = 1u;

    RollbackSession peer0;
    RollbackSession peer1;
    ASSERT_TRUE(peer0.Initialize(cfg0, &sim0));
    ASSERT_TRUE(peer1.Initialize(cfg1, &sim1));

    std::deque<DelayedPacket> inFlight;
    constexpr uint32 kTotalTicks = 48u;

    for (uint32 tick = 0u; tick < kTotalTicks; ++tick)
    {
        // Deliberately oscillate actions to induce frequent mispredictions.
        const int32 action0 = ((tick % 5u) == 0u) ? 2 : (((tick % 3u) == 0u) ? -1 : 1);
        const int32 action1 = ((tick % 4u) == 0u) ? -2 : (((tick % 2u) == 0u) ? 3 : 0);

        const RollbackInputData input0 = MakeAction(action0);
        const RollbackInputData input1 = MakeAction(action1);

        // Advance zero-latency reference simulation.
        const std::array<RollbackPeerInput, 2> refInputs{{
            {0u, true, input0},
            {1u, true, input1},
        }};
        refSim.AdvanceFrame(tick, refInputs);

        // Deliver packets whose simulated latency has elapsed (asymmetric 2-4 tick delay).
        for (auto it = inFlight.begin(); it != inFlight.end();)
        {
            if (it->DeliverAtTick <= tick)
            {
                if (it->SenderPeerId == 0u)
                {
                    ASSERT_TRUE(peer1.SubmitRemoteInput(0u, it->InputTick, it->Input));
                }
                else
                {
                    ASSERT_TRUE(peer0.SubmitRemoteInput(1u, it->InputTick, it->Input));
                }
                it = inFlight.erase(it);
            }
            else
            {
                ++it;
            }
        }

        const uint32 delay0To1 = 2u + (tick % 3u); // 2..4 ticks
        const uint32 delay1To0 = 1u + (tick % 4u); // 1..4 ticks
        inFlight.push_back({tick + delay0To1, 0u, tick, input0});
        inFlight.push_back({tick + delay1To0, 1u, tick, input1});

        ASSERT_TRUE(peer0.SetLocalInput(tick, input0));
        ASSERT_TRUE(peer1.SetLocalInput(tick, input1));

        ASSERT_EQ(peer0.AdvanceLocalFrame(), RollbackStepStatus::Advanced);
        ASSERT_EQ(peer1.AdvanceLocalFrame(), RollbackStepStatus::Advanced);

        peer0.RecordRemoteFrame(1u, peer1.GetCurrentTick());
        peer1.RecordRemoteFrame(0u, peer0.GetCurrentTick());
    }

    // Flush all remaining delayed packets and resolve final rollbacks.
    for (const DelayedPacket& pkt : inFlight)
    {
        if (pkt.SenderPeerId == 0u)
        {
            ASSERT_TRUE(peer1.SubmitRemoteInput(0u, pkt.InputTick, pkt.Input));
        }
        else
        {
            ASSERT_TRUE(peer0.SubmitRemoteInput(1u, pkt.InputTick, pkt.Input));
        }
    }

    ASSERT_EQ(peer0.ResolvePendingRollback(), RollbackStepStatus::Advanced);
    ASSERT_EQ(peer1.ResolvePendingRollback(), RollbackStepStatus::Advanced);

    EXPECT_GT(peer0.GetStats().RollbackCount, 0u);
    EXPECT_GT(peer1.GetStats().RollbackCount, 0u);
    EXPECT_EQ(sim0.State.Pos[0], refSim.State.Pos[0]);
    EXPECT_EQ(sim0.State.Pos[1], refSim.State.Pos[1]);
    EXPECT_EQ(sim0.State.Vel[0], refSim.State.Vel[0]);
    EXPECT_EQ(sim0.State.Vel[1], refSim.State.Vel[1]);
    EXPECT_EQ(sim1.State.Pos[0], refSim.State.Pos[0]);
    EXPECT_EQ(sim1.State.Pos[1], refSim.State.Pos[1]);
    EXPECT_EQ(sim1.State.Vel[0], refSim.State.Vel[0]);
    EXPECT_EQ(sim1.State.Vel[1], refSim.State.Vel[1]);
    EXPECT_EQ(sim0.ComputeChecksum(kTotalTicks), refSim.ComputeChecksum(kTotalTicks));
    EXPECT_EQ(sim1.ComputeChecksum(kTotalTicks), refSim.ComputeChecksum(kTotalTicks));

    // Confirm per-tick checksums agree across both peers.
    for (uint32 tick = 1u; tick <= kTotalTicks; ++tick)
    {
        uint64 checksum1 = 0u;
        ASSERT_TRUE(peer1.TryGetLocalChecksum(tick, checksum1));
        const DesyncCheckResult check = peer0.CheckPeerChecksum(1u, tick, checksum1);
        EXPECT_EQ(check.Status, DesyncStatus::Match);
    }
    EXPECT_FALSE(peer0.HasDesync());
}

TEST(RollbackSessionTests, PredictionWindowLimitAndFrameAdvantagePacing)
{
    ToyRollbackSim sim;
    RollbackConfig cfg{};
    cfg.PeerIds = {0u, 1u};
    cfg.LocalPeerId = 0u;
    cfg.MaxPredictionFrames = 4u;

    RollbackSession session;
    ASSERT_TRUE(session.Initialize(cfg, &sim));

    for (uint32 i = 0u; i < 4u; ++i)
    {
        ASSERT_TRUE(session.SetLocalInput(i, MakeAction(1)));
        ASSERT_EQ(session.AdvanceLocalFrame(), RollbackStepStatus::Advanced);
    }

    // 5th unconfirmed frame must stop at the prediction limit.
    ASSERT_TRUE(session.SetLocalInput(4u, MakeAction(1)));
    EXPECT_EQ(session.AdvanceLocalFrame(), RollbackStepStatus::PredictionLimitReached);

    // Remote peer lags behind at frame 0 -> local peer should be advised to wait.
    session.RecordRemoteFrame(1u, 0u);
    EXPECT_GT(session.GetFrameAdvantage(), 0);
    EXPECT_GT(session.GetRecommendedWaitFrames(), 0);

    // Submitting remote input for tick 0 advances confirmed frontier and allows stepping again.
    ASSERT_TRUE(session.SubmitRemoteInput(1u, 0u, MakeAction(0)));
    EXPECT_EQ(session.GetConfirmedFrontier(), 1u);
    EXPECT_EQ(session.AdvanceLocalFrame(), RollbackStepStatus::Advanced);
}

TEST(RollbackSessionTests, DesyncDetectionReportsFirstDivergentTickAndXorDiff)
{
    // Verify order-independence and non-cancellation for identical values with distinct IDs.
    const std::array<ComponentChecksum, 3> orderA{{
        {1u, 42u},
        {2u, 42u},
        {3u, 99u},
    }};
    const std::array<ComponentChecksum, 3> orderB{{
        {3u, 99u},
        {1u, 42u},
        {2u, 42u},
    }};
    const uint64 foldedA = RollbackSession::FoldComponentChecksums(orderA);
    const uint64 foldedB = RollbackSession::FoldComponentChecksums(orderB);
    EXPECT_EQ(foldedA, foldedB);

    const std::array<ComponentChecksum, 2> sameVals{{
        {1u, 0xCAFEBABEULL},
        {2u, 0xCAFEBABEULL},
    }};
    EXPECT_NE(RollbackSession::FoldComponentChecksums(sameVals), 0u);

    ToyRollbackSim sim;
    RollbackConfig cfg{};
    cfg.PeerIds = {0u, 1u};
    cfg.LocalPeerId = 0u;

    RollbackSession session;
    ASSERT_TRUE(session.Initialize(cfg, &sim));

    for (uint32 tick = 0u; tick < 6u; ++tick)
    {
        ASSERT_TRUE(session.SetLocalInput(tick, MakeAction(1)));
        ASSERT_TRUE(session.SubmitRemoteInput(1u, tick, MakeAction(1)));
        ASSERT_EQ(session.AdvanceLocalFrame(), RollbackStepStatus::Advanced);
    }

    uint64 localTick2 = 0u;
    uint64 localTick5 = 0u;
    uint64 localTick3 = 0u;
    ASSERT_TRUE(session.TryGetLocalChecksum(2u, localTick2));
    ASSERT_TRUE(session.TryGetLocalChecksum(3u, localTick3));
    ASSERT_TRUE(session.TryGetLocalChecksum(5u, localTick5));

    // Matching tick reports Match.
    const DesyncCheckResult match = session.CheckPeerChecksum(1u, 2u, localTick2);
    EXPECT_EQ(match.Status, DesyncStatus::Match);
    EXPECT_FALSE(match.HasFirstDivergentTick);

    // Diverge at tick 5 first, then report an earlier divergence at tick 3.
    const uint64 mask5 = 0x00FF00FFULL;
    const DesyncCheckResult mismatch5 = session.CheckPeerChecksum(1u, 5u, localTick5 ^ mask5);
    EXPECT_EQ(mismatch5.Status, DesyncStatus::Mismatch);
    EXPECT_EQ(mismatch5.XorDiff, mask5);
    EXPECT_TRUE(mismatch5.HasFirstDivergentTick);
    EXPECT_EQ(mismatch5.FirstDivergentTick, 5u);

    const uint64 mask3 = 0x10203040ULL;
    const DesyncCheckResult mismatch3 = session.CheckPeerChecksum(1u, 3u, localTick3 ^ mask3);
    EXPECT_EQ(mismatch3.Status, DesyncStatus::Mismatch);
    EXPECT_EQ(mismatch3.XorDiff, mask3);
    EXPECT_EQ(mismatch3.FirstDivergentTick, 3u);
    EXPECT_TRUE(session.HasDesync());
    EXPECT_EQ(session.GetFirstDivergentTick(), 3u);

    // Future tick not yet simulated reports Pending.
    const DesyncCheckResult pending = session.CheckPeerChecksum(1u, 20u, 0x1234ULL);
    EXPECT_EQ(pending.Status, DesyncStatus::Pending);
}

TEST(RollbackSessionTests, OutOfOrderRemoteInputDoesNotLeakFuturePrediction)
{
    ToyRollbackSim refSim;
    ToyRollbackSim testSim;

    RollbackConfig cfg{};
    cfg.PeerIds = {0u, 1u};
    cfg.LocalPeerId = 0u;
    cfg.MaxPredictionFrames = 8u;

    RollbackSession session;
    ASSERT_TRUE(session.Initialize(cfg, &testSim));

    // Confirm tick 0 = action 1, simulate ticks 0..2.
    ASSERT_TRUE(session.SetLocalInput(0u, MakeAction(0)));
    ASSERT_TRUE(session.SubmitRemoteInput(1u, 0u, MakeAction(1)));
    ASSERT_EQ(session.AdvanceLocalFrame(), RollbackStepStatus::Advanced);

    ASSERT_TRUE(session.SetLocalInput(1u, MakeAction(0)));
    ASSERT_EQ(session.AdvanceLocalFrame(), RollbackStepStatus::Advanced);

    ASSERT_TRUE(session.SetLocalInput(2u, MakeAction(0)));
    ASSERT_EQ(session.AdvanceLocalFrame(), RollbackStepStatus::Advanced);

    // Deliver tick 2 out-of-order BEFORE tick 1.
    ASSERT_TRUE(session.SubmitRemoteInput(1u, 2u, MakeAction(9)));
    ASSERT_TRUE(session.SubmitRemoteInput(1u, 1u, MakeAction(2)));
    ASSERT_EQ(session.ResolvePendingRollback(), RollbackStepStatus::Advanced);

    // Compare against ground truth (0:1, 1:2, 2:9).
    const std::array<int32, 3> remoteActions{1, 2, 9};
    for (uint32 tick = 0u; tick < 3u; ++tick)
    {
        const std::array<RollbackPeerInput, 2> refInputs{{
            {0u, true, MakeAction(0)},
            {1u, true, MakeAction(remoteActions[tick])},
        }};
        refSim.AdvanceFrame(tick, refInputs);
    }

    EXPECT_EQ(testSim.State.Pos[1], refSim.State.Pos[1]);
    EXPECT_EQ(testSim.State.Vel[1], refSim.State.Vel[1]);
    EXPECT_EQ(testSim.ComputeChecksum(3u), refSim.ComputeChecksum(3u));
}

TEST(RollbackSessionTests, NonZeroInputDelayConvergesAcrossPeers)
{
    ToyRollbackSim sim0;
    ToyRollbackSim sim1;

    RollbackConfig cfg0{};
    cfg0.PeerIds = {0u, 1u};
    cfg0.LocalPeerId = 0u;
    cfg0.MaxPredictionFrames = 8u;
    cfg0.InputDelayFrames = 2u;

    RollbackConfig cfg1 = cfg0;
    cfg1.LocalPeerId = 1u;

    RollbackSession peer0;
    RollbackSession peer1;
    ASSERT_TRUE(peer0.Initialize(cfg0, &sim0));
    ASSERT_TRUE(peer1.Initialize(cfg1, &sim1));

    for (uint32 tick = 0u; tick < 16u; ++tick)
    {
        const RollbackInputData in0 = MakeAction((tick % 2u == 0u) ? 1 : -1);
        const RollbackInputData in1 = MakeAction((tick % 3u == 0u) ? 2 : 0);

        ASSERT_TRUE(peer0.SetLocalInput(tick, in0));
        ASSERT_TRUE(peer1.SetLocalInput(tick, in1));

        // Deliver delayed inputs for tick + 2 with 1-tick lag.
        if (tick < 2u)
        {
            ASSERT_TRUE(peer1.SubmitRemoteInput(0u, tick, RollbackInputData{}));
            ASSERT_TRUE(peer0.SubmitRemoteInput(1u, tick, RollbackInputData{}));
        }
        ASSERT_TRUE(peer1.SubmitRemoteInput(0u, tick + 2u, in0));
        ASSERT_TRUE(peer0.SubmitRemoteInput(1u, tick + 2u, in1));

        ASSERT_EQ(peer0.AdvanceLocalFrame(), RollbackStepStatus::Advanced);
        ASSERT_EQ(peer1.AdvanceLocalFrame(), RollbackStepStatus::Advanced);
    }

    EXPECT_EQ(sim0.ComputeChecksum(16u), sim1.ComputeChecksum(16u));
    EXPECT_EQ(sim0.State.Pos[0], sim1.State.Pos[0]);
    EXPECT_EQ(sim0.State.Pos[1], sim1.State.Pos[1]);
}

// ── LockstepDriver Tests ─────────────────────────────────────────────────────

TEST(LockstepDriverTests, BarrierBlocksUntilAllPeersSubmitWithInputDelay)
{
    LockstepDriver driver;
    LockstepConfig cfg{};
    cfg.PeerIds = {10u, 20u, 30u};
    cfg.InputDelayTicks = 2u;
    cfg.StallThresholdSec = 0.2;
    cfg.PeerTimeoutSec = 1.0;
    cfg.SeedInitialDelayTicks = true;

    ASSERT_TRUE(driver.Initialize(cfg, 0.0));

    // Seeded initial delay ticks [0, 2) advance immediately.
    std::vector<LockstepPeerInput> frame;
    uint32 consumedTick = 999u;
    ASSERT_TRUE(driver.TryConsumeTick(frame, consumedTick, 0.01));
    EXPECT_EQ(consumedTick, 0u);
    ASSERT_EQ(frame.size(), 3u);
    EXPECT_EQ(frame[0].PeerId, 10u);
    EXPECT_EQ(frame[1].PeerId, 20u);
    EXPECT_EQ(frame[2].PeerId, 30u);

    ASSERT_TRUE(driver.TryConsumeTick(frame, consumedTick, 0.02));
    EXPECT_EQ(consumedTick, 1u);

    // Tick 2 now requires real inputs (submitted at localTick = 0 with InputDelayTicks = 2).
    EXPECT_FALSE(driver.CanAdvanceTick());
    EXPECT_FALSE(driver.TryConsumeTick(frame, consumedTick, 0.03));

    ASSERT_TRUE(driver.SubmitLocalInput(10u, 0u, LockstepInputData::FromUint64(101u), 0.05));
    ASSERT_TRUE(driver.SubmitLocalInput(20u, 0u, LockstepInputData::FromUint64(202u), 0.05));
    EXPECT_FALSE(driver.CanAdvanceTick());

    const std::vector<uint32> missing = driver.GetMissingPeersForCurrentTick();
    ASSERT_EQ(missing.size(), 1u);
    EXPECT_EQ(missing[0], 30u);

    // Wait past stall threshold -> stalled; not yet timed out.
    driver.UpdateTimers(0.30);
    EXPECT_TRUE(driver.IsStalled());
    EXPECT_EQ(driver.GetTotalStallCount(), 1u);
    EXPECT_EQ(driver.GetPeerStatus(30u, 0.30).State, LockstepPeerState::Stalled);

    // Heartbeats keep all waiting peers alive even while stalled at the barrier.
    ASSERT_TRUE(driver.RecordHeartbeat(10u, 0.80));
    ASSERT_TRUE(driver.RecordHeartbeat(20u, 0.80));
    ASSERT_TRUE(driver.RecordHeartbeat(30u, 0.80));
    driver.UpdateTimers(1.10);
    EXPECT_TRUE(driver.GetTimedOutPeers().empty());

    // Peers 10 and 20 keep heartbeating; peer 30 goes silent past PeerTimeoutSec (1.0s).
    ASSERT_TRUE(driver.RecordHeartbeat(10u, 1.50));
    ASSERT_TRUE(driver.RecordHeartbeat(20u, 1.50));
    driver.UpdateTimers(1.90);
    const std::vector<uint32> timedOut = driver.GetTimedOutPeers();
    ASSERT_EQ(timedOut.size(), 1u);
    EXPECT_EQ(timedOut[0], 30u);
    EXPECT_EQ(driver.GetPeerStatus(30u, 1.90).State, LockstepPeerState::TimedOut);

    // Submit missing input -> unblocks barrier and releases deterministic values.
    ASSERT_TRUE(driver.SubmitLocalInput(30u, 0u, LockstepInputData::FromUint64(303u), 2.00));
    EXPECT_TRUE(driver.CanAdvanceTick());
    EXPECT_FALSE(driver.IsStalled());

    ASSERT_TRUE(driver.TryConsumeTick(frame, consumedTick, 2.00));
    EXPECT_EQ(consumedTick, 2u);
    ASSERT_EQ(frame.size(), 3u);
    EXPECT_EQ(frame[0].Data.ToUint64(), 101u);
    EXPECT_EQ(frame[1].Data.ToUint64(), 202u);
    EXPECT_EQ(frame[2].Data.ToUint64(), 303u);

    // Disconnecting a peer allows the remaining peers to proceed past tick 3.
    ASSERT_TRUE(driver.SetPeerDisconnected(30u, true, 2.10));
    ASSERT_TRUE(driver.SubmitInputForTick(10u, 3u, LockstepInputData::FromUint64(11u), 2.10));
    ASSERT_TRUE(driver.SubmitInputForTick(20u, 3u, LockstepInputData::FromUint64(22u), 2.10));
    ASSERT_TRUE(driver.TryConsumeTick(frame, consumedTick, 2.10));
    EXPECT_EQ(consumedTick, 3u);
    EXPECT_EQ(frame.size(), 2u);
}

// ── SpectatorStream Tests ────────────────────────────────────────────────────

TEST(SpectatorStreamTests, LateJoinWithholdsInputsUntilBaselineAckAndUsesHysteresis)
{
    SpectatorStreamConfig cfg{};
    cfg.LowWatermarkTicks = 3u;
    cfg.TargetDelayTicks = 6u;
    cfg.HighWatermarkTicks = 12u;
    cfg.ResyncBacklogTicks = 20u;
    cfg.BaselineResendIntervalSec = 0.5;
    cfg.SpeedUpPlaybackScale = 1.25f;

    SpectatorStreamSender sender(cfg);
    SpectatorStreamReceiver receiver(cfg);

    const std::vector<uint8> baselineBlob{10u, 20u, 30u, 40u};
    ASSERT_TRUE(sender.BeginLateJoin(50u, 0xABCDULL, baselineBlob, 0.0));
    EXPECT_EQ(sender.GetState(), SpectatorState::AwaitingBaselineAck);

    // Inputs before baseline are discarded; inputs >= baseline are staged but withheld.
    EXPECT_TRUE(sender.PushConfirmedInput(49u, baselineBlob));
    EXPECT_TRUE(sender.PushConfirmedInput(50u, std::vector<uint8>{1u}));
    EXPECT_TRUE(sender.PushConfirmedInput(51u, std::vector<uint8>{2u}));
    EXPECT_EQ(sender.GetPendingInputCount(), 2u);

    SpectatorInputPacket inputPkt{};
    EXPECT_FALSE(sender.PollInputPacket(inputPkt));

    // Initial baseline poll succeeds; immediate second poll throttles until resend interval.
    SpectatorBaselinePacket basePkt{};
    ASSERT_TRUE(sender.PollBaselinePacket(basePkt, 0.0));
    EXPECT_EQ(basePkt.BaselineTick, 50u);
    EXPECT_FALSE(sender.PollBaselinePacket(basePkt, 0.1));
    ASSERT_TRUE(sender.PollBaselinePacket(basePkt, 0.6));
    EXPECT_EQ(sender.GetBaselineSendCount(), 2u);

    // Receiver accepts baseline; wrong ACK is rejected, matching ACK starts streaming.
    uint32 ackTick = 0u;
    ASSERT_TRUE(receiver.ReceiveBaseline(basePkt, ackTick));
    EXPECT_EQ(ackTick, 50u);
    EXPECT_FALSE(sender.AcknowledgeBaseline(49u));
    EXPECT_TRUE(sender.AcknowledgeBaseline(ackTick));
    EXPECT_EQ(sender.GetState(), SpectatorState::Streaming);

    // Now staged inputs stream starting at exact baseline tick 50.
    ASSERT_TRUE(sender.PollInputPacket(inputPkt));
    EXPECT_EQ(inputPkt.Tick, 50u);
    ASSERT_TRUE(receiver.PushInput(inputPkt));

    ASSERT_TRUE(sender.PollInputPacket(inputPkt));
    EXPECT_EQ(inputPkt.Tick, 51u);
    ASSERT_TRUE(receiver.PushInput(inputPkt));
    EXPECT_FALSE(sender.PollInputPacket(inputPkt));

    // Test hysteretic delay buffer transitions:
    // Backlog = 2 -> Hold.
    SpectatorBufferReport report = receiver.UpdateBufferReport();
    EXPECT_EQ(report.BacklogTicks, 2u);
    EXPECT_EQ(report.Recommendation, SpectatorCatchUpRecommendation::Hold);

    // Push ticks 52..54 (backlog = 5, in hysteresis band (3, 6)) -> stays Hold!
    for (uint32 tick = 52u; tick <= 54u; ++tick)
    {
        ASSERT_TRUE(receiver.PushInput({tick, {static_cast<uint8>(tick)}}));
    }
    report = receiver.UpdateBufferReport();
    EXPECT_EQ(report.BacklogTicks, 5u);
    EXPECT_EQ(report.Recommendation, SpectatorCatchUpRecommendation::Hold);
    EXPECT_TRUE(report.IsInHysteresisBand);

    // Push tick 55 (backlog = 6 == TargetDelay) -> transitions to Normal.
    ASSERT_TRUE(receiver.PushInput({55u, {55u}}));
    report = receiver.UpdateBufferReport();
    EXPECT_EQ(report.BacklogTicks, 6u);
    EXPECT_EQ(report.Recommendation, SpectatorCatchUpRecommendation::Normal);
    EXPECT_FLOAT_EQ(report.RecommendedPlaybackScale, 1.0f);

    // Push ticks 56..61 (backlog = 12 == HighWatermark) -> SpeedUp.
    for (uint32 tick = 56u; tick <= 61u; ++tick)
    {
        ASSERT_TRUE(receiver.PushInput({tick, {static_cast<uint8>(tick)}}));
    }
    report = receiver.UpdateBufferReport();
    EXPECT_EQ(report.BacklogTicks, 12u);
    EXPECT_EQ(report.Recommendation, SpectatorCatchUpRecommendation::SpeedUp);
    EXPECT_FLOAT_EQ(report.RecommendedPlaybackScale, 1.25f);

    // Consume 4 ticks (backlog = 8, in falling hysteresis band (6, 12)) -> stays SpeedUp!
    for (uint32 i = 0u; i < 4u; ++i)
    {
        ASSERT_TRUE(receiver.PopNextInput(inputPkt));
    }
    report = receiver.UpdateBufferReport();
    EXPECT_EQ(report.BacklogTicks, 8u);
    EXPECT_EQ(report.Recommendation, SpectatorCatchUpRecommendation::SpeedUp);
    EXPECT_TRUE(report.IsInHysteresisBand);

    // Consume 2 more ticks (backlog = 6 == TargetDelay) -> returns to Normal.
    ASSERT_TRUE(receiver.PopNextInput(inputPkt));
    ASSERT_TRUE(receiver.PopNextInput(inputPkt));
    report = receiver.UpdateBufferReport();
    EXPECT_EQ(report.BacklogTicks, 6u);
    EXPECT_EQ(report.Recommendation, SpectatorCatchUpRecommendation::Normal);

    // Push backlog to 20 -> triggers ResyncBaseline.
    for (uint32 tick = 62u; tick < 76u; ++tick)
    {
        ASSERT_TRUE(receiver.PushInput({tick, {static_cast<uint8>(tick)}}));
    }
    report = receiver.UpdateBufferReport();
    EXPECT_EQ(report.BacklogTicks, 20u);
    EXPECT_EQ(report.Recommendation, SpectatorCatchUpRecommendation::ResyncBaseline);
}

// ── RewindableReplay Tests ───────────────────────────────────────────────────

TEST(RewindableReplayTests, ByteRleCompressionRoundtripsAndShrinksRepetitiveData)
{
    std::vector<uint8> repetitive(256u, 0u);
    repetitive[0] = 42u;
    repetitive[1] = 43u;
    repetitive[128] = 99u;

    std::vector<uint8> encoded;
    std::vector<uint8> decoded;
    RewindableReplay::CompressCheckpoint(repetitive, encoded);
    EXPECT_LT(encoded.size(), repetitive.size());
    ASSERT_TRUE(RewindableReplay::DecompressCheckpoint(encoded, decoded));
    EXPECT_EQ(decoded, repetitive);

    // Non-compressible ascending data falls back safely to raw and roundtrips.
    std::vector<uint8> varied(64u);
    for (size_t i = 0u; i < varied.size(); ++i)
    {
        varied[i] = static_cast<uint8>(i * 3u + 1u);
    }
    RewindableReplay::CompressCheckpoint(varied, encoded);
    ASSERT_TRUE(RewindableReplay::DecompressCheckpoint(encoded, decoded));
    EXPECT_EQ(decoded, varied);

    // Truncated stream must fail cleanly.
    const std::vector<uint8> badEncoded{1u, 130u};
    EXPECT_FALSE(RewindableReplay::DecompressCheckpoint(badEncoded, decoded));
}

TEST(RewindableReplayTests, SeeksForwardAndBackwardWithBoundedIntermediateCache)
{
    RewindableReplayConfig cfg{};
    cfg.CheckpointIntervalTicks = 20u;
    cfg.MaxRetainedTicks = 0u;
    cfg.MaxCachedCheckpoints = 4u;
    cfg.CompressCheckpoints = true;

    RewindableReplay replay(cfg);
    ToyReplaySim captureSim;

    std::vector<uint8> initialBlob;
    ASSERT_TRUE(captureSim.SaveState(0u, initialBlob));
    ASSERT_TRUE(replay.RecordInitialState(0u, initialBlob));

    constexpr uint32 kTotalTicks = 100u;
    std::vector<uint64> expectedChecksums(kTotalTicks + 1u, 0u);
    expectedChecksums[0] = captureSim.ComputeChecksum(0u);

    for (uint32 tick = 0u; tick < kTotalTicks; ++tick)
    {
        const int32 accel = (static_cast<int32>(tick % 7u) - 3);
        ASSERT_TRUE(replay.CaptureStep(tick, EncodeAccel(accel), captureSim));
        expectedChecksums[tick + 1u] = captureSim.ComputeChecksum(tick + 1u);
    }

    const ReplayStats statsAfterCapture = replay.GetStats();
    EXPECT_EQ(statsAfterCapture.EarliestTick, 0u);
    EXPECT_EQ(statsAfterCapture.LatestTick, kTotalTicks);
    EXPECT_LT(statsAfterCapture.TotalStoredCheckpointBytes,
              statsAfterCapture.TotalRawCheckpointBytes);

    ToyReplaySim scrubSim;
    ReplaySeekResult result{};

    // Seek forward to tick 79 (restores base checkpoint at 60, caches intermediate points).
    ASSERT_TRUE(replay.SeekToTick(79u, scrubSim, &result));
    EXPECT_TRUE(result.Succeeded);
    EXPECT_EQ(result.RestoredCheckpointTick, 60u);
    EXPECT_EQ(result.ResimulatedTicks, 19u);
    EXPECT_FALSE(result.UsedCachedCheckpoint);
    EXPECT_EQ(result.StateChecksum, expectedChecksums[79]);

    // Reverse scrub to tick 78 -> hits intermediate cached checkpoint (> 60), bounded cost!
    ASSERT_TRUE(replay.SeekToTick(78u, scrubSim, &result));
    EXPECT_TRUE(result.Succeeded);
    EXPECT_TRUE(result.UsedCachedCheckpoint);
    EXPECT_GT(result.RestoredCheckpointTick, 60u);
    EXPECT_LT(result.ResimulatedTicks, 18u);
    EXPECT_EQ(result.StateChecksum, expectedChecksums[78]);

    // Scrub across many arbitrary ticks; cache must stay strictly bounded.
    const std::array<uint32, 8> targets{0u, 19u, 99u, 55u, 33u, 12u, 87u, 41u};
    for (uint32 target : targets)
    {
        ASSERT_TRUE(replay.SeekToTick(target, scrubSim, &result));
        EXPECT_EQ(result.StateChecksum, expectedChecksums[target]);
        EXPECT_LE(replay.GetStats().CachedCheckpointCount, cfg.MaxCachedCheckpoints);
    }
}

TEST(RewindableReplayTests, RollingRetentionWindowKeepsValidBaseCheckpoint)
{
    RewindableReplayConfig cfg{};
    cfg.CheckpointIntervalTicks = 10u;
    cfg.MaxRetainedTicks = 25u;
    cfg.MaxCachedCheckpoints = 4u;

    RewindableReplay replay(cfg);
    ToyReplaySim sim;

    std::vector<uint8> blob;
    ASSERT_TRUE(sim.SaveState(0u, blob));
    ASSERT_TRUE(replay.RecordInitialState(0u, blob));

    std::vector<uint64> expected(61u, 0u);
    expected[0] = sim.ComputeChecksum(0u);

    for (uint32 tick = 0u; tick < 60u; ++tick)
    {
        ASSERT_TRUE(replay.CaptureStep(tick, EncodeAccel(1), sim));
        expected[tick + 1u] = sim.ComputeChecksum(tick + 1u);
    }

    EXPECT_GT(replay.GetEarliestTick(), 0u);
    EXPECT_EQ(replay.GetLatestTick(), 60u);

    // Seeking before EarliestTick fails cleanly.
    EXPECT_FALSE(replay.SeekToTick(replay.GetEarliestTick() - 1u, sim));

    // Seeking to EarliestTick and LatestTick both match reference checksums exactly.
    ReplaySeekResult result{};
    ASSERT_TRUE(replay.SeekToTick(replay.GetEarliestTick(), sim, &result));
    EXPECT_EQ(result.StateChecksum, expected[replay.GetEarliestTick()]);

    ASSERT_TRUE(replay.SeekToTick(60u, sim, &result));
    EXPECT_EQ(result.StateChecksum, expected[60]);
}

// ── AuthorityHandoff Tests ───────────────────────────────────────────────────

TEST(AuthorityHandoffTests, ReserveCommitAbortTimeoutAndStaleEpochRejection)
{
    AuthorityHandoffManager manager(2.0);
    constexpr AuthorityBlockId kBlockA = 1001u;
    constexpr AuthorityBlockId kBlockB = 1002u;
    constexpr NodeId kNode1 = 1u;
    constexpr NodeId kNode2 = 2u;
    constexpr NodeId kNode3 = 3u;

    ASSERT_TRUE(manager.RegisterBlock(kBlockA, kNode1, 1u));
    ASSERT_TRUE(manager.RegisterBlock(kBlockB, kNode1, 1u));
    EXPECT_FALSE(manager.RegisterBlock(kBlockA, kNode2, 1u)); // Duplicate registration rejected.

    // Initial authoritative write succeeds for (Node1, epoch 1).
    HandoffError writeErr = HandoffError::None;
    EXPECT_TRUE(manager.AuthorizeWrite(kBlockA, kNode1, 1u, &writeErr));
    EXPECT_EQ(writeErr, HandoffError::None);

    // Reserve -> Commit transitions cleanly and increments epoch.
    const HandoffResult reserve1 = manager.Reserve(kBlockA, kNode1, kNode2, 10.0);
    ASSERT_TRUE(reserve1.Succeeded);
    EXPECT_EQ(reserve1.State, HandoffState::Reserved);
    EXPECT_EQ(reserve1.OwnerNode, kNode1);
    EXPECT_EQ(reserve1.Epoch, 1u);

    // Double reserve rejected while reservation is active.
    EXPECT_EQ(manager.Reserve(kBlockA, kNode1, kNode3, 10.1).Error, HandoffError::AlreadyReserved);

    const HandoffResult commit1 = manager.Commit(kBlockA, reserve1.ReservationId, 1u, 10.5);
    ASSERT_TRUE(commit1.Succeeded);
    EXPECT_EQ(commit1.State, HandoffState::Committed);
    EXPECT_EQ(commit1.OwnerNode, kNode2);
    EXPECT_EQ(commit1.Epoch, 2u);

    // Former owner's stale write (epoch 1) is rejected; new owner (epoch 2) succeeds.
    EXPECT_FALSE(manager.AuthorizeWrite(kBlockA, kNode1, 1u, &writeErr));
    EXPECT_EQ(writeErr, HandoffError::StaleEpoch);
    EXPECT_FALSE(manager.AuthorizeWrite(kBlockA, kNode2, 3u, &writeErr));
    EXPECT_EQ(writeErr, HandoffError::EpochMismatch);
    EXPECT_FALSE(manager.AuthorizeWrite(kBlockA, kNode1, 2u, &writeErr));
    EXPECT_EQ(writeErr, HandoffError::WrongOwner);
    EXPECT_TRUE(manager.AuthorizeWrite(kBlockA, kNode2, 2u, &writeErr));
    EXPECT_EQ(manager.GetRejectedWriteCount(), 3u);

    // Acknowledge returns Committed -> Idle.
    ASSERT_TRUE(manager.AcknowledgeSettled(kBlockA));
    ASSERT_NE(manager.FindBlock(kBlockA), nullptr);
    EXPECT_EQ(manager.FindBlock(kBlockA)->State, HandoffState::Idle);

    // Reserve -> Abort retains owner & epoch and rejects late commit with aborted reservation.
    const HandoffResult reserve2 = manager.Reserve(kBlockA, kNode2, kNode3, 20.0);
    ASSERT_TRUE(reserve2.Succeeded);
    const HandoffResult abort2 = manager.Abort(kBlockA, reserve2.ReservationId);
    ASSERT_TRUE(abort2.Succeeded);
    EXPECT_EQ(abort2.State, HandoffState::Aborted);
    EXPECT_EQ(abort2.OwnerNode, kNode2);
    EXPECT_EQ(abort2.Epoch, 2u);

    EXPECT_EQ(manager.Commit(kBlockA, reserve2.ReservationId, 2u, 20.2).Error,
              HandoffError::InvalidState);
    EXPECT_TRUE(manager.AuthorizeWrite(kBlockA, kNode2, 2u));

    // Timeout expiration aborts reservation automatically on Commit and via sweep.
    const HandoffResult reserveExpireCommit = manager.Reserve(kBlockA, kNode2, kNode3, 30.0, 1.0);
    ASSERT_TRUE(reserveExpireCommit.Succeeded);
    const HandoffResult expiredCommit =
        manager.Commit(kBlockA, reserveExpireCommit.ReservationId, 2u, 31.5);
    EXPECT_FALSE(expiredCommit.Succeeded);
    EXPECT_EQ(expiredCommit.Error, HandoffError::ReservationExpired);
    EXPECT_EQ(expiredCommit.State, HandoffState::Aborted);

    const HandoffResult reserveSweep = manager.Reserve(kBlockB, kNode1, kNode3, 40.0, 1.5);
    ASSERT_TRUE(reserveSweep.Succeeded);
    EXPECT_TRUE(manager.ExpireTimedOutReservations(41.0).empty());
    const std::vector<AuthorityBlockId> expired = manager.ExpireTimedOutReservations(42.0);
    ASSERT_EQ(expired.size(), 1u);
    EXPECT_EQ(expired[0], kBlockB);
    EXPECT_EQ(manager.FindBlock(kBlockB)->State, HandoffState::Aborted);
    EXPECT_EQ(manager.FindBlock(kBlockB)->LastAbortReason, HandoffError::ReservationExpired);
}
