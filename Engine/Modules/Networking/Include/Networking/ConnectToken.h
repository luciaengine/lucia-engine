// Clean-room AEAD connect token authentication and single-use replay cache.
// Design inspired by mas-bandwidth/netcode (BSD-3-Clause,
// https://github.com/mas-bandwidth/netcode).

#pragma once

#include "Networking/NetCrypto.h"
#include "Types/Types.h"

#include <array>
#include <deque>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::Networking
{

inline constexpr uint32 kMaxConnectTokenServerAddresses = 8u;
inline constexpr uint32 kMaxConnectTokenAddressBytes = 64u;
inline constexpr uint32 kConnectTokenUserDataBytes = 256u;
inline constexpr uint32 kDefaultTokenReplayCacheCapacity = 256u;

enum class ConnectTokenResult : uint8
{
    Ok = 0u,
    InvalidToken = 1u,
    ProtocolMismatch = 2u,
    Expired = 3u,
    AuthenticationFailed = 4u,
    InvalidAddressList = 5u,
    AddressNotAllowed = 6u,
    Replayed = 7u,
};

struct ConnectTokenPayload
{
    uint8 ProtocolVersion = 1u;
    uint64 ProtocolId = 0u;
    uint64 ClientId = 0u;
    uint64 CreateTimestampSec = 0u;
    uint64 ExpireTimestampSec = 0u;
    NetKey ClientToServerKey{};
    NetKey ServerToClientKey{};
    std::vector<std::string> AllowedServerAddresses;
    std::array<uint8, kConnectTokenUserDataBytes> UserData{};
};

struct SealedConnectToken
{
    uint8 ProtocolVersion = 1u;
    uint64 ProtocolId = 0u;
    uint64 ExpireTimestampSec = 0u;
    NetNonce Nonce{};
    std::vector<uint8> CiphertextAndTag;
};

/// Encrypts a connect token using the backend/server shared private key.
/// If `explicitNonce` is null, a cryptographically secure random nonce is generated.
ConnectTokenResult SealConnectToken(const ConnectTokenPayload& payload,
                                    const NetKey& privateKey,
                                    SealedConnectToken& outToken,
                                    const NetNonce* explicitNonce = nullptr);

/// Verifies protocol metadata, expiry, AEAD authenticity, and payload bounds of a sealed token.
ConnectTokenResult OpenConnectToken(const SealedConnectToken& token,
                                    const NetKey& privateKey,
                                    uint8 expectedProtocolVersion,
                                    uint64 expectedProtocolId,
                                    uint64 currentTimestampSec,
                                    ConnectTokenPayload& outPayload);

/// Serializes a sealed connect token into a compact little-endian byte buffer.
void SerializeSealedConnectToken(const SealedConnectToken& token, std::vector<uint8>& outBytes);

/// Deserializes a sealed connect token from a byte span, verifying exact bounds.
bool DeserializeSealedConnectToken(std::span<const uint8> bytes, SealedConnectToken& outToken);

/// Extracts the 16-byte AEAD authentication tag used as the single-use replay identifier.
bool ExtractConnectTokenTag(const SealedConnectToken& token, NetAuthTag& outTag);

/// Returns true if `serverAddress` is listed in the token's allowlist.
bool IsServerAddressAllowed(const ConnectTokenPayload& payload, std::string_view serverAddress);

/// Bounded single-use cache that ensures a captured connect token can open at most one session.
class ConnectTokenReplayCache
{
  public:
    explicit ConnectTokenReplayCache(uint32 capacity = kDefaultTokenReplayCacheCapacity);

    /// Removes all entries whose expiration timestamp is <= `currentTimestampSec`.
    void PruneExpired(uint64 currentTimestampSec);

    /// Returns true if `tokenTag` is already present and unexpired at `currentTimestampSec`.
    bool Contains(const NetAuthTag& tokenTag, uint64 currentTimestampSec) const;

    /// Checks and inserts `tokenTag`. Evicts expired entries first, then oldest if at capacity.
    /// Returns false if the token tag was already consumed and is still active.
    bool TryConsume(const NetAuthTag& tokenTag,
                    uint64 expireTimestampSec,
                    uint64 currentTimestampSec);

    void Clear();

    uint32 GetEntryCount() const { return static_cast<uint32>(m_Entries.size()); }
    uint32 GetCapacity() const { return m_Capacity; }

  private:
    struct Entry
    {
        NetAuthTag Tag{};
        uint64 ExpireTimestampSec = 0u;
    };

    std::deque<Entry> m_Entries;
    uint32 m_Capacity = kDefaultTokenReplayCacheCapacity;
};

} // namespace GameEngine::Networking
