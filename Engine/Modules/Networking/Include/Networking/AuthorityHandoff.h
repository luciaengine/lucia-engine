// Clean-room live authority handoff state machine for migrating entity/block
// ownership across server nodes with monotonically versioned epochs.

#pragma once

#include "Types/FlatMap.h"
#include "Types/Types.h"

#include <vector>

namespace GameEngine::Networking
{

using NodeId = uint32;
using AuthorityBlockId = uint64;

inline constexpr NodeId kInvalidNodeId = 0u;

enum class HandoffState : uint8
{
    Idle = 0u,
    Reserved = 1u,
    Committed = 2u,
    Aborted = 3u,
};

enum class HandoffError : uint8
{
    None = 0u,
    BlockNotFound = 1u,
    BlockAlreadyExists = 2u,
    InvalidState = 3u,
    WrongOwner = 4u,
    SameSourceAndTarget = 5u,
    InvalidTarget = 6u,
    EpochMismatch = 7u,
    StaleEpoch = 8u,
    ReservationMismatch = 9u,
    ReservationExpired = 10u,
    AlreadyReserved = 11u,
    RejectedByTarget = 12u,
};

struct AuthorityBlockRecord
{
    AuthorityBlockId BlockId = 0u;
    NodeId OwnerNode = kInvalidNodeId;
    uint64 Epoch = 0u;
    HandoffState State = HandoffState::Idle;
    NodeId PendingTargetNode = kInvalidNodeId;
    uint64 ReservedEpoch = 0u;
    uint64 ReservationId = 0u;
    float64 ReservationDeadlineSec = 0.0;
    HandoffError LastAbortReason = HandoffError::None;
};

struct HandoffResult
{
    bool Succeeded = false;
    HandoffError Error = HandoffError::None;
    HandoffState State = HandoffState::Idle;
    NodeId OwnerNode = kInvalidNodeId;
    uint64 Epoch = 0u;
    uint64 ReservationId = 0u;
};

/// Two-phase authority migration coordinator:
/// `Idle -> Reserved -> Committed` (or `Aborted` on rejection/timeout).
/// Every committed migration strictly increments the block's epoch so stale writes
/// from former owners are rejected deterministically.
class AuthorityHandoffManager
{
  public:
    explicit AuthorityHandoffManager(float64 defaultReservationTimeoutSec = 2.0);

    void Reset();

    /// Registers a block under `initialOwner` with monotonic `initialEpoch` (>= 1).
    bool RegisterBlock(AuthorityBlockId blockId,
                       NodeId initialOwner,
                       uint64 initialEpoch = 1u);

    bool UnregisterBlock(AuthorityBlockId blockId);

    /// Reserves a block for migration from `sourceOwner` to `targetOwner`.
    /// Passing `timeoutSec <= 0.0` uses the manager's default timeout.
    HandoffResult Reserve(AuthorityBlockId blockId,
                          NodeId sourceOwner,
                          NodeId targetOwner,
                          float64 nowSec,
                          float64 timeoutSec = 0.0);

    /// Commits a pending reservation, transferring ownership and incrementing the epoch.
    /// Automatically aborts with `ReservationExpired` if `nowSec >= deadline`.
    HandoffResult Commit(AuthorityBlockId blockId,
                         uint64 reservationId,
                         uint64 expectedEpoch,
                         float64 nowSec);

    /// Aborts a pending reservation, keeping ownership and epoch on the source node.
    HandoffResult Abort(AuthorityBlockId blockId,
                        uint64 reservationId,
                        HandoffError reason = HandoffError::RejectedByTarget);

    /// Returns a settled block (`Committed` or `Aborted`) back to `Idle`.
    bool AcknowledgeSettled(AuthorityBlockId blockId);

    /// Scans all reserved blocks and aborts any whose reservation deadline has passed.
    std::vector<AuthorityBlockId> ExpireTimedOutReservations(float64 nowSec);

    /// Validates whether `(writerNode, writeEpoch)` holds live authority over `blockId`.
    HandoffError ValidateWrite(AuthorityBlockId blockId,
                               NodeId writerNode,
                               uint64 writeEpoch) const;

    /// Same as `ValidateWrite`, additionally incrementing stale-write rejection telemetry.
    bool AuthorizeWrite(AuthorityBlockId blockId,
                        NodeId writerNode,
                        uint64 writeEpoch,
                        HandoffError* outError = nullptr);

    const AuthorityBlockRecord* FindBlock(AuthorityBlockId blockId) const;
    uint64 GetBlockCount() const { return static_cast<uint64>(m_Blocks.Size()); }
    uint64 GetCommittedCount() const { return m_CommittedCount; }
    uint64 GetAbortedCount() const { return m_AbortedCount; }
    uint64 GetRejectedWriteCount() const { return m_RejectedWriteCount; }

  private:
    HandoffResult MakeError(HandoffError error, const AuthorityBlockRecord* record) const;

    float64 m_DefaultTimeoutSec = 2.0;
    uint64 m_NextReservationId = 1u;
    uint64 m_CommittedCount = 0u;
    uint64 m_AbortedCount = 0u;
    uint64 m_RejectedWriteCount = 0u;
    FlatMap<AuthorityBlockId, AuthorityBlockRecord> m_Blocks;
};

} // namespace GameEngine::Networking
