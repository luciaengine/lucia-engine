#include "Simulation/ReplayVerifier.h"
#include "Simulation/TransactionalState.h"

#include <cstdint>
#include <vector>

#include <gtest/gtest.h>

namespace GameEngine::Simulation
{
namespace
{

constexpr uint64 kTestSeed = 0x123456789ABCDEF0ull;

ReplayVerifier RunSampleSimulation(uint64 seed,
                                   uint64 schemaDigest,
                                   uint32 tickRateHz,
                                   uint64 tickCount,
                                   bool injectDriftAtTick2 = false)
{
    TransactionalState store;
    const std::vector<SchemaField> schema = {
        {"actor/position", ValueKind::Int64},
        {"actor/bonus", ValueKind::Float64},
    };
    EXPECT_TRUE(store.SetSchema(schema, schemaDigest));

    TickClock clock(tickRateHz);
    DeterministicRng rng(seed);
    ReplayVerifier verifier(seed, schemaDigest, tickRateHz);

    int64 position = 0;
    for (uint64 step = 0u; step < tickCount; ++step)
    {
        const uint64 tick = clock.GetTick();
        const int64 delta = rng.NextRange(-3, 5);
        const float64 bonus = rng.NextUnitFloat64();
        position += delta;
        if (injectDriftAtTick2 && step == 2u)
            position += 1;

        Transaction tx = store.BeginTransaction();
        tx.Write("actor/position", StateValue::FromInt64(position));
        tx.Write("actor/bonus", StateValue::FromFloat64(bonus));
        EXPECT_TRUE(store.TryCommit(tx).Succeeded());

        const uint8 inputByte = static_cast<uint8>((step * 17u) & 0xFFu);
        verifier.RecordFrame(tick, std::span<const uint8>(&inputByte, 1u), store.ComputeStateDigest(), rng.GetState());
        clock.AdvanceTicks(1u);
    }

    return verifier;
}

TEST(ReplayVerifierTests, TickClockRationalAccumulatorAvoidsDriftAt60Hz)
{
    TickClock clock(60u);
    uint64 totalTicks = 0u;
    for (int step = 0; step < 60; ++step)
        totalTicks += clock.AdvanceNanoseconds(16666666ull);
    // 60 * 16,666,666 = 999,999,960 ns (40 ns shy of 1 second).
    EXPECT_EQ(totalTicks, 59u);
    EXPECT_EQ(clock.AdvanceNanoseconds(40ull), 1u);
    EXPECT_EQ(clock.GetTick(), 60u);
    EXPECT_EQ(clock.GetSubTickRemainder(), 0u);
}

TEST(ReplayVerifierTests, SplitMix64RngProducesBitExactSequence)
{
    DeterministicRng first(kTestSeed);
    DeterministicRng second(kTestSeed);
    for (int step = 0; step < 16; ++step)
    {
        EXPECT_EQ(first.NextU64(), second.NextU64());
        EXPECT_EQ(first.GetState(), second.GetState());
    }
    EXPECT_GE(first.NextUnitFloat64(), 0.0);
    EXPECT_LT(first.NextUnitFloat64(), 1.0);
}

TEST(ReplayVerifierTests, IdenticalRunsVerifyBitExactAndRoundTripBinary)
{
    const std::vector<SchemaField> schema = {
        {"actor/position", ValueKind::Int64},
        {"actor/bonus", ValueKind::Float64},
    };
    const uint64 schemaDigest = ComputeSchemaDigest(schema);

    const ReplayVerifier baseline = RunSampleSimulation(kTestSeed, schemaDigest, 60u, 10u, false);
    const ReplayVerifier repeated = RunSampleSimulation(kTestSeed, schemaDigest, 60u, 10u, false);

    EXPECT_EQ(baseline.GetRollingDigest(), repeated.GetRollingDigest());
    const ReplayDesyncReport okReport = baseline.Verify(repeated);
    EXPECT_FALSE(okReport.Diverged);

    const std::vector<uint8> encoded = baseline.Serialize();
    ReplayVerifier decoded;
    ASSERT_TRUE(decoded.Deserialize(encoded));
    EXPECT_EQ(decoded.GetRollingDigest(), baseline.GetRollingDigest());
    EXPECT_FALSE(baseline.Verify(decoded).Diverged);

    // Corrupting a payload byte fails digest verification on load.
    std::vector<uint8> tampered = encoded;
    tampered.back() ^= 0xFFu;
    ReplayVerifier rejected;
    EXPECT_FALSE(rejected.Deserialize(tampered));
}

TEST(ReplayVerifierTests, DetectsStateDriftAndSchemaMismatch)
{
    const std::vector<SchemaField> schema = {
        {"actor/position", ValueKind::Int64},
        {"actor/bonus", ValueKind::Float64},
    };
    const uint64 schemaDigest = ComputeSchemaDigest(schema);

    const ReplayVerifier baseline = RunSampleSimulation(kTestSeed, schemaDigest, 60u, 6u, false);
    const ReplayVerifier drifted = RunSampleSimulation(kTestSeed, schemaDigest, 60u, 6u, true);

    const ReplayDesyncReport driftReport = baseline.Verify(drifted);
    EXPECT_TRUE(driftReport.Diverged);
    EXPECT_FALSE(driftReport.SchemaMismatch);
    EXPECT_EQ(driftReport.FirstDivergentTick, 2u);

    const ReplayVerifier wrongSchema(kTestSeed, schemaDigest ^ 0x42ull, 60u);
    const ReplayDesyncReport schemaReport = baseline.Verify(wrongSchema);
    EXPECT_TRUE(schemaReport.Diverged);
    EXPECT_TRUE(schemaReport.SchemaMismatch);
    EXPECT_FALSE(baseline.ValidateSchemaDigest(schemaDigest ^ 0x42ull));
}

TEST(ReplayVerifierTests, StreamingVerifyFrameMatchesReference)
{
    ReplayVerifier reference(kTestSeed, 99u, 30u);
    const uint8 firstInput[2] = {1u, 2u};
    const uint8 secondInput[1] = {7u};
    reference.RecordFrame(0u, firstInput, 111u, 222u);
    reference.RecordFrame(1u, secondInput, 333u, 444u);

    EXPECT_FALSE(reference.VerifyFrame(0u, 0u, firstInput, 111u, 222u).Diverged);
    EXPECT_FALSE(reference.VerifyFrame(1u, 1u, secondInput, 333u, 444u).Diverged);
    EXPECT_TRUE(reference.VerifyFrame(1u, 1u, secondInput, 999u, 444u).Diverged);
    EXPECT_TRUE(reference.VerifyFrame(2u, 2u, secondInput, 333u, 444u).LengthMismatch);
}

} // namespace
} // namespace GameEngine::Simulation
