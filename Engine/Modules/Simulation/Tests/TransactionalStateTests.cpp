#include "Simulation/TransactionalState.h"

#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

#include <gtest/gtest.h>

namespace GameEngine::Simulation
{
namespace
{

TEST(TransactionalStateTests, RejectsInvalidPaths)
{
    EXPECT_FALSE(IsValidStatePath(""));
    EXPECT_FALSE(IsValidStatePath("/"));
    EXPECT_FALSE(IsValidStatePath("/player/health"));
    EXPECT_FALSE(IsValidStatePath("player/health/"));
    EXPECT_FALSE(IsValidStatePath("player//health"));
    EXPECT_FALSE(IsValidStatePath("player/   /health"));
    EXPECT_FALSE(IsValidStatePath(std::string_view("player\0health", 13u)));

    EXPECT_TRUE(IsValidStatePath("health"));
    EXPECT_TRUE(IsValidStatePath("player/health"));
    EXPECT_TRUE(IsValidStatePath("world/region_0/weather"));
}

TEST(TransactionalStateTests, CommitsValuesAndBumpsAncestorVersions)
{
    TransactionalState store;
    Transaction tx = store.BeginTransaction();
    EXPECT_EQ(tx.Write("player/stats/health", StateValue::FromInt64(100)), TransactionStatus::Committed);
    EXPECT_EQ(tx.Write("player/name", StateValue::FromString("scout")), TransactionStatus::Committed);
    EXPECT_EQ(tx.Write("player/alive", StateValue::FromBool(true)), TransactionStatus::Committed);

    const TransactionResult result = store.TryCommit(tx);
    ASSERT_TRUE(result.Succeeded());
    EXPECT_EQ(result.CommitVersion, 1u);
    EXPECT_EQ(store.GetStoreVersion(), 1u);
    EXPECT_EQ(store.GetVersion("player"), 1u);
    EXPECT_EQ(store.GetVersion("player/stats"), 1u);
    EXPECT_EQ(store.GetVersion("player/stats/health"), 1u);
    EXPECT_EQ(store.GetVersion("player/missing"), 0u);

    const auto health = store.Get("player/stats/health");
    ASSERT_TRUE(health.has_value());
    EXPECT_EQ(health->Kind, ValueKind::Int64);
    EXPECT_EQ(health->IntValue, 100);
}

TEST(TransactionalStateTests, DetectsOccConflictAndRollsBackAtomically)
{
    TransactionalState store;
    {
        Transaction seedTx = store.BeginTransaction();
        ASSERT_EQ(seedTx.Write("player/health", StateValue::FromInt64(100)), TransactionStatus::Committed);
        ASSERT_EQ(seedTx.Write("player/mana", StateValue::FromInt64(50)), TransactionStatus::Committed);
        ASSERT_TRUE(store.TryCommit(seedTx).Succeeded());
    }

    Transaction first = store.BeginTransaction();
    Transaction second = store.BeginTransaction();
    ASSERT_TRUE(first.Read("player/health").has_value());
    ASSERT_TRUE(second.Read("player/health").has_value());

    ASSERT_EQ(first.Write("player/health", StateValue::FromInt64(80)), TransactionStatus::Committed);
    ASSERT_TRUE(store.TryCommit(first).Succeeded());

    ASSERT_EQ(second.Write("player/health", StateValue::FromInt64(40)), TransactionStatus::Committed);
    ASSERT_EQ(second.Write("player/mana", StateValue::FromInt64(0)), TransactionStatus::Committed);

    std::size_t listenerCalls = 0u;
    const uint64 listenerId = store.AddListener(
        "",
        [&listenerCalls](const std::vector<ChangeEvent>& events) { listenerCalls += events.size(); });

    const TransactionResult conflict = store.TryCommit(second);
    EXPECT_EQ(conflict.Status, TransactionStatus::Conflict);
    EXPECT_EQ(conflict.ConflictPath, "player/health");
    EXPECT_EQ(conflict.ExpectedVersion, 1u);
    EXPECT_EQ(conflict.ActualVersion, 2u);
    EXPECT_EQ(listenerCalls, 0u);

    // Both health and mana remain at their pre-conflict values.
    EXPECT_EQ(store.Get("player/health")->IntValue, 80);
    EXPECT_EQ(store.Get("player/mana")->IntValue, 50);
    EXPECT_EQ(store.GetStoreVersion(), 2u);
    EXPECT_TRUE(store.RemoveListener(listenerId));
}

TEST(TransactionalStateTests, AncestorVersionConflictAndDisjointSiblingCommit)
{
    TransactionalState store;
    {
        Transaction init = store.BeginTransaction();
        init.Write("player/health", StateValue::FromInt64(100));
        init.Write("player/mana", StateValue::FromInt64(50));
        ASSERT_TRUE(store.TryCommit(init).Succeeded());
    }

    // Disjoint sibling writes succeed without conflict.
    Transaction healthTx = store.BeginTransaction();
    Transaction manaTx = store.BeginTransaction();
    ASSERT_EQ(healthTx.Read("player/health")->IntValue, 100);
    ASSERT_EQ(manaTx.Read("player/mana")->IntValue, 50);
    healthTx.Write("player/health", StateValue::FromInt64(90));
    manaTx.Write("player/mana", StateValue::FromInt64(30));
    ASSERT_TRUE(store.TryCommit(healthTx).Succeeded());
    ASSERT_TRUE(store.TryCommit(manaTx).Succeeded());

    // Pinning an ancestor directory conflicts when a descendant changed.
    Transaction subtreeTx = store.BeginTransaction();
    ASSERT_EQ(subtreeTx.ExpectVersion("player", 1u), TransactionStatus::Committed);
    subtreeTx.Write("player/stamina", StateValue::FromInt64(75));
    const TransactionResult result = store.TryCommit(subtreeTx);
    EXPECT_EQ(result.Status, TransactionStatus::Conflict);
    EXPECT_EQ(result.ConflictPath, "player");
    EXPECT_FALSE(store.Get("player/stamina").has_value());
}

TEST(TransactionalStateTests, NestedAttemptScopesCommitAndRollbackCleanly)
{
    TransactionalState store;
    Transaction tx = store.BeginTransaction();
    tx.Write("quest/stage", StateValue::FromInt64(1));

    const bool outerCommitted = tx.Attempt([&tx]() {
        tx.Write("quest/stage", StateValue::FromInt64(2));
        const bool innerCommitted = tx.Attempt([&tx]() {
            tx.Write("quest/stage", StateValue::FromInt64(99));
            tx.Write("quest/illegal", StateValue::FromBool(true));
            return false;
        });
        EXPECT_FALSE(innerCommitted);
        EXPECT_EQ(tx.Read("quest/stage")->IntValue, 2);
        EXPECT_FALSE(tx.Read("quest/illegal").has_value());

        AttemptScope scope(tx);
        tx.Write("quest/bonus", StateValue::FromInt64(500));
        // RAII scope rolls back when Commit() is omitted.
        return true;
    });

    EXPECT_TRUE(outerCommitted);
    EXPECT_EQ(tx.GetAttemptDepth(), 0u);
    ASSERT_TRUE(store.TryCommit(tx).Succeeded());
    EXPECT_EQ(store.Get("quest/stage")->IntValue, 2);
    EXPECT_FALSE(store.Get("quest/illegal").has_value());
    EXPECT_FALSE(store.Get("quest/bonus").has_value());
}

TEST(TransactionalStateTests, RejectsCommitWithOpenAttemptScope)
{
    TransactionalState store;
    Transaction tx = store.BeginTransaction();
    EXPECT_EQ(tx.BeginAttempt(), 1u);
    tx.Write("world/time", StateValue::FromFloat64(12.5));
    EXPECT_EQ(store.TryCommit(tx).Status, TransactionStatus::Aborted);
    EXPECT_EQ(store.GetEntryCount(), 0u);
    EXPECT_TRUE(tx.RollbackAttempt());
}

TEST(TransactionalStateTests, SchemaDigestValidationAndTypeEnforcement)
{
    const std::vector<SchemaField> schemaA = {
        {"player/health", ValueKind::Int64},
        {"player/speed", ValueKind::Float64},
    };
    const std::vector<SchemaField> schemaB = {
        {"player/speed", ValueKind::Float64},
        {"player/health", ValueKind::Int64},
    };
    const uint64 digestA = ComputeSchemaDigest(schemaA);
    const uint64 digestB = ComputeSchemaDigest(schemaB);
    EXPECT_EQ(digestA, digestB);
    EXPECT_NE(digestA, 0u);

    TransactionalState store;
    EXPECT_FALSE(store.SetSchema(schemaA, digestA ^ 1ull));
    EXPECT_FALSE(store.HasSchema());

    ASSERT_TRUE(store.SetSchema(schemaA, digestA));
    EXPECT_TRUE(store.ValidateSchemaDigest(digestA));
    EXPECT_FALSE(store.ValidateSchemaDigest(digestA + 1ull));

    Transaction badType = store.BeginTransaction();
    badType.Write("player/health", StateValue::FromFloat64(100.0));
    EXPECT_EQ(store.TryCommit(badType).Status, TransactionStatus::SchemaMismatch);

    Transaction unknownField = store.BeginTransaction();
    unknownField.Write("player/extra", StateValue::FromBool(true));
    EXPECT_EQ(store.TryCommit(unknownField).Status, TransactionStatus::SchemaMismatch);

    Transaction valid = store.BeginTransaction();
    valid.Write("player/health", StateValue::FromInt64(100));
    valid.Write("player/speed", StateValue::FromFloat64(6.5));
    ASSERT_TRUE(store.TryCommit(valid).Succeeded());
}

TEST(TransactionalStateTests, ListenerFiltersBySubtreeAndHandlesRemoval)
{
    TransactionalState store;
    std::vector<std::string> playerPaths;
    std::vector<std::string> allPaths;

    const uint64 playerListener = store.AddListener(
        "player",
        [&playerPaths](const std::vector<ChangeEvent>& events) {
            for (const ChangeEvent& event : events)
                playerPaths.push_back(event.Path);
        });
    const uint64 globalListener = store.AddListener(
        "",
        [&allPaths](const std::vector<ChangeEvent>& events) {
            for (const ChangeEvent& event : events)
                allPaths.push_back(event.Path);
        });

    Transaction tx = store.BeginTransaction();
    tx.Write("player/hp", StateValue::FromInt64(100));
    tx.Write("player2/hp", StateValue::FromInt64(50));
    tx.Write("world/day", StateValue::FromInt64(3));
    ASSERT_TRUE(store.TryCommit(tx).Succeeded());

    ASSERT_EQ(playerPaths.size(), 1u);
    EXPECT_EQ(playerPaths[0], "player/hp");
    EXPECT_EQ(allPaths.size(), 3u);

    EXPECT_TRUE(store.RemoveListener(playerListener));
    EXPECT_TRUE(store.RemoveListener(globalListener));
    EXPECT_FALSE(store.RemoveListener(playerListener));
}

TEST(TransactionalStateTests, Float64EqualityUsesBitPatterns)
{
    const StateValue positiveZero = StateValue::FromFloat64(0.0);
    const StateValue negativeZero = StateValue::FromFloat64(-0.0);
    EXPECT_NE(positiveZero, negativeZero);

    const StateValue firstNan = StateValue::FromFloat64(std::nan(""));
    const StateValue secondNan = StateValue::FromFloat64(std::nan(""));
    EXPECT_EQ(firstNan, secondNan);
}

} // namespace
} // namespace GameEngine::Simulation
