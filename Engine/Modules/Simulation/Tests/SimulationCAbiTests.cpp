#include "Simulation/SimulationCAbi.h"

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include <gtest/gtest.h>

namespace
{

struct ListenerCapture
{
    std::vector<std::string> Paths;
    std::vector<int32_t> RemovedFlags;
};

void OnSimChange(void* userData, const char* path, uint32_t pathLength, uint64_t version, int32_t removed)
{
    (void)version;
    auto* capture = static_cast<ListenerCapture*>(userData);
    capture->Paths.emplace_back(path, pathLength);
    capture->RemovedFlags.push_back(removed);
}

TEST(SimulationCAbiTests, StoreTransactionAttemptAndListenerRoundTrip)
{
    GeSimStore* store = ge_sim_store_create(0xCAFEBABE12345678ull, 60u);
    ASSERT_NE(store, nullptr);

    const char* healthPath = "player/health";
    const char* labelPath = "player/label";
    const GeSimSchemaField schema[2] = {
        {healthPath, static_cast<uint32_t>(std::strlen(healthPath)), GE_SIM_VALUE_INT64},
        {labelPath, static_cast<uint32_t>(std::strlen(labelPath)), GE_SIM_VALUE_STRING},
    };
    const uint64_t schemaDigest = ge_sim_compute_schema_digest(schema, 2u);
    EXPECT_NE(schemaDigest, 0u);
    EXPECT_EQ(ge_sim_store_set_schema(store, schema, 2u, schemaDigest ^ 1ull), GE_SIM_SCHEMA_MISMATCH);
    EXPECT_EQ(ge_sim_store_set_schema(store, schema, 2u, schemaDigest), GE_SIM_OK);
    EXPECT_EQ(ge_sim_store_check_schema(store, schemaDigest), GE_SIM_OK);

    ListenerCapture capture;
    const char* prefix = "player";
    const uint64_t listenerId = ge_sim_store_add_listener(
        store, prefix, static_cast<uint32_t>(std::strlen(prefix)), &OnSimChange, &capture);
    EXPECT_NE(listenerId, 0u);

    GeSimTx* tx = ge_sim_tx_begin(store);
    ASSERT_NE(tx, nullptr);
    EXPECT_EQ(ge_sim_tx_write_i64(tx, healthPath, static_cast<uint32_t>(std::strlen(healthPath)), 100), GE_SIM_OK);
    EXPECT_EQ(ge_sim_tx_write_string(tx, labelPath, static_cast<uint32_t>(std::strlen(labelPath)), "alpha", 5u),
              GE_SIM_OK);

    EXPECT_EQ(ge_sim_tx_attempt_begin(tx), 1u);
    EXPECT_EQ(ge_sim_tx_write_i64(tx, healthPath, static_cast<uint32_t>(std::strlen(healthPath)), 1), GE_SIM_OK);
    EXPECT_EQ(ge_sim_tx_attempt_rollback(tx), GE_SIM_OK);

    GeSimCommitInfo commitInfo{};
    EXPECT_EQ(ge_sim_tx_try_commit(store, tx, &commitInfo), GE_SIM_OK);
    EXPECT_EQ(commitInfo.CommitVersion, 1u);
    ge_sim_tx_destroy(tx);

    int64_t health = 0;
    EXPECT_EQ(ge_sim_store_read_i64(store, healthPath, static_cast<uint32_t>(std::strlen(healthPath)), &health),
              GE_SIM_OK);
    EXPECT_EQ(health, 100);

    uint32_t requiredLength = 0u;
    EXPECT_EQ(ge_sim_store_read_bytes(store, labelPath, static_cast<uint32_t>(std::strlen(labelPath)), nullptr, 0u,
                                      &requiredLength),
              GE_SIM_BUFFER_TOO_SMALL);
    EXPECT_EQ(requiredLength, 5u);
    std::vector<uint8_t> labelBytes(requiredLength);
    EXPECT_EQ(ge_sim_store_read_bytes(store, labelPath, static_cast<uint32_t>(std::strlen(labelPath)),
                                      labelBytes.data(), requiredLength, &requiredLength),
              GE_SIM_OK);
    EXPECT_EQ(std::string(reinterpret_cast<const char*>(labelBytes.data()), labelBytes.size()), "alpha");

    EXPECT_EQ(capture.Paths.size(), 2u);
    EXPECT_EQ(ge_sim_store_remove_listener(store, listenerId), GE_SIM_OK);

    // Verify deterministic clock and PRNG ABI calls.
    EXPECT_EQ(ge_sim_tick_current(store), 0u);
    EXPECT_EQ(ge_sim_tick_advance(store, 4u), 4u);
    const uint64_t firstDraw = ge_sim_rng_next_u64(store);
    ge_sim_rng_seed(store, 0xCAFEBABE12345678ull);
    EXPECT_EQ(ge_sim_rng_next_u64(store), firstDraw);

    // Verify replay C ABI detects matching vs mismatched schema digests.
    GeSimReplay* expected = ge_sim_replay_create(77u, schemaDigest, 60u);
    GeSimReplay* actual = ge_sim_replay_create(77u, schemaDigest, 60u);
    const uint8_t inputByte = 3u;
    ge_sim_replay_record_frame(expected, 0u, &inputByte, 1u, ge_sim_store_state_digest(store), ge_sim_rng_state(store));
    ge_sim_replay_record_frame(actual, 0u, &inputByte, 1u, ge_sim_store_state_digest(store), ge_sim_rng_state(store));

    GeSimDesyncInfo desync{};
    EXPECT_EQ(ge_sim_replay_verify(expected, actual, &desync), GE_SIM_OK);
    EXPECT_EQ(desync.Diverged, 0u);
    EXPECT_EQ(ge_sim_replay_check_schema(expected, schemaDigest), GE_SIM_OK);
    EXPECT_EQ(ge_sim_replay_check_schema(expected, schemaDigest ^ 1ull), GE_SIM_SCHEMA_MISMATCH);

    ge_sim_replay_destroy(expected);
    ge_sim_replay_destroy(actual);
    ge_sim_store_destroy(store);
}

TEST(SimulationCAbiTests, RejectsCrossStoreConflictAndTypeMismatch)
{
    GeSimStore* storeA = ge_sim_store_create(1u, 60u);
    GeSimStore* storeB = ge_sim_store_create(2u, 60u);
    GeSimTx* txA = ge_sim_tx_begin(storeA);
    EXPECT_EQ(ge_sim_tx_try_commit(storeB, txA, nullptr), GE_SIM_INVALID_ARGUMENT);
    ge_sim_tx_destroy(txA);

    const char* key = "flag";
    GeSimTx* tx1 = ge_sim_tx_begin(storeA);
    GeSimTx* tx2 = ge_sim_tx_begin(storeA);
    int32_t unusedBool = 0;
    EXPECT_EQ(ge_sim_tx_read_bool(tx1, key, 4u, &unusedBool), GE_SIM_NOT_FOUND);
    EXPECT_EQ(ge_sim_tx_read_bool(tx2, key, 4u, &unusedBool), GE_SIM_NOT_FOUND);

    EXPECT_EQ(ge_sim_tx_write_bool(tx1, key, 4u, 1), GE_SIM_OK);
    EXPECT_EQ(ge_sim_tx_try_commit(storeA, tx1, nullptr), GE_SIM_OK);

    EXPECT_EQ(ge_sim_tx_write_bool(tx2, key, 4u, 0), GE_SIM_OK);
    GeSimCommitInfo conflict{};
    EXPECT_EQ(ge_sim_tx_try_commit(storeA, tx2, &conflict), GE_SIM_CONFLICT);
    EXPECT_EQ(conflict.Status, static_cast<uint32_t>(GE_SIM_CONFLICT));

    int64_t wrongType = 0;
    EXPECT_EQ(ge_sim_store_read_i64(storeA, key, 4u, &wrongType), GE_SIM_TYPE_MISMATCH);

    ge_sim_tx_destroy(tx1);
    ge_sim_tx_destroy(tx2);
    ge_sim_store_destroy(storeA);
    ge_sim_store_destroy(storeB);
}

} // namespace
