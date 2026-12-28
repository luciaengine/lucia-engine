#include "Simulation/SimulationCAbi.h"

#include "Simulation/ReplayVerifier.h"
#include "Simulation/TransactionalState.h"
#include "Types/FlatMap.h"

#include <cstring>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

struct GeSimStore
{
    GameEngine::Simulation::TransactionalState State;
    GameEngine::Simulation::TickClock Clock;
    GameEngine::Simulation::DeterministicRng Rng;

    GeSimStore(uint64_t seed, uint32_t tickRateHz) : Clock(tickRateHz), Rng(seed) {}
};

struct GeSimTx
{
    GeSimStore* Owner = nullptr;
    GameEngine::Simulation::Transaction Tx;

    GeSimTx(GeSimStore* owner, GameEngine::Simulation::Transaction transaction)
        : Owner(owner), Tx(std::move(transaction))
    {
    }
};

struct GeSimReplay
{
    GameEngine::Simulation::ReplayVerifier Verifier;

    GeSimReplay(uint64_t seed, uint64_t schemaDigest, uint32_t tickRateHz)
        : Verifier(seed, schemaDigest, tickRateHz)
    {
    }
};

namespace
{

template <typename T>
class HandleTable
{
  public:
    template <typename... Args>
    T* Emplace(Args&&... args)
    {
        auto instance = std::make_unique<T>(std::forward<Args>(args)...);
        T* rawHandle = instance.get();
        std::lock_guard<std::mutex> lock(m_Mutex);
        m_Entries.InsertOrAssign(rawHandle, std::move(instance));
        return rawHandle;
    }

    void Destroy(T* handle)
    {
        if (handle == nullptr)
            return;
        // Release outside the lock so member destructors cannot re-enter the table lock.
        std::unique_ptr<T> doomed;
        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            if (auto* slot = m_Entries.Find(handle))
            {
                doomed = std::move(*slot);
                m_Entries.Erase(handle);
            }
        }
    }

  private:
    std::mutex m_Mutex;
    GameEngine::FlatMap<T*, std::unique_ptr<T>> m_Entries;
};

HandleTable<GeSimStore>& StoreTable()
{
    static HandleTable<GeSimStore> table;
    return table;
}

HandleTable<GeSimTx>& TransactionTable()
{
    static HandleTable<GeSimTx> table;
    return table;
}

HandleTable<GeSimReplay>& ReplayTable()
{
    static HandleTable<GeSimReplay> table;
    return table;
}

bool MakeView(const char* text, uint32_t length, std::string_view& outView) noexcept
{
    if (length == 0u)
    {
        outView = std::string_view{};
        return true;
    }
    if (text == nullptr)
        return false;
    outView = std::string_view(text, length);
    return true;
}

int32_t MapStatus(GameEngine::Simulation::TransactionStatus status) noexcept
{
    switch (status)
    {
    case GameEngine::Simulation::TransactionStatus::Committed:
        return GE_SIM_OK;
    case GameEngine::Simulation::TransactionStatus::Conflict:
        return GE_SIM_CONFLICT;
    case GameEngine::Simulation::TransactionStatus::InvalidPath:
        return GE_SIM_INVALID_PATH;
    case GameEngine::Simulation::TransactionStatus::SchemaMismatch:
        return GE_SIM_SCHEMA_MISMATCH;
    case GameEngine::Simulation::TransactionStatus::Aborted:
        return GE_SIM_ABORTED;
    case GameEngine::Simulation::TransactionStatus::NoActiveScope:
        return GE_SIM_NO_ACTIVE_SCOPE;
    }
    return GE_SIM_ABORTED;
}

bool ParseValueKind(uint32_t rawKind, GameEngine::Simulation::ValueKind& outKind) noexcept
{
    if (rawKind > static_cast<uint32_t>(GameEngine::Simulation::ValueKind::Bytes))
        return false;
    outKind = static_cast<GameEngine::Simulation::ValueKind>(rawKind);
    return true;
}

bool ConvertSchemaFields(const GeSimSchemaField* fields,
                         uint32_t fieldCount,
                         std::vector<GameEngine::Simulation::SchemaField>& outFields)
{
    if (fieldCount > 0u && fields == nullptr)
        return false;
    outFields.clear();
    outFields.reserve(fieldCount);
    for (uint32_t index = 0u; index < fieldCount; ++index)
    {
        std::string_view pathView;
        GameEngine::Simulation::ValueKind kind = GameEngine::Simulation::ValueKind::Null;
        if (!MakeView(fields[index].Path, fields[index].PathLength, pathView) || !ParseValueKind(fields[index].Kind, kind))
            return false;
        outFields.push_back({std::string(pathView), kind});
    }
    return true;
}

} // namespace

extern "C" {

GeSimStore* ge_sim_store_create(uint64_t seed, uint32_t tickRateHz)
{
    return StoreTable().Emplace(seed, tickRateHz);
}

void ge_sim_store_destroy(GeSimStore* store)
{
    StoreTable().Destroy(store);
}

uint64_t ge_sim_store_version(const GeSimStore* store)
{
    return store != nullptr ? store->State.GetStoreVersion() : 0u;
}

uint64_t ge_sim_store_state_digest(const GeSimStore* store)
{
    return store != nullptr ? store->State.ComputeStateDigest() : 0u;
}

uint64_t ge_sim_store_path_version(const GeSimStore* store, const char* path, uint32_t pathLength)
{
    std::string_view pathView;
    if (store == nullptr || !MakeView(path, pathLength, pathView))
        return 0u;
    return store->State.GetVersion(pathView);
}

uint64_t ge_sim_store_entry_count(const GeSimStore* store)
{
    return store != nullptr ? static_cast<uint64_t>(store->State.GetEntryCount()) : 0u;
}

int32_t ge_sim_store_read_kind(const GeSimStore* store,
                               const char* path,
                               uint32_t pathLength,
                               uint32_t* outKind)
{
    std::string_view pathView;
    if (store == nullptr || outKind == nullptr || !MakeView(path, pathLength, pathView))
        return GE_SIM_INVALID_ARGUMENT;
    const auto value = store->State.Get(pathView);
    if (!value.has_value())
        return GE_SIM_NOT_FOUND;
    *outKind = static_cast<uint32_t>(value->Kind);
    return GE_SIM_OK;
}

int32_t ge_sim_store_read_bool(const GeSimStore* store,
                               const char* path,
                               uint32_t pathLength,
                               int32_t* outValue)
{
    std::string_view pathView;
    if (store == nullptr || outValue == nullptr || !MakeView(path, pathLength, pathView))
        return GE_SIM_INVALID_ARGUMENT;
    const auto value = store->State.Get(pathView);
    if (!value.has_value())
        return GE_SIM_NOT_FOUND;
    if (value->Kind != GameEngine::Simulation::ValueKind::Bool)
        return GE_SIM_TYPE_MISMATCH;
    *outValue = value->BoolValue ? 1 : 0;
    return GE_SIM_OK;
}

int32_t ge_sim_store_read_i64(const GeSimStore* store,
                              const char* path,
                              uint32_t pathLength,
                              int64_t* outValue)
{
    std::string_view pathView;
    if (store == nullptr || outValue == nullptr || !MakeView(path, pathLength, pathView))
        return GE_SIM_INVALID_ARGUMENT;
    const auto value = store->State.Get(pathView);
    if (!value.has_value())
        return GE_SIM_NOT_FOUND;
    if (value->Kind != GameEngine::Simulation::ValueKind::Int64)
        return GE_SIM_TYPE_MISMATCH;
    *outValue = value->IntValue;
    return GE_SIM_OK;
}

int32_t ge_sim_store_read_f64(const GeSimStore* store,
                              const char* path,
                              uint32_t pathLength,
                              double* outValue)
{
    std::string_view pathView;
    if (store == nullptr || outValue == nullptr || !MakeView(path, pathLength, pathView))
        return GE_SIM_INVALID_ARGUMENT;
    const auto value = store->State.Get(pathView);
    if (!value.has_value())
        return GE_SIM_NOT_FOUND;
    if (value->Kind != GameEngine::Simulation::ValueKind::Float64)
        return GE_SIM_TYPE_MISMATCH;
    *outValue = value->FloatValue;
    return GE_SIM_OK;
}

int32_t ge_sim_store_read_bytes(const GeSimStore* store,
                                const char* path,
                                uint32_t pathLength,
                                uint8_t* outBytes,
                                uint32_t outCapacity,
                                uint32_t* outLength)
{
    std::string_view pathView;
    if (store == nullptr || outLength == nullptr || !MakeView(path, pathLength, pathView))
        return GE_SIM_INVALID_ARGUMENT;
    const auto value = store->State.Get(pathView);
    if (!value.has_value())
        return GE_SIM_NOT_FOUND;

    const void* sourceData = nullptr;
    uint32_t sourceLength = 0u;
    if (value->Kind == GameEngine::Simulation::ValueKind::String)
    {
        sourceData = value->StringValue.data();
        sourceLength = static_cast<uint32_t>(value->StringValue.size());
    }
    else if (value->Kind == GameEngine::Simulation::ValueKind::Bytes)
    {
        sourceData = value->BytesValue.data();
        sourceLength = static_cast<uint32_t>(value->BytesValue.size());
    }
    else
    {
        return GE_SIM_TYPE_MISMATCH;
    }

    *outLength = sourceLength;
    if (sourceLength == 0u)
        return GE_SIM_OK;
    if (outBytes == nullptr || outCapacity < sourceLength)
        return GE_SIM_BUFFER_TOO_SMALL;
    std::memcpy(outBytes, sourceData, sourceLength);
    return GE_SIM_OK;
}

uint64_t ge_sim_compute_schema_digest(const GeSimSchemaField* fields, uint32_t fieldCount)
{
    std::vector<GameEngine::Simulation::SchemaField> converted;
    if (!ConvertSchemaFields(fields, fieldCount, converted))
        return 0u;
    return GameEngine::Simulation::ComputeSchemaDigest(converted);
}

int32_t ge_sim_store_set_schema(GeSimStore* store,
                                const GeSimSchemaField* fields,
                                uint32_t fieldCount,
                                uint64_t expectedDigest)
{
    if (store == nullptr)
        return GE_SIM_INVALID_ARGUMENT;
    std::vector<GameEngine::Simulation::SchemaField> converted;
    if (!ConvertSchemaFields(fields, fieldCount, converted))
        return GE_SIM_INVALID_ARGUMENT;
    return store->State.SetSchema(converted, expectedDigest) ? GE_SIM_OK : GE_SIM_SCHEMA_MISMATCH;
}

uint64_t ge_sim_store_schema_digest(const GeSimStore* store)
{
    return store != nullptr ? store->State.GetSchemaDigest() : 0u;
}

int32_t ge_sim_store_check_schema(const GeSimStore* store, uint64_t expectedDigest)
{
    if (store == nullptr)
        return GE_SIM_INVALID_ARGUMENT;
    return store->State.ValidateSchemaDigest(expectedDigest) ? GE_SIM_OK : GE_SIM_SCHEMA_MISMATCH;
}

uint64_t ge_sim_tick_current(const GeSimStore* store)
{
    return store != nullptr ? store->Clock.GetTick() : 0u;
}

uint64_t ge_sim_tick_advance(GeSimStore* store, uint64_t count)
{
    return store != nullptr ? store->Clock.AdvanceTicks(count) : 0u;
}

uint64_t ge_sim_tick_advance_ns(GeSimStore* store, uint64_t deltaNs)
{
    return store != nullptr ? store->Clock.AdvanceNanoseconds(deltaNs) : 0u;
}

uint64_t ge_sim_rng_next_u64(GeSimStore* store)
{
    return store != nullptr ? store->Rng.NextU64() : 0u;
}

double ge_sim_rng_next_unit_f64(GeSimStore* store)
{
    return store != nullptr ? store->Rng.NextUnitFloat64() : 0.0;
}

uint64_t ge_sim_rng_state(const GeSimStore* store)
{
    return store != nullptr ? store->Rng.GetState() : 0u;
}

void ge_sim_rng_seed(GeSimStore* store, uint64_t seed)
{
    if (store != nullptr)
        store->Rng.Seed(seed);
}

GeSimTx* ge_sim_tx_begin(GeSimStore* store)
{
    if (store == nullptr)
        return nullptr;
    return TransactionTable().Emplace(store, store->State.BeginTransaction());
}

void ge_sim_tx_destroy(GeSimTx* transaction)
{
    TransactionTable().Destroy(transaction);
}

int32_t ge_sim_tx_expect_version(GeSimTx* transaction,
                                 const char* path,
                                 uint32_t pathLength,
                                 uint64_t expectedVersion)
{
    std::string_view pathView;
    if (transaction == nullptr || !MakeView(path, pathLength, pathView))
        return GE_SIM_INVALID_ARGUMENT;
    return MapStatus(transaction->Tx.ExpectVersion(pathView, expectedVersion));
}

int32_t ge_sim_tx_read_bool(GeSimTx* transaction,
                            const char* path,
                            uint32_t pathLength,
                            int32_t* outValue)
{
    std::string_view pathView;
    if (transaction == nullptr || outValue == nullptr || !MakeView(path, pathLength, pathView))
        return GE_SIM_INVALID_ARGUMENT;
    const auto value = transaction->Tx.Read(pathView);
    if (!value.has_value())
        return GE_SIM_NOT_FOUND;
    if (value->Kind != GameEngine::Simulation::ValueKind::Bool)
        return GE_SIM_TYPE_MISMATCH;
    *outValue = value->BoolValue ? 1 : 0;
    return GE_SIM_OK;
}

int32_t ge_sim_tx_read_i64(GeSimTx* transaction,
                           const char* path,
                           uint32_t pathLength,
                           int64_t* outValue)
{
    std::string_view pathView;
    if (transaction == nullptr || outValue == nullptr || !MakeView(path, pathLength, pathView))
        return GE_SIM_INVALID_ARGUMENT;
    const auto value = transaction->Tx.Read(pathView);
    if (!value.has_value())
        return GE_SIM_NOT_FOUND;
    if (value->Kind != GameEngine::Simulation::ValueKind::Int64)
        return GE_SIM_TYPE_MISMATCH;
    *outValue = value->IntValue;
    return GE_SIM_OK;
}

int32_t ge_sim_tx_read_f64(GeSimTx* transaction,
                           const char* path,
                           uint32_t pathLength,
                           double* outValue)
{
    std::string_view pathView;
    if (transaction == nullptr || outValue == nullptr || !MakeView(path, pathLength, pathView))
        return GE_SIM_INVALID_ARGUMENT;
    const auto value = transaction->Tx.Read(pathView);
    if (!value.has_value())
        return GE_SIM_NOT_FOUND;
    if (value->Kind != GameEngine::Simulation::ValueKind::Float64)
        return GE_SIM_TYPE_MISMATCH;
    *outValue = value->FloatValue;
    return GE_SIM_OK;
}

int32_t ge_sim_tx_write_null(GeSimTx* transaction, const char* path, uint32_t pathLength)
{
    std::string_view pathView;
    if (transaction == nullptr || !MakeView(path, pathLength, pathView))
        return GE_SIM_INVALID_ARGUMENT;
    return MapStatus(transaction->Tx.Write(pathView, GameEngine::Simulation::StateValue::Null()));
}

int32_t ge_sim_tx_write_bool(GeSimTx* transaction,
                             const char* path,
                             uint32_t pathLength,
                             int32_t value)
{
    std::string_view pathView;
    if (transaction == nullptr || !MakeView(path, pathLength, pathView))
        return GE_SIM_INVALID_ARGUMENT;
    return MapStatus(transaction->Tx.Write(pathView, GameEngine::Simulation::StateValue::FromBool(value != 0)));
}

int32_t ge_sim_tx_write_i64(GeSimTx* transaction,
                            const char* path,
                            uint32_t pathLength,
                            int64_t value)
{
    std::string_view pathView;
    if (transaction == nullptr || !MakeView(path, pathLength, pathView))
        return GE_SIM_INVALID_ARGUMENT;
    return MapStatus(transaction->Tx.Write(pathView, GameEngine::Simulation::StateValue::FromInt64(value)));
}

int32_t ge_sim_tx_write_f64(GeSimTx* transaction,
                            const char* path,
                            uint32_t pathLength,
                            double value)
{
    std::string_view pathView;
    if (transaction == nullptr || !MakeView(path, pathLength, pathView))
        return GE_SIM_INVALID_ARGUMENT;
    return MapStatus(transaction->Tx.Write(pathView, GameEngine::Simulation::StateValue::FromFloat64(value)));
}

int32_t ge_sim_tx_write_string(GeSimTx* transaction,
                               const char* path,
                               uint32_t pathLength,
                               const char* value,
                               uint32_t valueLength)
{
    std::string_view pathView;
    std::string_view textView;
    if (transaction == nullptr || !MakeView(path, pathLength, pathView) || !MakeView(value, valueLength, textView))
        return GE_SIM_INVALID_ARGUMENT;
    return MapStatus(
        transaction->Tx.Write(pathView, GameEngine::Simulation::StateValue::FromString(std::string(textView))));
}

int32_t ge_sim_tx_write_bytes(GeSimTx* transaction,
                              const char* path,
                              uint32_t pathLength,
                              const uint8_t* data,
                              uint32_t dataLength)
{
    std::string_view pathView;
    if (transaction == nullptr || !MakeView(path, pathLength, pathView))
        return GE_SIM_INVALID_ARGUMENT;
    if (dataLength > 0u && data == nullptr)
        return GE_SIM_INVALID_ARGUMENT;
    const std::span<const uint8_t> byteSpan(data, dataLength);
    return MapStatus(transaction->Tx.Write(pathView, GameEngine::Simulation::StateValue::FromBytes(byteSpan)));
}

int32_t ge_sim_tx_remove(GeSimTx* transaction, const char* path, uint32_t pathLength)
{
    std::string_view pathView;
    if (transaction == nullptr || !MakeView(path, pathLength, pathView))
        return GE_SIM_INVALID_ARGUMENT;
    return MapStatus(transaction->Tx.Remove(pathView));
}

uint32_t ge_sim_tx_attempt_begin(GeSimTx* transaction)
{
    return transaction != nullptr ? transaction->Tx.BeginAttempt() : 0u;
}

int32_t ge_sim_tx_attempt_commit(GeSimTx* transaction)
{
    if (transaction == nullptr)
        return GE_SIM_INVALID_ARGUMENT;
    return transaction->Tx.CommitAttempt() ? GE_SIM_OK : GE_SIM_NO_ACTIVE_SCOPE;
}

int32_t ge_sim_tx_attempt_rollback(GeSimTx* transaction)
{
    if (transaction == nullptr)
        return GE_SIM_INVALID_ARGUMENT;
    return transaction->Tx.RollbackAttempt() ? GE_SIM_OK : GE_SIM_NO_ACTIVE_SCOPE;
}

int32_t ge_sim_tx_try_commit(GeSimStore* store, GeSimTx* transaction, GeSimCommitInfo* outInfo)
{
    if (store == nullptr || transaction == nullptr || transaction->Owner != store)
        return GE_SIM_INVALID_ARGUMENT;
    const GameEngine::Simulation::TransactionResult result = store->State.TryCommit(transaction->Tx);
    const int32_t status = MapStatus(result.Status);
    if (outInfo != nullptr)
    {
        outInfo->Status = static_cast<uint32_t>(status);
        outInfo->Reserved = 0u;
        outInfo->CommitVersion = result.CommitVersion;
        outInfo->ExpectedVersion = result.ExpectedVersion;
        outInfo->ActualVersion = result.ActualVersion;
    }
    return status;
}

uint64_t ge_sim_store_add_listener(GeSimStore* store,
                                   const char* prefix,
                                   uint32_t prefixLength,
                                   GeSimChangeCallback callback,
                                   void* userData)
{
    std::string_view prefixView;
    if (store == nullptr || callback == nullptr || !MakeView(prefix, prefixLength, prefixView))
        return 0u;
    return store->State.AddListener(
        std::string(prefixView),
        [callback, userData](const std::vector<GameEngine::Simulation::ChangeEvent>& events)
        {
            for (const GameEngine::Simulation::ChangeEvent& event : events)
            {
                callback(userData, event.Path.data(), static_cast<uint32_t>(event.Path.size()), event.Version,
                         event.Removed ? 1 : 0);
            }
        });
}

int32_t ge_sim_store_remove_listener(GeSimStore* store, uint64_t listenerId)
{
    if (store == nullptr)
        return GE_SIM_INVALID_ARGUMENT;
    return store->State.RemoveListener(listenerId) ? GE_SIM_OK : GE_SIM_NOT_FOUND;
}

GeSimReplay* ge_sim_replay_create(uint64_t seed, uint64_t schemaDigest, uint32_t tickRateHz)
{
    return ReplayTable().Emplace(seed, schemaDigest, tickRateHz);
}

void ge_sim_replay_destroy(GeSimReplay* replay)
{
    ReplayTable().Destroy(replay);
}

uint64_t ge_sim_replay_record_frame(GeSimReplay* replay,
                                    uint64_t tick,
                                    const uint8_t* inputData,
                                    uint32_t inputLength,
                                    uint64_t stateDigest,
                                    uint64_t rngState)
{
    if (replay == nullptr || (inputLength > 0u && inputData == nullptr))
        return 0u;
    const std::span<const uint8_t> inputSpan(inputData, inputLength);
    return replay->Verifier.RecordFrame(tick, inputSpan, stateDigest, rngState);
}

uint64_t ge_sim_replay_rolling_digest(const GeSimReplay* replay)
{
    return replay != nullptr ? replay->Verifier.GetRollingDigest() : 0u;
}

uint64_t ge_sim_replay_frame_count(const GeSimReplay* replay)
{
    return replay != nullptr ? replay->Verifier.GetFrameCount() : 0u;
}

int32_t ge_sim_replay_verify(const GeSimReplay* expected,
                             const GeSimReplay* actual,
                             GeSimDesyncInfo* outReport)
{
    if (expected == nullptr || actual == nullptr || outReport == nullptr)
        return GE_SIM_INVALID_ARGUMENT;

    const GameEngine::Simulation::ReplayDesyncReport report = expected->Verifier.Verify(actual->Verifier);
    uint32_t flags = 0u;
    if (report.SchemaMismatch)
        flags |= GE_SIM_DESYNC_SCHEMA;
    if (report.SeedMismatch)
        flags |= GE_SIM_DESYNC_SEED;
    if (report.TickRateMismatch)
        flags |= GE_SIM_DESYNC_TICK_RATE;
    if (report.LengthMismatch)
        flags |= GE_SIM_DESYNC_LENGTH;

    outReport->Diverged = report.Diverged ? 1u : 0u;
    outReport->Flags = flags;
    outReport->FirstDivergentTick = report.FirstDivergentTick;
    outReport->ExpectedDigest = report.ExpectedDigest;
    outReport->ActualDigest = report.ActualDigest;
    outReport->ExpectedRngState = report.ExpectedRngState;
    outReport->ActualRngState = report.ActualRngState;
    return GE_SIM_OK;
}

int32_t ge_sim_replay_check_schema(const GeSimReplay* replay, uint64_t expectedSchemaDigest)
{
    if (replay == nullptr)
        return GE_SIM_INVALID_ARGUMENT;
    return replay->Verifier.ValidateSchemaDigest(expectedSchemaDigest) ? GE_SIM_OK : GE_SIM_SCHEMA_MISMATCH;
}

} // extern "C"
