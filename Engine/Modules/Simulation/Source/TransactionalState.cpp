#include "Simulation/TransactionalState.h"

#include "DigestEncoding.h"
#include "Types/Fnv1a.h"
#include "Types/StringUtils.h"

#include <algorithm>
#include <bit>
#include <cctype>
#include <utility>

namespace GameEngine::Simulation
{
namespace
{

bool IsSubtreeMatch(std::string_view prefix, std::string_view path) noexcept
{
    if (prefix.empty())
        return true;
    if (path.size() < prefix.size())
        return false;
    if (path.substr(0u, prefix.size()) != prefix)
        return false;
    return path.size() == prefix.size() || path[prefix.size()] == '/';
}

bool HasNonWhitespace(std::string_view segment) noexcept
{
    for (const char character : segment)
    {
        if (!std::isspace(static_cast<unsigned char>(character)))
            return true;
    }
    return false;
}

uint64 FoldStateValue(uint64 hash, const StateValue& value) noexcept
{
    hash = Detail::FoldByte(hash, static_cast<uint8>(value.Kind));
    switch (value.Kind)
    {
    case ValueKind::Null:
        return hash;
    case ValueKind::Bool:
        return Detail::FoldByte(hash, value.BoolValue ? 1u : 0u);
    case ValueKind::Int64:
        return Detail::FoldLittleEndianU64(hash, static_cast<uint64>(value.IntValue));
    case ValueKind::Float64:
        return Detail::FoldLittleEndianU64(hash, std::bit_cast<uint64>(value.FloatValue));
    case ValueKind::String:
        return Detail::FoldLengthPrefixedText(hash, value.StringValue);
    case ValueKind::Bytes:
        return Detail::FoldLengthPrefixedBytes(hash, value.BytesValue);
    }
    return hash;
}

} // namespace

StateValue StateValue::Null()
{
    return StateValue{};
}

StateValue StateValue::FromBool(bool value)
{
    StateValue result;
    result.Kind = ValueKind::Bool;
    result.BoolValue = value;
    return result;
}

StateValue StateValue::FromInt64(int64 value)
{
    StateValue result;
    result.Kind = ValueKind::Int64;
    result.IntValue = value;
    return result;
}

StateValue StateValue::FromFloat64(float64 value)
{
    StateValue result;
    result.Kind = ValueKind::Float64;
    result.FloatValue = value;
    return result;
}

StateValue StateValue::FromString(std::string value)
{
    StateValue result;
    result.Kind = ValueKind::String;
    result.StringValue = std::move(value);
    return result;
}

StateValue StateValue::FromBytes(std::span<const uint8> data)
{
    StateValue result;
    result.Kind = ValueKind::Bytes;
    result.BytesValue.assign(data.begin(), data.end());
    return result;
}

bool StateValue::operator==(const StateValue& other) const noexcept
{
    if (Kind != other.Kind)
        return false;
    switch (Kind)
    {
    case ValueKind::Null:
        return true;
    case ValueKind::Bool:
        return BoolValue == other.BoolValue;
    case ValueKind::Int64:
        return IntValue == other.IntValue;
    case ValueKind::Float64:
        return std::bit_cast<uint64>(FloatValue) == std::bit_cast<uint64>(other.FloatValue);
    case ValueKind::String:
        return StringValue == other.StringValue;
    case ValueKind::Bytes:
        return BytesValue == other.BytesValue;
    }
    return false;
}

bool IsValidStatePath(std::string_view path) noexcept
{
    if (path.empty() || path.find('\0') != std::string_view::npos)
        return false;
    const std::vector<std::string_view> segments = Split(path, '/');
    if (segments.empty())
        return false;
    for (const std::string_view segment : segments)
    {
        if (segment.empty() || !HasNonWhitespace(segment))
            return false;
    }
    return true;
}

uint64 ComputeSchemaDigest(std::span<const SchemaField> fields)
{
    std::vector<const SchemaField*> sortedFields;
    sortedFields.reserve(fields.size());
    for (const SchemaField& field : fields)
        sortedFields.push_back(&field);

    std::sort(sortedFields.begin(), sortedFields.end(),
              [](const SchemaField* left, const SchemaField* right) { return left->Path < right->Path; });

    uint64 hash = Hashing::kFnv1a64OffsetBasis;
    hash = Detail::FoldLittleEndianU64(hash, static_cast<uint64>(sortedFields.size()));
    for (const SchemaField* field : sortedFields)
    {
        hash = Detail::FoldLengthPrefixedText(hash, field->Path);
        hash = Detail::FoldByte(hash, static_cast<uint8>(field->Kind));
    }
    return hash;
}

Transaction::Transaction(const TransactionalState* store, uint64 baseVersion)
    : m_Store(store), m_BaseVersion(baseVersion)
{
}

std::optional<StateValue> Transaction::Read(std::string_view path)
{
    if (m_Committed || !IsValidStatePath(path))
        return std::nullopt;

    const std::string key(path);
    if (const PendingWrite* staged = m_PendingWrites.Find(key))
    {
        if (staged->Removed)
            return std::nullopt;
        return staged->Value;
    }

    if (const std::optional<StateValue>* snapshot = m_ReadSnapshots.Find(key))
        return *snapshot;

    if (m_Store == nullptr)
        return std::nullopt;

    const uint64 version = m_Store->GetVersion(path);
    std::optional<StateValue> current = m_Store->Get(path);
    m_ReadVersions.InsertOrAssign(key, version);
    m_ReadSnapshots.InsertOrAssign(key, current);
    return current;
}

TransactionStatus Transaction::ExpectVersion(std::string_view path, uint64 expectedVersion)
{
    if (m_Committed)
        return TransactionStatus::Aborted;
    if (!IsValidStatePath(path))
        return TransactionStatus::InvalidPath;
    m_ReadVersions.InsertOrAssign(std::string(path), expectedVersion);
    return TransactionStatus::Committed;
}

TransactionStatus Transaction::Write(std::string_view path, StateValue value)
{
    if (m_Committed)
        return TransactionStatus::Aborted;
    if (!IsValidStatePath(path))
        return TransactionStatus::InvalidPath;
    PendingWrite pending;
    pending.Value = std::move(value);
    pending.Removed = false;
    m_PendingWrites.InsertOrAssign(std::string(path), std::move(pending));
    return TransactionStatus::Committed;
}

TransactionStatus Transaction::Remove(std::string_view path)
{
    if (m_Committed)
        return TransactionStatus::Aborted;
    if (!IsValidStatePath(path))
        return TransactionStatus::InvalidPath;
    PendingWrite pending;
    pending.Removed = true;
    m_PendingWrites.InsertOrAssign(std::string(path), std::move(pending));
    return TransactionStatus::Committed;
}

uint32 Transaction::BeginAttempt()
{
    Savepoint savepoint;
    savepoint.ReadVersions = m_ReadVersions;
    savepoint.ReadSnapshots = m_ReadSnapshots;
    savepoint.PendingWrites = m_PendingWrites;
    m_AttemptStack.push_back(std::move(savepoint));
    return static_cast<uint32>(m_AttemptStack.size());
}

bool Transaction::CommitAttempt()
{
    if (m_AttemptStack.empty())
        return false;
    m_AttemptStack.pop_back();
    return true;
}

bool Transaction::RollbackAttempt()
{
    if (m_AttemptStack.empty())
        return false;
    Savepoint savepoint = std::move(m_AttemptStack.back());
    m_AttemptStack.pop_back();
    m_ReadVersions = std::move(savepoint.ReadVersions);
    m_ReadSnapshots = std::move(savepoint.ReadSnapshots);
    m_PendingWrites = std::move(savepoint.PendingWrites);
    return true;
}

void Transaction::ResetAfterCommit()
{
    m_Committed = true;
    m_ReadVersions.Clear();
    m_ReadSnapshots.Clear();
    m_PendingWrites.Clear();
    m_AttemptStack.clear();
}

AttemptScope::AttemptScope(Transaction& transaction) : m_Transaction(transaction), m_Active(true)
{
    m_Transaction.BeginAttempt();
}

AttemptScope::~AttemptScope()
{
    if (m_Active)
        m_Transaction.RollbackAttempt();
}

void AttemptScope::Commit()
{
    if (!m_Active)
        return;
    m_Active = false;
    m_Transaction.CommitAttempt();
}

void AttemptScope::Rollback()
{
    if (!m_Active)
        return;
    m_Active = false;
    m_Transaction.RollbackAttempt();
}

bool TransactionalState::SetSchema(std::span<const SchemaField> fields, uint64 expectedDigest)
{
    FlatMap<std::string, ValueKind> candidate;
    candidate.Reserve(fields.size());
    for (const SchemaField& field : fields)
    {
        if (!IsValidStatePath(field.Path) || candidate.Contains(field.Path))
            return false;
        candidate.InsertOrAssign(field.Path, field.Kind);
    }

    const uint64 computedDigest = ComputeSchemaDigest(fields);
    if (expectedDigest != 0u && computedDigest != expectedDigest)
        return false;

    m_Schema = std::move(candidate);
    m_SchemaDigest = computedDigest;
    m_HasSchema = true;
    return true;
}

void TransactionalState::ClearSchema()
{
    m_Schema.Clear();
    m_SchemaDigest = 0u;
    m_HasSchema = false;
}

bool TransactionalState::ValidateSchemaDigest(uint64 expectedDigest) const noexcept
{
    return m_HasSchema && m_SchemaDigest == expectedDigest;
}

Transaction TransactionalState::BeginTransaction() const
{
    return Transaction(this, m_StoreVersion);
}

TransactionResult TransactionalState::TryCommit(Transaction& transaction)
{
    TransactionResult result;
    if (transaction.GetOwner() != this || transaction.m_Committed || transaction.GetAttemptDepth() != 0u)
    {
        result.Status = TransactionStatus::Aborted;
        return result;
    }

    for (const auto& [path, expectedVersion] : transaction.m_ReadVersions)
    {
        if (!IsValidStatePath(path))
        {
            result.Status = TransactionStatus::InvalidPath;
            result.ConflictPath = path;
            return result;
        }
        const uint64 actualVersion = GetVersion(path);
        if (actualVersion != expectedVersion)
        {
            result.Status = TransactionStatus::Conflict;
            result.ConflictPath = path;
            result.ExpectedVersion = expectedVersion;
            result.ActualVersion = actualVersion;
            return result;
        }
    }

    for (const auto& [path, pending] : transaction.m_PendingWrites)
    {
        if (!IsValidStatePath(path))
        {
            result.Status = TransactionStatus::InvalidPath;
            result.ConflictPath = path;
            return result;
        }
        if (m_HasSchema)
        {
            const ValueKind* declaredKind = m_Schema.Find(path);
            if (declaredKind == nullptr || (!pending.Removed && pending.Value.Kind != *declaredKind))
            {
                result.Status = TransactionStatus::SchemaMismatch;
                result.ConflictPath = path;
                return result;
            }
        }
    }

    std::vector<ChangeEvent> appliedEvents;
    appliedEvents.reserve(transaction.m_PendingWrites.Size());
    const uint64 candidateVersion = m_StoreVersion + 1u;

    for (const auto& [path, pending] : transaction.m_PendingWrites)
    {
        const auto existingIt = m_Entries.find(path);
        if (pending.Removed)
        {
            if (existingIt == m_Entries.end())
                continue;
            ChangeEvent event;
            event.Path = path;
            event.PathHash = Hashing::Fnv1a64(path);
            event.Version = candidateVersion;
            event.Removed = true;
            event.PreviousValue = std::move(existingIt->second.Value);
            event.NewValue = StateValue::Null();
            m_Entries.erase(existingIt);
            BumpPathAndAncestors(path, candidateVersion);
            appliedEvents.push_back(std::move(event));
            continue;
        }

        if (existingIt != m_Entries.end() && existingIt->second.Value == pending.Value)
            continue;

        ChangeEvent event;
        event.Path = path;
        event.PathHash = Hashing::Fnv1a64(path);
        event.Version = candidateVersion;
        event.Removed = false;
        event.PreviousValue = existingIt != m_Entries.end() ? existingIt->second.Value : StateValue::Null();
        event.NewValue = pending.Value;

        StateEntry newEntry;
        newEntry.Value = pending.Value;
        newEntry.Version = candidateVersion;
        m_Entries.insert_or_assign(path, std::move(newEntry));
        BumpPathAndAncestors(path, candidateVersion);
        appliedEvents.push_back(std::move(event));
    }

    if (!appliedEvents.empty())
        m_StoreVersion = candidateVersion;

    transaction.ResetAfterCommit();
    result.Status = TransactionStatus::Committed;
    result.CommitVersion = m_StoreVersion;

    if (!appliedEvents.empty())
        DispatchListeners(appliedEvents);

    return result;
}

std::optional<StateValue> TransactionalState::Get(std::string_view path) const
{
    if (!IsValidStatePath(path))
        return std::nullopt;
    const auto found = m_Entries.find(std::string(path));
    if (found == m_Entries.end())
        return std::nullopt;
    return found->second.Value;
}

uint64 TransactionalState::GetVersion(std::string_view path) const
{
    if (path.empty())
        return m_StoreVersion;
    const auto found = m_NodeVersions.find(std::string(path));
    if (found == m_NodeVersions.end())
        return 0u;
    return found->second;
}

std::vector<std::string> TransactionalState::GetSortedPaths() const
{
    std::vector<std::string> paths;
    paths.reserve(m_Entries.size());
    for (const auto& [path, entry] : m_Entries)
    {
        (void)entry;
        paths.push_back(path);
    }
    std::sort(paths.begin(), paths.end());
    return paths;
}

uint64 TransactionalState::ComputeStateDigest() const
{
    const std::vector<std::string> paths = GetSortedPaths();
    uint64 hash = Hashing::kFnv1a64OffsetBasis;
    hash = Detail::FoldByte(hash, m_HasSchema ? 1u : 0u);
    hash = Detail::FoldLittleEndianU64(hash, m_SchemaDigest);
    hash = Detail::FoldLittleEndianU64(hash, static_cast<uint64>(paths.size()));
    for (const std::string& path : paths)
    {
        const auto found = m_Entries.find(path);
        if (found == m_Entries.end())
            continue;
        hash = Detail::FoldLengthPrefixedText(hash, path);
        hash = FoldStateValue(hash, found->second.Value);
    }
    return hash;
}

uint64 TransactionalState::AddListener(std::string pathPrefix, ChangeListener listener)
{
    if (!listener)
        return 0u;
    const uint64 listenerId = m_NextListenerId++;
    ListenerEntry entry;
    entry.PathPrefix = std::move(pathPrefix);
    entry.Callback = std::move(listener);
    m_Listeners.InsertOrAssign(listenerId, std::move(entry));
    return listenerId;
}

bool TransactionalState::RemoveListener(uint64 listenerId)
{
    return m_Listeners.Erase(listenerId);
}

void TransactionalState::BumpPathAndAncestors(std::string_view path, uint64 newVersion)
{
    std::size_t slashPosition = path.find('/');
    while (slashPosition != std::string_view::npos)
    {
        m_NodeVersions.insert_or_assign(std::string(path.substr(0u, slashPosition)), newVersion);
        slashPosition = path.find('/', slashPosition + 1u);
    }
    m_NodeVersions.insert_or_assign(std::string(path), newVersion);
}

void TransactionalState::DispatchListeners(const std::vector<ChangeEvent>& events) const
{
    struct PendingNotification
    {
        ChangeListener Callback;
        std::vector<ChangeEvent> FilteredEvents;
    };

    std::vector<PendingNotification> notifications;
    notifications.reserve(m_Listeners.Size());
    for (const auto& [listenerId, entry] : m_Listeners)
    {
        (void)listenerId;
        std::vector<ChangeEvent> filtered;
        for (const ChangeEvent& event : events)
        {
            if (IsSubtreeMatch(entry.PathPrefix, event.Path))
                filtered.push_back(event);
        }
        if (!filtered.empty())
            notifications.push_back({entry.Callback, std::move(filtered)});
    }

    for (const PendingNotification& notification : notifications)
        notification.Callback(notification.FilteredEvents);
}

} // namespace GameEngine::Simulation
