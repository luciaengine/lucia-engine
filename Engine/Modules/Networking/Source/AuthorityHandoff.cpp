#include "Networking/AuthorityHandoff.h"

namespace GameEngine::Networking
{

AuthorityHandoffManager::AuthorityHandoffManager(float64 defaultReservationTimeoutSec)
    : m_DefaultTimeoutSec(defaultReservationTimeoutSec > 0.0 ? defaultReservationTimeoutSec : 2.0)
{
}

void AuthorityHandoffManager::Reset()
{
    m_NextReservationId = 1u;
    m_CommittedCount = 0u;
    m_AbortedCount = 0u;
    m_RejectedWriteCount = 0u;
    m_Blocks.Clear();
}

HandoffResult AuthorityHandoffManager::MakeError(HandoffError error,
                                                 const AuthorityBlockRecord* record) const
{
    HandoffResult result{};
    result.Succeeded = false;
    result.Error = error;
    if (record != nullptr)
    {
        result.State = record->State;
        result.OwnerNode = record->OwnerNode;
        result.Epoch = record->Epoch;
        result.ReservationId = record->ReservationId;
    }
    return result;
}

bool AuthorityHandoffManager::RegisterBlock(AuthorityBlockId blockId,
                                            NodeId initialOwner,
                                            uint64 initialEpoch)
{
    if (initialOwner == kInvalidNodeId || initialEpoch == 0u)
    {
        return false;
    }
    if (m_Blocks.Contains(blockId))
    {
        return false;
    }

    AuthorityBlockRecord record{};
    record.BlockId = blockId;
    record.OwnerNode = initialOwner;
    record.Epoch = initialEpoch;
    record.State = HandoffState::Idle;
    m_Blocks.InsertOrAssign(blockId, record);
    return true;
}

bool AuthorityHandoffManager::UnregisterBlock(AuthorityBlockId blockId)
{
    return m_Blocks.Erase(blockId);
}

HandoffResult AuthorityHandoffManager::Reserve(AuthorityBlockId blockId,
                                               NodeId sourceOwner,
                                               NodeId targetOwner,
                                               float64 nowSec,
                                               float64 timeoutSec)
{
    AuthorityBlockRecord* record = m_Blocks.Find(blockId);
    if (record == nullptr)
    {
        return MakeError(HandoffError::BlockNotFound, nullptr);
    }
    if (targetOwner == kInvalidNodeId)
    {
        return MakeError(HandoffError::InvalidTarget, record);
    }
    if (sourceOwner == targetOwner)
    {
        return MakeError(HandoffError::SameSourceAndTarget, record);
    }
    if (record->State == HandoffState::Reserved)
    {
        return MakeError(HandoffError::AlreadyReserved, record);
    }
    if (record->OwnerNode != sourceOwner)
    {
        return MakeError(HandoffError::WrongOwner, record);
    }

    const float64 effectiveTimeout = (timeoutSec > 0.0) ? timeoutSec : m_DefaultTimeoutSec;
    record->State = HandoffState::Reserved;
    record->PendingTargetNode = targetOwner;
    record->ReservedEpoch = record->Epoch + 1u;
    record->ReservationId = m_NextReservationId++;
    record->ReservationDeadlineSec = nowSec + effectiveTimeout;
    record->LastAbortReason = HandoffError::None;

    HandoffResult result{};
    result.Succeeded = true;
    result.Error = HandoffError::None;
    result.State = record->State;
    result.OwnerNode = record->OwnerNode;
    result.Epoch = record->Epoch;
    result.ReservationId = record->ReservationId;
    return result;
}

HandoffResult AuthorityHandoffManager::Commit(AuthorityBlockId blockId,
                                              uint64 reservationId,
                                              uint64 expectedEpoch,
                                              float64 nowSec)
{
    AuthorityBlockRecord* record = m_Blocks.Find(blockId);
    if (record == nullptr)
    {
        return MakeError(HandoffError::BlockNotFound, nullptr);
    }
    if (record->State != HandoffState::Reserved)
    {
        return MakeError(HandoffError::InvalidState, record);
    }
    if (record->ReservationId != reservationId)
    {
        return MakeError(HandoffError::ReservationMismatch, record);
    }
    if (record->Epoch != expectedEpoch)
    {
        return MakeError(HandoffError::EpochMismatch, record);
    }

    if (nowSec >= record->ReservationDeadlineSec)
    {
        record->State = HandoffState::Aborted;
        record->PendingTargetNode = kInvalidNodeId;
        record->ReservedEpoch = 0u;
        record->ReservationId = 0u;
        record->ReservationDeadlineSec = 0.0;
        record->LastAbortReason = HandoffError::ReservationExpired;
        ++m_AbortedCount;
        return MakeError(HandoffError::ReservationExpired, record);
    }

    record->OwnerNode = record->PendingTargetNode;
    record->Epoch = record->ReservedEpoch;
    record->State = HandoffState::Committed;
    record->PendingTargetNode = kInvalidNodeId;
    record->ReservedEpoch = 0u;
    record->ReservationId = 0u;
    record->ReservationDeadlineSec = 0.0;
    record->LastAbortReason = HandoffError::None;
    ++m_CommittedCount;

    HandoffResult result{};
    result.Succeeded = true;
    result.Error = HandoffError::None;
    result.State = record->State;
    result.OwnerNode = record->OwnerNode;
    result.Epoch = record->Epoch;
    result.ReservationId = reservationId;
    return result;
}

HandoffResult AuthorityHandoffManager::Abort(AuthorityBlockId blockId,
                                             uint64 reservationId,
                                             HandoffError reason)
{
    AuthorityBlockRecord* record = m_Blocks.Find(blockId);
    if (record == nullptr)
    {
        return MakeError(HandoffError::BlockNotFound, nullptr);
    }
    if (record->State != HandoffState::Reserved)
    {
        return MakeError(HandoffError::InvalidState, record);
    }
    if (record->ReservationId != reservationId)
    {
        return MakeError(HandoffError::ReservationMismatch, record);
    }

    record->State = HandoffState::Aborted;
    record->PendingTargetNode = kInvalidNodeId;
    record->ReservedEpoch = 0u;
    record->ReservationId = 0u;
    record->ReservationDeadlineSec = 0.0;
    record->LastAbortReason = reason;
    ++m_AbortedCount;

    HandoffResult result{};
    result.Succeeded = true;
    result.Error = HandoffError::None;
    result.State = record->State;
    result.OwnerNode = record->OwnerNode;
    result.Epoch = record->Epoch;
    result.ReservationId = reservationId;
    return result;
}

bool AuthorityHandoffManager::AcknowledgeSettled(AuthorityBlockId blockId)
{
    AuthorityBlockRecord* record = m_Blocks.Find(blockId);
    if (record == nullptr)
    {
        return false;
    }
    if (record->State != HandoffState::Committed && record->State != HandoffState::Aborted)
    {
        return false;
    }

    record->State = HandoffState::Idle;
    return true;
}

std::vector<AuthorityBlockId> AuthorityHandoffManager::ExpireTimedOutReservations(float64 nowSec)
{
    std::vector<AuthorityBlockId> expired;
    for (auto& [blockId, record] : m_Blocks)
    {
        if (record.State == HandoffState::Reserved && nowSec >= record.ReservationDeadlineSec)
        {
            record.State = HandoffState::Aborted;
            record.PendingTargetNode = kInvalidNodeId;
            record.ReservedEpoch = 0u;
            record.ReservationId = 0u;
            record.ReservationDeadlineSec = 0.0;
            record.LastAbortReason = HandoffError::ReservationExpired;
            ++m_AbortedCount;
            expired.push_back(blockId);
        }
    }
    return expired;
}

HandoffError AuthorityHandoffManager::ValidateWrite(AuthorityBlockId blockId,
                                                    NodeId writerNode,
                                                    uint64 writeEpoch) const
{
    const AuthorityBlockRecord* record = m_Blocks.Find(blockId);
    if (record == nullptr)
    {
        return HandoffError::BlockNotFound;
    }
    if (writeEpoch < record->Epoch)
    {
        return HandoffError::StaleEpoch;
    }
    if (writeEpoch > record->Epoch)
    {
        return HandoffError::EpochMismatch;
    }
    if (writerNode != record->OwnerNode)
    {
        return HandoffError::WrongOwner;
    }
    return HandoffError::None;
}

bool AuthorityHandoffManager::AuthorizeWrite(AuthorityBlockId blockId,
                                             NodeId writerNode,
                                             uint64 writeEpoch,
                                             HandoffError* outError)
{
    const HandoffError error = ValidateWrite(blockId, writerNode, writeEpoch);
    if (outError != nullptr)
    {
        *outError = error;
    }
    if (error != HandoffError::None)
    {
        ++m_RejectedWriteCount;
        return false;
    }
    return true;
}

const AuthorityBlockRecord* AuthorityHandoffManager::FindBlock(AuthorityBlockId blockId) const
{
    return m_Blocks.Find(blockId);
}

} // namespace GameEngine::Networking
