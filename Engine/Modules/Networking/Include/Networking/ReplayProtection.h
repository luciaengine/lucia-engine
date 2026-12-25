// Clean-room sliding-window anti-replay protection for 64-bit packet sequences.
// Design inspired by mas-bandwidth/netcode (BSD-3-Clause,
// https://github.com/mas-bandwidth/netcode).

#pragma once

#include "Types/Types.h"

#include <array>

namespace GameEngine::Networking
{

/// Fixed 256-slot sliding window table storing full 64-bit authenticated sequence numbers.
/// Callers MUST query `IsDuplicateOrTooOld` before AEAD authentication and call
/// `RecordAuthenticated` ONLY after AEAD authentication succeeds.
class ReplayProtection
{
  public:
    static constexpr uint32 kWindowSize = 256u;

    ReplayProtection() = default;

    /// Returns true if `sequence` is already recorded or falls outside the 256-entry window
    /// behind the highest accepted sequence. Increments the rejected counter when returning true.
    bool IsDuplicateOrTooOld(uint64 sequence) const;

    /// Records `sequence` after packet authentication succeeds.
    /// Does not regress the highest accepted sequence if called with a stale value.
    void RecordAuthenticated(uint64 sequence);

    /// Clears all recorded sequence numbers and resets counters.
    void Reset();

    bool HasAcceptedAny() const { return m_HasAccepted; }
    uint64 GetHighestAcceptedSequence() const { return m_HighestSequence; }
    uint64 GetRejectedCount() const { return m_RejectedCount; }

  private:
    std::array<uint64, kWindowSize> m_Sequences{};
    std::array<bool, kWindowSize> m_Occupied{};
    uint64 m_HighestSequence = 0u;
    mutable uint64 m_RejectedCount = 0u;
    bool m_HasAccepted = false;
};

} // namespace GameEngine::Networking
