#pragma once

#include "Types/FlatMap.h"
#include "Types/Types.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::Simulation
{

/// Supported scalar and binary value kinds stored in a TransactionalState tree.
enum class ValueKind : uint8
{
    Null = 0u,
    Bool = 1u,
    Int64 = 2u,
    Float64 = 3u,
    String = 4u,
    Bytes = 5u,
};

/// Discriminated value stored at a leaf path in TransactionalState.
/// Float64 equality compares IEEE-754 bit patterns so -0.0, +0.0, and NaN remain deterministic.
struct StateValue
{
    ValueKind Kind = ValueKind::Null;
    bool BoolValue = false;
    int64 IntValue = 0;
    float64 FloatValue = 0.0;
    std::string StringValue;
    std::vector<uint8> BytesValue;

    static StateValue Null();
    static StateValue FromBool(bool value);
    static StateValue FromInt64(int64 value);
    static StateValue FromFloat64(float64 value);
    static StateValue FromString(std::string value);
    static StateValue FromBytes(std::span<const uint8> data);

    bool operator==(const StateValue& other) const noexcept;
    bool operator!=(const StateValue& other) const noexcept { return !(*this == other); }
};

/// Result status returned by transaction staging and commit operations.
enum class TransactionStatus : uint8
{
    Committed = 0u,
    Conflict = 1u,
    InvalidPath = 2u,
    SchemaMismatch = 3u,
    Aborted = 4u,
    NoActiveScope = 5u,
};

/// Outcome of calling TransactionalState::TryCommit.
struct TransactionResult
{
    TransactionStatus Status = TransactionStatus::Committed;
    uint64 CommitVersion = 0u;
    std::string ConflictPath;
    uint64 ExpectedVersion = 0u;
    uint64 ActualVersion = 0u;

    bool Succeeded() const noexcept { return Status == TransactionStatus::Committed; }
};

/// Declares the required value kind for a canonical path in a store schema.
struct SchemaField
{
    std::string Path;
    ValueKind Kind = ValueKind::Null;
};

/// Change event dispatched synchronously after a successful atomic commit.
struct ChangeEvent
{
    std::string Path;
    uint64 PathHash = 0u;
    uint64 Version = 0u;
    bool Removed = false;
    StateValue PreviousValue;
    StateValue NewValue;
};

/// Validates a canonical slash-separated path (non-empty segments, no leading/trailing slash, no NUL bytes).
bool IsValidStatePath(std::string_view path) noexcept;

/// Computes a platform-independent little-endian FNV-1a 64-bit digest over a schema definition.
/// Fields are sorted lexicographically by path before hashing so registration order does not matter.
uint64 ComputeSchemaDigest(std::span<const SchemaField> fields);

class TransactionalState;

/// Staged read/write transaction supporting optimistic concurrency control (OCC) and nested savepoints.
/// Thread affinity: single simulation thread. Must not outlive the owning TransactionalState.
class Transaction
{
  public:
    Transaction(const Transaction&) = delete;
    Transaction& operator=(const Transaction&) = delete;
    Transaction(Transaction&&) noexcept = default;
    Transaction& operator=(Transaction&&) noexcept = default;

    /// Returns the staged or repeatable-read value at `path` and records its observed version for OCC.
    /// Returns std::nullopt if the path is invalid, absent, or staged for removal.
    std::optional<StateValue> Read(std::string_view path);

    /// Explicitly pins `path` (leaf or ancestor directory) to `expectedVersion` for OCC validation.
    /// Version 0 asserts that the path has never been committed or currently does not exist.
    TransactionStatus ExpectVersion(std::string_view path, uint64 expectedVersion);

    /// Stages a value write at `path`. Does not implicitly record an OCC version expectation.
    TransactionStatus Write(std::string_view path, StateValue value);

    /// Stages removal of `path`. Does not implicitly record an OCC version expectation.
    TransactionStatus Remove(std::string_view path);

    /// Opens a nested savepoint scope and returns the new 1-based nesting depth.
    uint32 BeginAttempt();

    /// Keeps changes staged inside the innermost savepoint, merging them into the parent scope.
    bool CommitAttempt();

    /// Discards staged writes and read expectations captured inside the innermost savepoint.
    bool RollbackAttempt();

    /// Runs `operation()` inside a nested savepoint. Keeps mutations only when it returns true.
    template <typename Operation>
    bool Attempt(Operation&& operation)
    {
        BeginAttempt();
        if (operation())
        {
            CommitAttempt();
            return true;
        }
        RollbackAttempt();
        return false;
    }

    /// Returns the number of currently open nested Attempt scopes.
    uint32 GetAttemptDepth() const noexcept { return static_cast<uint32>(m_AttemptStack.size()); }

    /// Returns true if any writes or removals are currently staged.
    bool HasPendingWrites() const noexcept { return !m_PendingWrites.Empty(); }

    /// Returns true when the transaction has already been committed.
    bool IsCommitted() const noexcept { return m_Committed; }

    /// Returns the store version when this transaction was created.
    uint64 GetBaseVersion() const noexcept { return m_BaseVersion; }

    /// Returns the owning store pointer (never null for transactions created by BeginTransaction).
    const TransactionalState* GetOwner() const noexcept { return m_Store; }

  private:
    friend class TransactionalState;

    struct PendingWrite
    {
        StateValue Value;
        bool Removed = false;
    };

    struct Savepoint
    {
        FlatMap<std::string, uint64> ReadVersions;
        FlatMap<std::string, std::optional<StateValue>> ReadSnapshots;
        FlatMap<std::string, PendingWrite> PendingWrites;
    };

    Transaction(const TransactionalState* store, uint64 baseVersion);
    void ResetAfterCommit();

    const TransactionalState* m_Store = nullptr;
    uint64 m_BaseVersion = 0u;
    bool m_Committed = false;
    FlatMap<std::string, uint64> m_ReadVersions;
    FlatMap<std::string, std::optional<StateValue>> m_ReadSnapshots;
    FlatMap<std::string, PendingWrite> m_PendingWrites;
    std::vector<Savepoint> m_AttemptStack;
};

/// RAII guard for nested Transaction::Attempt savepoints. Rolls back on destruction unless Commit is called.
class AttemptScope
{
  public:
    explicit AttemptScope(Transaction& transaction);
    ~AttemptScope();

    AttemptScope(const AttemptScope&) = delete;
    AttemptScope& operator=(const AttemptScope&) = delete;
    AttemptScope(AttemptScope&&) = delete;
    AttemptScope& operator=(AttemptScope&&) = delete;

    /// Keeps changes staged inside this savepoint.
    void Commit();

    /// Explicitly rolls back changes staged inside this savepoint.
    void Rollback();

  private:
    Transaction& m_Transaction;
    bool m_Active = false;
};

/// Hierarchical path-versioned transactional gameplay state store.
/// Thread affinity: single simulation thread. Listeners fire synchronously after atomic commits.
class TransactionalState
{
  public:
    using ChangeListener = std::function<void(const std::vector<ChangeEvent>&)>;

    TransactionalState() = default;
    ~TransactionalState() = default;

    TransactionalState(const TransactionalState&) = delete;
    TransactionalState& operator=(const TransactionalState&) = delete;
    TransactionalState(TransactionalState&&) noexcept = default;
    TransactionalState& operator=(TransactionalState&&) noexcept = default;

    /// Installs a strict schema. When `expectedDigest` is non-zero, rejects schemas whose computed digest differs.
    bool SetSchema(std::span<const SchemaField> fields, uint64 expectedDigest = 0u);

    /// Removes the active schema restriction.
    void ClearSchema();

    /// Returns true if a schema is currently active.
    bool HasSchema() const noexcept { return m_HasSchema; }

    /// Returns the active schema digest, or 0 if no schema is installed.
    uint64 GetSchemaDigest() const noexcept { return m_SchemaDigest; }

    /// Returns true when a schema is active and its digest matches `expectedDigest`.
    bool ValidateSchemaDigest(uint64 expectedDigest) const noexcept;

    /// Begins a new staged transaction anchored at the current store version.
    Transaction BeginTransaction() const;

    /// Atomically validates all open scopes, paths, schema rules, and OCC versions before applying mutations.
    /// Leaves the store untouched and fires no listeners on any failure.
    TransactionResult TryCommit(Transaction& transaction);

    /// Returns the committed value at `path`, or std::nullopt if absent or invalid.
    std::optional<StateValue> Get(std::string_view path) const;

    /// Returns the committed hierarchical version at `path` (leaf or ancestor), or 0 if never committed.
    /// Empty path returns the root store version.
    uint64 GetVersion(std::string_view path) const;

    /// Returns the monotonic root commit version of the store.
    uint64 GetStoreVersion() const noexcept { return m_StoreVersion; }

    /// Returns the number of committed leaf entries.
    std::size_t GetEntryCount() const noexcept { return m_Entries.size(); }

    /// Returns all committed leaf paths in sorted lexicographical order.
    std::vector<std::string> GetSortedPaths() const;

    /// Computes a deterministic little-endian FNV-1a 64-bit digest over all committed entries and schema digest.
    uint64 ComputeStateDigest() const;

    /// Registers a listener for commits touching `pathPrefix` (exact match or descendant subtree).
    /// Empty `pathPrefix` observes every committed change. Returns a non-zero listener handle.
    uint64 AddListener(std::string pathPrefix, ChangeListener listener);

    /// Removes the listener matching `listenerId`. Returns true if removed.
    bool RemoveListener(uint64 listenerId);

  private:
    struct StateEntry
    {
        StateValue Value;
        uint64 Version = 0u;
    };

    struct ListenerEntry
    {
        std::string PathPrefix;
        ChangeListener Callback;
    };

    void BumpPathAndAncestors(std::string_view path, uint64 newVersion);
    void DispatchListeners(const std::vector<ChangeEvent>& events) const;

    FastHashMap<std::string, StateEntry> m_Entries;
    FastHashMap<std::string, uint64> m_NodeVersions;
    FlatMap<std::string, ValueKind> m_Schema;
    FlatMap<uint64, ListenerEntry> m_Listeners;
    uint64 m_StoreVersion = 0u;
    uint64 m_NextListenerId = 1u;
    uint64 m_SchemaDigest = 0u;
    bool m_HasSchema = false;
};

} // namespace GameEngine::Simulation
