#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/WorldBounds.h"
#include "Mathematics/WorldPosition.h"
#include "Mathematics/WorldRay.h"
#include "Networking/LagCompensation.h"
#include "Networking/NatTraversal.h"
#include "Networking/NetBitStream.h"
#include "Networking/NetworkSession.h"
#include "Networking/PredictionReconciliation.h"
#include "Networking/ReplicationGraph.h"
#include "Networking/ReplicationSchema.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::Networking;

namespace
{

float32 QuatAngleRad(const Mathematics::Quaternion& a, const Mathematics::Quaternion& b)
{
    const glm::quat& ga = a.Normalized().GetGLM();
    const glm::quat& gb = b.Normalized().GetGLM();
    const float32 dot = std::fabs(ga.w * gb.w + ga.x * gb.x + ga.y * gb.y + ga.z * gb.z);
    return 2.0f * std::acos(std::clamp(dot, 0.0f, 1.0f));
}

PredictedEntityState IntegrateToyMovement(const PredictedEntityState& prev,
                                          const SimInputFrame& input,
                                          float32 fixedDt)
{
    PredictedEntityState next = prev;
    next.Tick = input.Tick;
    next.LinearVelocity.x = input.MoveX * 10.0f;
    next.LinearVelocity.z = input.MoveY * 10.0f;
    next.Position = prev.Position + (next.LinearVelocity * fixedDt);
    next.Rotation = Mathematics::Quaternion::FromAxisAngle(
        Mathematics::Vector3(0.0f, 1.0f, 0.0f), input.AimYaw);
    return next;
}

} // namespace

// ── NetBitStream tests ───────────────────────────────────────────────────────

TEST(NetBitStreamTest, MixedBitWidthsVarIntsAndOverflowDetection)
{
    NetBitWriter writer;
    ASSERT_TRUE(writer.WriteBool(true));
    ASSERT_TRUE(writer.WriteBool(false));
    ASSERT_TRUE(writer.WriteBits(5ull, 3u));
    ASSERT_TRUE(writer.WriteBits(0x1ABCull, 13u));
    ASSERT_TRUE(writer.WriteBits(0xDEADBEEF12345678ull, 64u));
    ASSERT_TRUE(writer.WriteBits(7ull, 7u));
    ASSERT_TRUE(writer.WriteBits(0xCAFEBABEull, 32u));
    ASSERT_TRUE(writer.WriteVarUInt64(0ull));
    ASSERT_TRUE(writer.WriteVarUInt64(127ull));
    ASSERT_TRUE(writer.WriteVarUInt64(128ull));
    ASSERT_TRUE(writer.WriteVarUInt64(std::numeric_limits<uint64>::max()));
    ASSERT_TRUE(writer.WriteVarInt64(0));
    ASSERT_TRUE(writer.WriteVarInt64(-1));
    ASSERT_TRUE(writer.WriteVarInt64(1));
    ASSERT_TRUE(writer.WriteVarInt64(std::numeric_limits<int64>::min()));
    ASSERT_TRUE(writer.WriteVarInt64(std::numeric_limits<int64>::max()));
    ASSERT_TRUE(writer.IsOk());

    const std::vector<uint8> buffer = writer.TakeBuffer();
    NetBitReader reader(buffer);

    bool b0 = false;
    bool b1 = true;
    uint64 v3 = 0ull;
    uint64 v13 = 0ull;
    uint64 v64 = 0ull;
    uint64 v7 = 0ull;
    uint64 v32 = 0ull;
    ASSERT_TRUE(reader.ReadBool(b0));
    ASSERT_TRUE(reader.ReadBool(b1));
    ASSERT_TRUE(reader.ReadBits(3u, v3));
    ASSERT_TRUE(reader.ReadBits(13u, v13));
    ASSERT_TRUE(reader.ReadBits(64u, v64));
    ASSERT_TRUE(reader.ReadBits(7u, v7));
    ASSERT_TRUE(reader.ReadBits(32u, v32));
    EXPECT_TRUE(b0);
    EXPECT_FALSE(b1);
    EXPECT_EQ(v3, 5ull);
    EXPECT_EQ(v13, 0x1ABCull);
    EXPECT_EQ(v64, 0xDEADBEEF12345678ull);
    EXPECT_EQ(v7, 7ull);
    EXPECT_EQ(v32, 0xCAFEBABEull);

    uint64 u = 0ull;
    ASSERT_TRUE(reader.ReadVarUInt64(u));
    EXPECT_EQ(u, 0ull);
    ASSERT_TRUE(reader.ReadVarUInt64(u));
    EXPECT_EQ(u, 127ull);
    ASSERT_TRUE(reader.ReadVarUInt64(u));
    EXPECT_EQ(u, 128ull);
    ASSERT_TRUE(reader.ReadVarUInt64(u));
    EXPECT_EQ(u, std::numeric_limits<uint64>::max());

    int64 s = 0;
    ASSERT_TRUE(reader.ReadVarInt64(s));
    EXPECT_EQ(s, 0);
    ASSERT_TRUE(reader.ReadVarInt64(s));
    EXPECT_EQ(s, -1);
    ASSERT_TRUE(reader.ReadVarInt64(s));
    EXPECT_EQ(s, 1);
    ASSERT_TRUE(reader.ReadVarInt64(s));
    EXPECT_EQ(s, std::numeric_limits<int64>::min());
    ASSERT_TRUE(reader.ReadVarInt64(s));
    EXPECT_EQ(s, std::numeric_limits<int64>::max());

    uint64 extra = 0ull;
    EXPECT_FALSE(reader.ReadBits(8u, extra));
    EXPECT_TRUE(reader.HasOverflowed());
}

TEST(NetBitStreamTest, QuantizedFloatAndSmallestThreeQuaternion48)
{
    NetBitWriter writer;
    ASSERT_TRUE(writer.WriteQuantizedFloat(-12.5f, -10.0f, 10.0f, 12u)); // Clamped low
    ASSERT_TRUE(writer.WriteQuantizedFloat(25.0f, -10.0f, 10.0f, 12u));  // Clamped high
    ASSERT_TRUE(writer.WriteQuantizedFloat(3.25f, -10.0f, 10.0f, 16u));
    ASSERT_TRUE(writer.WriteQuantizedFloat(42.0f, 42.0f, 42.0f, 8u));    // Degenerate zero-span
    ASSERT_TRUE(writer.WriteQuantizedFloat(0.123456f, 0.0f, 1.0f, 32u));

    const std::array<Mathematics::Quaternion, 5> quats{
        Mathematics::Quaternion::Identity(),
        Mathematics::Quaternion::FromAxisAngle(Mathematics::Vector3(1.0f, 0.0f, 0.0f), 1.3f),
        Mathematics::Quaternion::FromAxisAngle(Mathematics::Vector3(0.0f, 1.0f, 0.0f), -2.4f),
        Mathematics::Quaternion::FromAxisAngle(
            Mathematics::Vector3(1.0f, 2.0f, -3.0f).Normalize(), 2.9f),
        Mathematics::Quaternion(-0.70710678f, 0.0f, 0.0f, -0.70710678f), // Negative hemisphere
    };
    const size_t bitsBeforeQuats = writer.BitCount();
    for (const Mathematics::Quaternion& q : quats)
        ASSERT_TRUE(writer.WriteQuaternion48(q));
    EXPECT_EQ(writer.BitCount() - bitsBeforeQuats, quats.size() * 48u);

    const std::vector<uint8> buffer = writer.TakeBuffer();
    NetBitReader reader(buffer);

    float32 f = 0.0f;
    ASSERT_TRUE(reader.ReadQuantizedFloat(-10.0f, 10.0f, 12u, f));
    EXPECT_FLOAT_EQ(f, -10.0f);
    ASSERT_TRUE(reader.ReadQuantizedFloat(-10.0f, 10.0f, 12u, f));
    EXPECT_FLOAT_EQ(f, 10.0f);
    ASSERT_TRUE(reader.ReadQuantizedFloat(-10.0f, 10.0f, 16u, f));
    EXPECT_NEAR(f, 3.25f, 5.0e-4f);
    ASSERT_TRUE(reader.ReadQuantizedFloat(42.0f, 42.0f, 8u, f));
    EXPECT_FLOAT_EQ(f, 42.0f);
    ASSERT_TRUE(reader.ReadQuantizedFloat(0.0f, 1.0f, 32u, f));
    EXPECT_NEAR(f, 0.123456f, 1.0e-6f);

    for (size_t i = 0u; i < quats.size(); ++i)
    {
        Mathematics::Quaternion decoded = Mathematics::Quaternion::Identity();
        ASSERT_TRUE(reader.ReadQuaternion48(decoded));
        if (i == 0u)
        {
            EXPECT_FLOAT_EQ(decoded.GetGLM().w, 1.0f);
            EXPECT_FLOAT_EQ(decoded.GetGLM().x, 0.0f);
            EXPECT_FLOAT_EQ(decoded.GetGLM().y, 0.0f);
            EXPECT_FLOAT_EQ(decoded.GetGLM().z, 0.0f);
        }
        EXPECT_LT(QuatAngleRad(quats[i], decoded), 1.5e-4f);
    }
}

TEST(NetBitStreamTest, WorldPositionSectorLocalPreservesPrecisionAtLargeCoordinates)
{
    const Mathematics::WorldPosition farBase{1.0e9, -2.5e8, 5.0e10};
    // Offset of 1.5 cm is completely erased by float32 truncation at 1e9 m.
    const Mathematics::WorldPosition farMoved{1.0e9 + 0.015, -2.5e8 - 0.025, 5.0e10 + 1024.5};
    ASSERT_EQ(static_cast<float32>(farBase.X), static_cast<float32>(farBase.X + 0.015));

    // Sector boundary crossing: 511.99 -> 512.01 (sector 0 -> sector 1).
    const Mathematics::WorldPosition seamA{511.99, 0.0, -511.99};
    const Mathematics::WorldPosition seamB{512.01, 0.0, -512.01};

    // Beyond int32 sector range (~2.2e12 m) triggers raw float64 fallback.
    const Mathematics::WorldPosition extreme{1.0e14, -3.0e14, 2.0e14};

    NetBitWriter writer;
    ASSERT_TRUE(writer.WriteWorldPosition(farBase));
    ASSERT_TRUE(writer.WriteWorldPositionDelta(farMoved, farBase, 32u));
    ASSERT_TRUE(writer.WriteWorldPosition(seamA));
    ASSERT_TRUE(writer.WriteWorldPositionDelta(seamB, seamA, 32u));
    ASSERT_TRUE(writer.WriteWorldPosition(extreme));
    ASSERT_TRUE(writer.WriteWorldPositionDelta(farBase, extreme, 32u));

    const std::vector<uint8> buffer = writer.TakeBuffer();
    NetBitReader reader(buffer);

    Mathematics::WorldPosition out{};
    ASSERT_TRUE(reader.ReadWorldPosition(out));
    EXPECT_NEAR(out.X, farBase.X, 1.0e-4);
    EXPECT_NEAR(out.Y, farBase.Y, 1.0e-4);
    EXPECT_NEAR(out.Z, farBase.Z, 1.0e-4);

    ASSERT_TRUE(reader.ReadWorldPositionDelta(out, 32u, out));
    EXPECT_NEAR(out.X, farMoved.X, 1.0e-4);
    EXPECT_NEAR(out.Y, farMoved.Y, 1.0e-4);
    EXPECT_NEAR(out.Z, farMoved.Z, 1.0e-4);
    EXPECT_NEAR(out.X - farBase.X, 0.015, 2.0e-4);

    Mathematics::WorldPosition outSeam{};
    ASSERT_TRUE(reader.ReadWorldPosition(outSeam));
    ASSERT_TRUE(reader.ReadWorldPositionDelta(outSeam, 32u, outSeam));
    EXPECT_NEAR(outSeam.X, seamB.X, 1.0e-4);
    EXPECT_NEAR(outSeam.Z, seamB.Z, 1.0e-4);

    Mathematics::WorldPosition outExtreme{};
    ASSERT_TRUE(reader.ReadWorldPosition(outExtreme));
    EXPECT_DOUBLE_EQ(outExtreme.X, extreme.X);
    EXPECT_DOUBLE_EQ(outExtreme.Y, extreme.Y);
    EXPECT_DOUBLE_EQ(outExtreme.Z, extreme.Z);

    ASSERT_TRUE(reader.ReadWorldPositionDelta(outExtreme, 32u, outExtreme));
    EXPECT_DOUBLE_EQ(outExtreme.X, farBase.X);
}

// ── ReplicationSchema tests ──────────────────────────────────────────────────

TEST(ReplicationSchemaTest, RegistryDirtyMaskAndCompactDeltaRoundTrip)
{
    NetSchemaRegistry registry;
    NetSchema schema{};
    schema.Name = "CharacterState";
    schema.Fields = {
        NetFieldDesc{HashNetIdentifier("IsAlive"), "IsAlive", NetFieldType::Bool},
        NetFieldDesc{HashNetIdentifier("Health"), "Health", NetFieldType::QuantizedFloat, 0.0f, 100.0f, 10u, 0u, 0.01f},
        NetFieldDesc{HashNetIdentifier("Position"), "Position", NetFieldType::WorldPosition, 0.0f, 0.0f, 32u, 0u, 1.0e-4f},
        NetFieldDesc{HashNetIdentifier("Rotation"), "Rotation", NetFieldType::Quaternion48},
        NetFieldDesc{HashNetIdentifier("Score"), "Score", NetFieldType::VarInt64},
        NetFieldDesc{HashNetIdentifier("TagBytes"), "TagBytes", NetFieldType::Bytes, 0.0f, 0.0f, 0u, 64u},
    };
    ASSERT_TRUE(registry.RegisterSchema(schema));
    // Duplicate registration must fail cleanly.
    EXPECT_FALSE(registry.RegisterSchema(schema));

    const NetSchema* registered = registry.FindSchema("CharacterState");
    ASSERT_NE(registered, nullptr);

    NetSchemaState serverState;
    serverState.Initialize(*registered);
    ASSERT_TRUE(serverState.SetBool(*registered, 0u, true));
    ASSERT_TRUE(serverState.SetFloat(*registered, 1u, 85.0f));
    ASSERT_TRUE(serverState.SetWorldPosition(*registered, 2u, Mathematics::WorldPosition{1.0e8, 12.5, -42.0}));
    const Mathematics::Quaternion rot =
        Mathematics::Quaternion::FromAxisAngle(Mathematics::Vector3(0.0f, 1.0f, 0.0f), 0.9f);
    ASSERT_TRUE(serverState.SetQuaternion(*registered, 3u, rot));
    ASSERT_TRUE(serverState.SetInt64(*registered, 4u, -9001));
    const std::array<uint8, 4> tag{1u, 2u, 3u, 4u};
    ASSERT_TRUE(serverState.SetBytes(*registered, 5u, tag));

    NetBitWriter fullWriter;
    ASSERT_TRUE(ReplicationSchemaCodec::WriteDelta(fullWriter, *registered, serverState, nullptr));
    const std::vector<uint8> fullPacket = fullWriter.TakeBuffer();

    NetSchemaState clientState;
    uint64 decodedMask = 0ull;
    NetBitReader fullReader(fullPacket);
    ASSERT_TRUE(ReplicationSchemaCodec::ReadDelta(fullReader, *registered, clientState, &decodedMask));
    EXPECT_EQ(decodedMask, registered->FullMask());

    // Now change ONLY Health (field 1) and verify delta packet omits every other field.
    NetSchemaState baseline = serverState;
    ASSERT_TRUE(serverState.SetFloat(*registered, 1u, 72.5f));
    NetBitWriter deltaWriter;
    ASSERT_TRUE(ReplicationSchemaCodec::WriteDelta(deltaWriter, *registered, serverState, &baseline));
    const std::vector<uint8> deltaPacket = deltaWriter.TakeBuffer();
    EXPECT_LT(deltaPacket.size(), fullPacket.size());

    NetBitReader deltaReader(deltaPacket);
    ASSERT_TRUE(ReplicationSchemaCodec::ReadDelta(deltaReader, *registered, clientState, &decodedMask));
    EXPECT_EQ(decodedMask, (1ull << 1u));

    bool alive = false;
    float32 health = 0.0f;
    Mathematics::WorldPosition pos{};
    Mathematics::Quaternion outRot{};
    int64 score = 0;
    std::span<const uint8> outTag;
    ASSERT_TRUE(clientState.TryGetBool(0u, alive));
    ASSERT_TRUE(clientState.TryGetFloat(1u, health));
    ASSERT_TRUE(clientState.TryGetWorldPosition(2u, pos));
    ASSERT_TRUE(clientState.TryGetQuaternion(3u, outRot));
    ASSERT_TRUE(clientState.TryGetInt64(4u, score));
    ASSERT_TRUE(clientState.TryGetBytes(5u, outTag));
    EXPECT_TRUE(alive);
    EXPECT_NEAR(health, 72.5f, 0.15f);
    EXPECT_NEAR(pos.X, 1.0e8, 1.0e-3);
    EXPECT_LT(QuatAngleRad(rot, outRot), 1.5e-4f);
    EXPECT_EQ(score, -9001);
    ASSERT_EQ(outTag.size(), tag.size());
    EXPECT_EQ(outTag[3], 4u);
}

// ── ReplicationGraph tests ───────────────────────────────────────────────────

TEST(ReplicationGraphTest, SpatialHashCullingDistanceTiersAndStarvationPrevention)
{
    ReplicationGraphConfig cfg{};
    cfg.CellSizeMeters = 50.0f;
    cfg.DefaultInterestRadius = 150.0f;
    cfg.EnableDistanceTiers = true;
    ReplicationGraph graph(cfg);

    // Scatter 300 distant entities far outside interest radius (beyond 1 km).
    for (uint64 i = 100u; i < 400u; ++i)
    {
        const float64 x = 2000.0 + static_cast<float64>(i - 100u) * 80.0;
        graph.UpsertEntity(ReplicationEntityNode{i, Mathematics::WorldPosition{x, 0.0, 0.0}, false, 128u});
    }

    // Add 3 local entities in different distance tiers plus 1 AlwaysRelevant distant entity.
    graph.UpsertEntity(ReplicationEntityNode{1u, Mathematics::WorldPosition{10.0, 0.0, 0.0}, false, 128u});
    graph.UpsertEntity(ReplicationEntityNode{2u, Mathematics::WorldPosition{50.0, 0.0, 0.0}, false, 128u});
    graph.UpsertEntity(ReplicationEntityNode{3u, Mathematics::WorldPosition{120.0, 0.0, 0.0}, false, 64u});
    graph.UpsertEntity(ReplicationEntityNode{4u, Mathematics::WorldPosition{50000.0, 0.0, 0.0}, true, 200u});

    constexpr uint32 kPeerId = 2u;
    graph.SetPeerOrigin(kPeerId, Mathematics::WorldPosition{0.0, 0.0, 0.0});

    ReplicationQueryResult result{};
    graph.QueryRelevantForPeer(kPeerId, 1u, -1.0f, result);
    EXPECT_EQ(result.Candidates.size(), 4u);
    EXPECT_LT(result.EntitiesScanned, 20u); // Did not scan 300 distant entities.

    // Mark all sent on tick 1.
    for (const ReplicationCandidate& c : result.Candidates)
        graph.MarkEntitySent(kPeerId, c.NetId, 1u);

    // Tick 2: only TickInterval=1 entities (1 and 4) are due; mid (2, interval=2) and far (3, interval=4) wait.
    graph.QueryRelevantForPeer(kPeerId, 2u, -1.0f, result);
    for (const ReplicationCandidate& c : result.Candidates)
    {
        if (c.NetId == 1u || c.NetId == 4u)
            EXPECT_TRUE(c.DueForUpdate) << "netId=" << c.NetId;
        else
            EXPECT_FALSE(c.DueForUpdate) << "netId=" << c.NetId;
    }

    // Starvation prevention: defer low-priority entity 3 across ticks while sending high-priority 1.
    graph.MarkEntitySent(kPeerId, 1u, 2u);
    graph.MarkEntitySent(kPeerId, 4u, 2u);
    bool entity3WonBudget = false;
    for (uint32 tick = 3u; tick <= 50u; ++tick)
    {
        graph.QueryRelevantForPeer(kPeerId, tick, -1.0f, result);
        std::vector<uint32> sizes(result.Candidates.size(), 100u);
        const std::vector<uint64> chosen = ReplicationGraph::SelectWithinBudget(result.Candidates, sizes, 100u);
        ASSERT_FALSE(chosen.empty());
        if (chosen[0] == 3u)
        {
            entity3WonBudget = true;
            break;
        }
        graph.MarkEntitySent(kPeerId, chosen[0], tick);
    }
    EXPECT_TRUE(entity3WonBudget);
}

TEST(NetworkSessionTest, LargeWorldPositionV2ReplicatesWithoutFloat32Truncation)
{
    NetworkSession host;
    NetworkSession client;

    NetworkSessionConfig hostCfg{};
    hostCfg.Role = NetworkRole::Host;
    hostCfg.Transport = NetworkTransportKind::Loopback;
    hostCfg.Port = 28940u;
    hostCfg.InterestRadius = 100.0f;
    ASSERT_TRUE(host.StartHost(hostCfg));

    NetworkSessionConfig clientCfg{};
    clientCfg.Role = NetworkRole::Client;
    clientCfg.Transport = NetworkTransportKind::Loopback;
    clientCfg.Port = 28940u;
    clientCfg.ConnectAddress = "loopback://127.0.0.1:28940";
    ASSERT_TRUE(client.Connect(clientCfg));

    for (int i = 0; i < 6; ++i)
    {
        host.StepNetworkTick();
        client.StepNetworkTick();
    }

    const uint32 peerId = client.LocalPeerId();
    const Mathematics::WorldPosition anchor{1.0e8, 0.0, -2.0e8};
    host.SetPeerInterestOriginWorld(peerId, anchor);

    ReplicatedEntityRecord rec{};
    rec.HasWorldPosition = true;
    rec.WorldPos = anchor + Mathematics::Vector3(1.0f, 2.0f, 3.0f);
    rec.Rotation = Mathematics::Quaternion::FromAxisAngle(Mathematics::Vector3(0.0f, 1.0f, 0.0f), 0.7f);
    const uint64 netId = host.RegisterReplicatedEntity(rec);

    for (int i = 0; i < 6; ++i)
    {
        host.StepNetworkTick();
        client.StepNetworkTick();
    }

    const ReplicatedEntityRecord* clientRec = client.FindEntity(netId);
    ASSERT_NE(clientRec, nullptr);
    EXPECT_TRUE(clientRec->HasWorldPosition);
    EXPECT_NEAR(clientRec->WorldPos.X, anchor.X + 1.0, 1.0e-3);
    EXPECT_LT(QuatAngleRad(rec.Rotation, clientRec->Rotation), 1.5e-4f);

    // Move by 2 cm (sub-float32 step at 1e8 m).
    rec.WorldPos = anchor + Mathematics::Vector3(1.02f, 2.0f, 3.0f);
    host.UpdateEntityState(netId, rec);
    for (int i = 0; i < 6; ++i)
    {
        host.StepNetworkTick();
        client.StepNetworkTick();
    }

    clientRec = client.FindEntity(netId);
    ASSERT_NE(clientRec, nullptr);
    EXPECT_NEAR(clientRec->WorldPos.X - anchor.X, 1.02, 1.0e-3);

    client.Stop();
    host.Stop();
}

// ── PredictionReconciliation tests ───────────────────────────────────────────

TEST(PredictionReconciliationTest, ReplaysUnackedInputsSmoothsAndPacksForRollback)
{
    PredictionReconcileConfig cfg{};
    cfg.HistoryCapacity = 64u;
    cfg.PositionErrorThreshold = 0.01f;
    cfg.SnapDistanceThreshold = 5.0f;
    cfg.SmoothingRate = 10.0f;
    PredictionReconciler reconciler(cfg);

    constexpr float32 kDt = 0.1f;
    PredictedEntityState state{};
    state.Tick = 0u;
    reconciler.RecordPredictedState(state);

    for (uint32 tick = 1u; tick <= 6u; ++tick)
    {
        SimInputFrame input{};
        input.Tick = tick;
        input.ButtonsMask = tick;
        input.MoveX = 1.0f;
        input.AimYaw = 0.1f * static_cast<float32>(tick);
        reconciler.PushInput(input);
        state = IntegrateToyMovement(state, input, kDt);
        reconciler.RecordPredictedState(state);
    }
    EXPECT_NEAR(state.Position.X, 6.0, 1.0e-4);

    // Server agrees at tick 3 -> no replay.
    PredictedEntityState matchingServer{};
    matchingServer.Tick = 3u;
    matchingServer.Position = Mathematics::WorldPosition{3.0, 0.0, 0.0};
    matchingServer.Rotation = Mathematics::Quaternion::FromAxisAngle(
        Mathematics::Vector3(0.0f, 1.0f, 0.0f), 0.3f);
    const ReconciliationResult noOp =
        reconciler.Reconcile(matchingServer, 6u, kDt, IntegrateToyMovement);
    EXPECT_FALSE(noOp.Reconciled);
    EXPECT_EQ(noOp.ReplayedTicks, 0u);

    // Server pushes entity back by 1.0 m at tick 4 -> replays ticks 5 and 6 to reach 5.0 m.
    PredictedEntityState correctedServer{};
    correctedServer.Tick = 4u;
    correctedServer.Position = Mathematics::WorldPosition{3.0, 0.0, 0.0};
    correctedServer.Rotation = Mathematics::Quaternion::FromAxisAngle(
        Mathematics::Vector3(0.0f, 1.0f, 0.0f), 0.4f);
    const ReconciliationResult corrected =
        reconciler.Reconcile(correctedServer, 6u, kDt, IntegrateToyMovement);
    EXPECT_TRUE(corrected.Reconciled);
    EXPECT_FALSE(corrected.Snapped);
    EXPECT_EQ(corrected.ReplayedTicks, 2u);
    EXPECT_NEAR(corrected.CorrectedState.Position.X, 5.0, 1.0e-4);
    EXPECT_TRUE(reconciler.HasPendingSmoothing());
    EXPECT_NEAR(reconciler.VisualPositionOffset().x, 1.0f, 1.0e-3f);

    // Smoothing decays smoothly toward zero.
    reconciler.UpdateSmoothing(0.1f);
    EXPECT_LT(reconciler.VisualPositionOffset().x, 1.0f);
    EXPECT_GT(reconciler.VisualPositionOffset().x, 0.1f);

    // Stale ack is ignored.
    const ReconciliationResult stale =
        reconciler.Reconcile(matchingServer, 6u, kDt, IntegrateToyMovement);
    EXPECT_FALSE(stale.Reconciled);

    // Large error snaps cleanly without visual offset.
    PredictedEntityState snapServer{};
    snapServer.Tick = 6u;
    snapServer.Position = Mathematics::WorldPosition{100.0, 0.0, 0.0};
    const ReconciliationResult snapped =
        reconciler.Reconcile(snapServer, 6u, kDt, IntegrateToyMovement);
    EXPECT_TRUE(snapped.Reconciled);
    EXPECT_TRUE(snapped.Snapped);
    EXPECT_FALSE(reconciler.HasPendingSmoothing());

    // RollbackSession input pack/unpack round-trip.
    SimInputFrame orig{};
    orig.ButtonsMask = 0x13579BDFu;
    orig.MoveX = -0.5f;
    orig.MoveY = 0.75f;
    orig.AimYaw = 1.25f;
    orig.AimPitch = -0.4f;
    const RollbackInputData packed = PredictionReconciler::PackInputToRollback(orig);
    SimInputFrame unpacked{};
    ASSERT_TRUE(PredictionReconciler::UnpackInputFromRollback(packed, unpacked));
    EXPECT_EQ(unpacked.ButtonsMask, orig.ButtonsMask);
    EXPECT_FLOAT_EQ(unpacked.MoveX, orig.MoveX);
    EXPECT_FLOAT_EQ(unpacked.MoveY, orig.MoveY);
    EXPECT_FLOAT_EQ(unpacked.AimYaw, orig.AimYaw);
    EXPECT_FLOAT_EQ(unpacked.AimPitch, orig.AimPitch);
}

// ── LagCompensation tests ────────────────────────────────────────────────────

TEST(LagCompensationTest, RewindInterpolatesBoundsAndRaycastsLargeWorldHitboxes)
{
    LagCompConfig cfg{};
    cfg.MaxRewindSeconds = 0.5;
    cfg.MaxFrames = 16u;
    LagCompensationHistory history(cfg);

    const Mathematics::WorldPosition base{1.0e8, 0.0, -1.0e8};
    HitboxVolume torso{};
    torso.HitboxId = 2u;
    torso.Shape = HitboxShapeType::Capsule;
    torso.Radius = 0.5f;
    torso.HalfHeight = 0.7f;
    torso.DamageMultiplier = 1.0f;

    HitboxVolume head{};
    head.HitboxId = 1u;
    head.Shape = HitboxShapeType::Sphere;
    head.LocalOffset = Mathematics::Vector3(0.0f, 1.3f, 0.0f);
    head.Radius = 0.25f;
    head.DamageMultiplier = 2.0f;

    HitboxVolume crate{};
    crate.HitboxId = 9u;
    crate.Shape = HitboxShapeType::Aabb;
    crate.HalfExtents = Mathematics::Vector3(1.0f, 1.0f, 1.0f);

    // Record 11 frames at 100 ms intervals (t = 0.0 .. 1.0 s).
    for (uint32 i = 0u; i <= 10u; ++i)
    {
        const float64 t = static_cast<float64>(i) * 0.1;
        EntityLagSnapshot player{};
        player.NetId = 7u;
        player.Position = base + Mathematics::Vector3(static_cast<float32>(i) * 2.0f, 0.0f, 0.0f);
        player.Rotation = Mathematics::Quaternion::Identity();
        player.Hitboxes = {torso, head};

        EntityLagSnapshot box{};
        box.NetId = 8u;
        box.Position = base + Mathematics::Vector3(0.0f, 0.0f, 6.0f);
        box.Rotation = Mathematics::Quaternion::FromAxisAngle(
            Mathematics::Vector3(0.0f, 1.0f, 0.0f), 0.78539816f);
        box.Hitboxes = {crate};

        const std::array<EntityLagSnapshot, 2> frameEntities{player, box};
        history.RecordFrame(t, i, frameEntities);
    }

    // Rewind to t = 0.75 s -> interpolated X = base.X + 15.0 m.
    EntityLagSnapshot rewound{};
    float64 rewoundTs = 0.0;
    bool wasClamped = false;
    ASSERT_TRUE(history.RewindEntityPose(7u, 0.75, rewound, &rewoundTs, &wasClamped));
    EXPECT_FALSE(wasClamped);
    EXPECT_NEAR(rewoundTs, 0.75, 1.0e-6);
    EXPECT_NEAR(rewound.Position.X - base.X, 15.0, 1.0e-3);

    Mathematics::WorldBounds bounds{};
    ASSERT_TRUE(history.RewindEntityBounds(7u, 0.75, bounds));
    EXPECT_LT(bounds.Min.X - base.X, 14.51);
    EXPECT_GT(bounds.Max.X - base.X, 15.49);
    EXPECT_GT(bounds.Max.Y - base.Y, 1.54);

    // Raycast headshot at rewound t = 0.75 s (player is at x = 15 m, head center y = 1.3 m).
    const Mathematics::WorldRay headRay{
        base + Mathematics::Vector3(15.0f, 1.3f, -5.0f),
        Mathematics::Vector3(0.0f, 0.0f, 1.0f),
    };
    const LagCompHitResult headHit = history.RewindAndRaycast(headRay, 20.0f, 0.75);
    ASSERT_TRUE(headHit.Hit);
    EXPECT_EQ(headHit.NetId, 7u);
    EXPECT_EQ(headHit.HitboxId, 1u);
    EXPECT_FLOAT_EQ(headHit.DamageMultiplier, 2.0f);
    EXPECT_NEAR(headHit.Distance, 4.75f, 1.0e-3f);

    // Raycast capsule body at t = 0.75 s.
    const Mathematics::WorldRay bodyRay{
        base + Mathematics::Vector3(15.0f, 0.2f, -5.0f),
        Mathematics::Vector3(0.0f, 0.0f, 1.0f),
    };
    const LagCompHitResult bodyHit = history.RewindAndRaycast(bodyRay, 20.0f, 0.75);
    ASSERT_TRUE(bodyHit.Hit);
    EXPECT_EQ(bodyHit.NetId, 7u);
    EXPECT_EQ(bodyHit.HitboxId, 2u);
    EXPECT_NEAR(bodyHit.Distance, 4.5f, 1.0e-3f);

    // Ignore filter skips player 7.
    EXPECT_FALSE(history.RewindAndRaycast(bodyRay, 20.0f, 0.75, 7u).Hit);

    // Rotated AABB raycast along -Z into crate centered at (0, 0, 6).
    const Mathematics::WorldRay crateRay{
        base + Mathematics::Vector3(0.0f, 0.0f, 0.0f),
        Mathematics::Vector3(0.0f, 0.0f, 1.0f),
    };
    const LagCompHitResult crateHit = history.RewindAndRaycast(crateRay, 20.0f, 0.75, 0ull, 8u);
    ASSERT_TRUE(crateHit.Hit);
    EXPECT_EQ(crateHit.NetId, 8u);
    EXPECT_NEAR(crateHit.Distance, 6.0f - std::sqrt(2.0f), 1.0e-3f);

    // Queries past MaxRewindSeconds (0.5 s) clamp to latest (1.0) - 0.5 = 0.5 s (X = 10.0 m).
    ASSERT_TRUE(history.RewindEntityPose(7u, 0.0, rewound, &rewoundTs, &wasClamped));
    EXPECT_TRUE(wasClamped);
    EXPECT_NEAR(rewoundTs, 0.5, 1.0e-6);
    EXPECT_NEAR(rewound.Position.X - base.X, 10.0, 1.0e-3);
}

// ── NatTraversal tests ───────────────────────────────────────────────────────

TEST(NatTraversalTest, StunBindingCodecIPv4IPv6FingerprintAndTamperRejection)
{
    const StunTransactionId txId = StunCodec::GenerateTransactionId();
    const std::vector<uint8> request = StunCodec::EncodeBindingRequest(txId, true, "LuciaNet");
    ASSERT_TRUE(StunCodec::IsStunPacket(request));

    StunMessage decodedReq{};
    ASSERT_TRUE(StunCodec::DecodeMessage(request, decodedReq, &txId));
    EXPECT_EQ(decodedReq.Type, StunMessageType::BindingRequest);
    EXPECT_TRUE(decodedReq.HasFingerprint);
    EXPECT_EQ(decodedReq.Software, "LuciaNet");

    // Flipping a payload byte invalidates CRC-32 FINGERPRINT.
    std::vector<uint8> tampered = request;
    tampered[24u] ^= 0x01u;
    EXPECT_FALSE(StunCodec::DecodeMessage(tampered, decodedReq));

    // Wrong transaction ID is rejected.
    StunTransactionId wrongTx = txId;
    wrongTx[0] ^= 0xFFu;
    EXPECT_FALSE(StunCodec::DecodeMessage(request, decodedReq, &wrongTx));

    // IPv4 XOR-MAPPED-ADDRESS round-trip.
    const NetEndpointAddress ipv4 = NetEndpointAddress::FromIPv4(203u, 0u, 113u, 42u, 54321u);
    const std::vector<uint8> respV4 = StunCodec::EncodeBindingResponse(txId, ipv4, true);
    StunMessage decodedV4{};
    ASSERT_TRUE(StunCodec::DecodeMessage(respV4, decodedV4, &txId));
    EXPECT_EQ(decodedV4.Type, StunMessageType::BindingSuccessResponse);
    ASSERT_TRUE(decodedV4.HasMappedAddress);
    EXPECT_EQ(decodedV4.MappedAddress, ipv4);
    EXPECT_EQ(decodedV4.MappedAddress.Format(), "203.0.113.42:54321");

    // IPv6 XOR-MAPPED-ADDRESS round-trip.
    const std::array<uint8, 16> v6Bytes{
        0x20u, 0x01u, 0x0du, 0xb8u, 0x00u, 0x00u, 0x00u, 0x00u,
        0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x01u,
    };
    const NetEndpointAddress ipv6 = NetEndpointAddress::FromIPv6(v6Bytes, 3478u);
    const std::vector<uint8> respV6 = StunCodec::EncodeBindingResponse(txId, ipv6, true);
    StunMessage decodedV6{};
    ASSERT_TRUE(StunCodec::DecodeMessage(respV6, decodedV6, &txId));
    ASSERT_TRUE(decodedV6.HasMappedAddress);
    EXPECT_EQ(decodedV6.MappedAddress, ipv6);

    // ERROR-CODE round-trip.
    const std::vector<uint8> errResp = StunCodec::EncodeBindingErrorResponse(txId, 420u, "Unknown Attr");
    StunMessage decodedErr{};
    ASSERT_TRUE(StunCodec::DecodeMessage(errResp, decodedErr, &txId));
    EXPECT_EQ(decodedErr.Type, StunMessageType::BindingErrorResponse);
    EXPECT_EQ(decodedErr.ErrorCode, 420u);
    EXPECT_EQ(decodedErr.ErrorReason, "Unknown Attr");

    // Non-STUN packet is rejected quickly.
    const std::array<uint8, 20> nonStun{};
    EXPECT_FALSE(StunCodec::IsStunPacket(nonStun));
}

TEST(NatTraversalTest, HolePunchStateMachineGathersConnectsAndEmitsKeepalives)
{
    NatTraversalConfig cfg{};
    cfg.StunRetryIntervalSec = 0.5;
    cfg.MaxStunAttempts = 3u;
    cfg.PunchIntervalSec = 0.2;
    cfg.PunchTimeoutSec = 2.0;
    cfg.KeepaliveIntervalSec = 5.0;

    const NetEndpointAddress stunServer = NetEndpointAddress::FromIPv4(198u, 51u, 100u, 1u, 3478u);
    const NetEndpointAddress peerReflexive = NetEndpointAddress::FromIPv4(198u, 51u, 100u, 9u, 45000u);
    const NetEndpointAddress selfReflexive = NetEndpointAddress::FromIPv4(198u, 51u, 100u, 7u, 46000u);

    NatPunchSession peerA(cfg);
    NatPunchSession peerB(cfg);

    peerA.StartGathering(stunServer, 0.0);
    EXPECT_EQ(peerA.State(), NatTraversalState::GatheringReflexive);
    const auto gatherOut = peerA.Update(0.0);
    ASSERT_EQ(gatherOut.size(), 1u);
    EXPECT_EQ(gatherOut[0].PacketKind, NatOutgoingPacket::Kind::StunBindingRequest);

    const std::vector<uint8> stunReply =
        StunCodec::EncodeBindingResponse(peerA.ActiveTransactionId(), selfReflexive, true);
    ASSERT_TRUE(peerA.HandleIncomingPacket(stunServer, stunReply, 0.05));
    EXPECT_TRUE(peerA.HasReflexiveAddress());
    EXPECT_EQ(peerA.ReflexiveAddress(), selfReflexive);

    const std::array<NetEndpointAddress, 1> candidatesForA{peerReflexive};
    const std::array<NetEndpointAddress, 1> candidatesForB{selfReflexive};
    constexpr uint64 kToken = 0xFEEDFACE12345678ull;

    peerA.StartPunching(candidatesForA, kToken, 0.1);
    peerB.StartPunching(candidatesForB, kToken, 0.1);

    // Exchange probe from A -> B, ack from B -> A.
    const auto outA1 = peerA.Update(0.1);
    ASSERT_EQ(outA1.size(), 1u);
    EXPECT_EQ(outA1[0].PacketKind, NatOutgoingPacket::Kind::PunchProbe);
    ASSERT_TRUE(peerB.HandleIncomingPacket(selfReflexive, outA1[0].Payload, 0.15));

    const auto outB1 = peerB.Update(0.15);
    ASSERT_GE(outB1.size(), 1u);
    EXPECT_EQ(outB1[0].PacketKind, NatOutgoingPacket::Kind::PunchAck);
    ASSERT_TRUE(peerA.HandleIncomingPacket(peerReflexive, outB1[0].Payload, 0.2));
    EXPECT_EQ(peerA.State(), NatTraversalState::Connected);
    EXPECT_EQ(peerA.ActivePeerEndpoint(), peerReflexive);

    // Keepalive fires after KeepaliveIntervalSec.
    EXPECT_TRUE(peerA.Update(1.0).empty());
    const auto keepalives = peerA.Update(5.5);
    ASSERT_EQ(keepalives.size(), 1u);
    EXPECT_EQ(keepalives[0].PacketKind, NatOutgoingPacket::Kind::Keepalive);
}
