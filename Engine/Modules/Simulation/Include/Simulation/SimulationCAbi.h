#ifndef GE_SIMULATION_CABI_H
#define GE_SIMULATION_CABI_H

#include <stdint.h>

#if defined(GE_SIMULATION_STATIC)
#  define GE_SIM_API
#elif defined(_WIN32)
#  if defined(GE_SIMULATION_EXPORTS) || defined(GAMEENGINE_BUILD_DLL)
#    define GE_SIM_API __declspec(dllexport)
#  else
#    define GE_SIM_API __declspec(dllimport)
#  endif
#elif defined(__EMSCRIPTEN__)
#  define GE_SIM_API __attribute__((used, visibility("default")))
#else
#  define GE_SIM_API __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct GeSimStore GeSimStore;
typedef struct GeSimTx GeSimTx;
typedef struct GeSimReplay GeSimReplay;

enum GeSimValueKind
{
    GE_SIM_VALUE_NULL = 0,
    GE_SIM_VALUE_BOOL = 1,
    GE_SIM_VALUE_INT64 = 2,
    GE_SIM_VALUE_FLOAT64 = 3,
    GE_SIM_VALUE_STRING = 4,
    GE_SIM_VALUE_BYTES = 5,
};

enum GeSimStatus
{
    GE_SIM_OK = 0,
    GE_SIM_CONFLICT = 1,
    GE_SIM_INVALID_PATH = 2,
    GE_SIM_SCHEMA_MISMATCH = 3,
    GE_SIM_ABORTED = 4,
    GE_SIM_NO_ACTIVE_SCOPE = 5,
    GE_SIM_INVALID_ARGUMENT = 6,
    GE_SIM_NOT_FOUND = 7,
    GE_SIM_BUFFER_TOO_SMALL = 8,
    GE_SIM_TYPE_MISMATCH = 9,
};

enum GeSimDesyncFlags
{
    GE_SIM_DESYNC_SCHEMA = 1u << 0,
    GE_SIM_DESYNC_SEED = 1u << 1,
    GE_SIM_DESYNC_TICK_RATE = 1u << 2,
    GE_SIM_DESYNC_LENGTH = 1u << 3,
};

typedef struct GeSimSchemaField
{
    const char* Path;
    uint32_t PathLength;
    uint32_t Kind;
} GeSimSchemaField;

typedef struct GeSimCommitInfo
{
    uint32_t Status;
    uint32_t Reserved;
    uint64_t CommitVersion;
    uint64_t ExpectedVersion;
    uint64_t ActualVersion;
} GeSimCommitInfo;

typedef struct GeSimDesyncInfo
{
    uint32_t Diverged;
    uint32_t Flags;
    uint64_t FirstDivergentTick;
    uint64_t ExpectedDigest;
    uint64_t ActualDigest;
    uint64_t ExpectedRngState;
    uint64_t ActualRngState;
} GeSimDesyncInfo;

typedef void (*GeSimChangeCallback)(void* userData,
                                    const char* path,
                                    uint32_t pathLength,
                                    uint64_t version,
                                    int32_t removed);

/* Store lifecycle and inspection */
GE_SIM_API GeSimStore* ge_sim_store_create(uint64_t seed, uint32_t tickRateHz);
GE_SIM_API void ge_sim_store_destroy(GeSimStore* store);
GE_SIM_API uint64_t ge_sim_store_version(const GeSimStore* store);
GE_SIM_API uint64_t ge_sim_store_state_digest(const GeSimStore* store);
GE_SIM_API uint64_t ge_sim_store_path_version(const GeSimStore* store, const char* path, uint32_t pathLength);
GE_SIM_API uint64_t ge_sim_store_entry_count(const GeSimStore* store);

/* Direct store reads */
GE_SIM_API int32_t ge_sim_store_read_kind(const GeSimStore* store,
                                          const char* path,
                                          uint32_t pathLength,
                                          uint32_t* outKind);
GE_SIM_API int32_t ge_sim_store_read_bool(const GeSimStore* store,
                                          const char* path,
                                          uint32_t pathLength,
                                          int32_t* outValue);
GE_SIM_API int32_t ge_sim_store_read_i64(const GeSimStore* store,
                                         const char* path,
                                         uint32_t pathLength,
                                         int64_t* outValue);
GE_SIM_API int32_t ge_sim_store_read_f64(const GeSimStore* store,
                                         const char* path,
                                         uint32_t pathLength,
                                         double* outValue);
GE_SIM_API int32_t ge_sim_store_read_bytes(const GeSimStore* store,
                                           const char* path,
                                           uint32_t pathLength,
                                           uint8_t* outBytes,
                                           uint32_t outCapacity,
                                           uint32_t* outLength);

/* Schema validation */
GE_SIM_API uint64_t ge_sim_compute_schema_digest(const GeSimSchemaField* fields, uint32_t fieldCount);
GE_SIM_API int32_t ge_sim_store_set_schema(GeSimStore* store,
                                           const GeSimSchemaField* fields,
                                           uint32_t fieldCount,
                                           uint64_t expectedDigest);
GE_SIM_API uint64_t ge_sim_store_schema_digest(const GeSimStore* store);
GE_SIM_API int32_t ge_sim_store_check_schema(const GeSimStore* store, uint64_t expectedDigest);

/* Deterministic tick clock and SplitMix64 PRNG */
GE_SIM_API uint64_t ge_sim_tick_current(const GeSimStore* store);
GE_SIM_API uint64_t ge_sim_tick_advance(GeSimStore* store, uint64_t count);
GE_SIM_API uint64_t ge_sim_tick_advance_ns(GeSimStore* store, uint64_t deltaNs);
GE_SIM_API uint64_t ge_sim_rng_next_u64(GeSimStore* store);
GE_SIM_API double ge_sim_rng_next_unit_f64(GeSimStore* store);
GE_SIM_API uint64_t ge_sim_rng_state(const GeSimStore* store);
GE_SIM_API void ge_sim_rng_seed(GeSimStore* store, uint64_t seed);

/* Transactions and nested Attempt savepoints */
GE_SIM_API GeSimTx* ge_sim_tx_begin(GeSimStore* store);
GE_SIM_API void ge_sim_tx_destroy(GeSimTx* transaction);
GE_SIM_API int32_t ge_sim_tx_expect_version(GeSimTx* transaction,
                                            const char* path,
                                            uint32_t pathLength,
                                            uint64_t expectedVersion);
GE_SIM_API int32_t ge_sim_tx_read_bool(GeSimTx* transaction,
                                       const char* path,
                                       uint32_t pathLength,
                                       int32_t* outValue);
GE_SIM_API int32_t ge_sim_tx_read_i64(GeSimTx* transaction,
                                      const char* path,
                                      uint32_t pathLength,
                                      int64_t* outValue);
GE_SIM_API int32_t ge_sim_tx_read_f64(GeSimTx* transaction,
                                      const char* path,
                                      uint32_t pathLength,
                                      double* outValue);
GE_SIM_API int32_t ge_sim_tx_write_null(GeSimTx* transaction, const char* path, uint32_t pathLength);
GE_SIM_API int32_t ge_sim_tx_write_bool(GeSimTx* transaction,
                                        const char* path,
                                        uint32_t pathLength,
                                        int32_t value);
GE_SIM_API int32_t ge_sim_tx_write_i64(GeSimTx* transaction,
                                       const char* path,
                                       uint32_t pathLength,
                                       int64_t value);
GE_SIM_API int32_t ge_sim_tx_write_f64(GeSimTx* transaction,
                                       const char* path,
                                       uint32_t pathLength,
                                       double value);
GE_SIM_API int32_t ge_sim_tx_write_string(GeSimTx* transaction,
                                          const char* path,
                                          uint32_t pathLength,
                                          const char* value,
                                          uint32_t valueLength);
GE_SIM_API int32_t ge_sim_tx_write_bytes(GeSimTx* transaction,
                                         const char* path,
                                         uint32_t pathLength,
                                         const uint8_t* data,
                                         uint32_t dataLength);
GE_SIM_API int32_t ge_sim_tx_remove(GeSimTx* transaction, const char* path, uint32_t pathLength);
GE_SIM_API uint32_t ge_sim_tx_attempt_begin(GeSimTx* transaction);
GE_SIM_API int32_t ge_sim_tx_attempt_commit(GeSimTx* transaction);
GE_SIM_API int32_t ge_sim_tx_attempt_rollback(GeSimTx* transaction);
GE_SIM_API int32_t ge_sim_tx_try_commit(GeSimStore* store, GeSimTx* transaction, GeSimCommitInfo* outInfo);

/* Change listeners */
GE_SIM_API uint64_t ge_sim_store_add_listener(GeSimStore* store,
                                              const char* prefix,
                                              uint32_t prefixLength,
                                              GeSimChangeCallback callback,
                                              void* userData);
GE_SIM_API int32_t ge_sim_store_remove_listener(GeSimStore* store, uint64_t listenerId);

/* Replay verifier */
GE_SIM_API GeSimReplay* ge_sim_replay_create(uint64_t seed, uint64_t schemaDigest, uint32_t tickRateHz);
GE_SIM_API void ge_sim_replay_destroy(GeSimReplay* replay);
GE_SIM_API uint64_t ge_sim_replay_record_frame(GeSimReplay* replay,
                                               uint64_t tick,
                                               const uint8_t* inputData,
                                               uint32_t inputLength,
                                               uint64_t stateDigest,
                                               uint64_t rngState);
GE_SIM_API uint64_t ge_sim_replay_rolling_digest(const GeSimReplay* replay);
GE_SIM_API uint64_t ge_sim_replay_frame_count(const GeSimReplay* replay);
GE_SIM_API int32_t ge_sim_replay_verify(const GeSimReplay* expected,
                                        const GeSimReplay* actual,
                                        GeSimDesyncInfo* outReport);
GE_SIM_API int32_t ge_sim_replay_check_schema(const GeSimReplay* replay, uint64_t expectedSchemaDigest);

#ifdef __cplusplus
}
#endif

#endif /* GE_SIMULATION_CABI_H */
