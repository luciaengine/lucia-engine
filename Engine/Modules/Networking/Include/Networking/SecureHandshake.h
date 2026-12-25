// Clean-room challenge-response UDP connection handshake state machine.
// Design inspired by mas-bandwidth/netcode (BSD-3-Clause,
// https://github.com/mas-bandwidth/netcode).

#pragma once

#include "Networking/ConnectToken.h"
#include "Networking/NetCrypto.h"
#include "Networking/ReplayProtection.h"
#include "Types/FlatMap.h"
#include "Types/Types.h"

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::Networking
{

inline constexpr uint64 kDefaultChallengeTimeoutMs = 5000u;
inline constexpr uint32 kDefaultMaxPendingChallenges = 64u;
inline constexpr uint32 kDefaultMaxServerSlots = 16u;
inline constexpr uint32 kChallengeTokenSaltBytes = 16u;
inline constexpr uint32 kInvalidServerSlotIndex = 0xffffffffu;

enum class HandshakeResult : uint8
{
    Ok = 0u,
    MalformedPacket = 1u,
    ProtocolMismatch = 2u,
    TokenInvalid = 3u,
    TokenExpired = 4u,
    TokenAuthenticationFailed = 5u,
    TokenAddressNotAllowed = 6u,
    TokenReplayed = 7u,
    ChallengeNotFound = 8u,
    ChallengeExpired = 9u,
    ChallengeMismatch = 10u,
    ChallengeAuthenticationFailed = 11u,
    ServerFull = 12u,
    AlreadyConnected = 13u,
    InvalidState = 14u,
};

enum class ClientHandshakeState : uint8
{
    Idle = 0u,
    SendingRequest = 1u,
    SendingChallengeResponse = 2u,
    Connected = 3u,
    Denied = 4u,
};

enum class ServerSlotState : uint8
{
    Empty = 0u,
    Connected = 1u,
};

struct SecureHandshakeConfig
{
    uint8 ProtocolVersion = 1u;
    uint64 ProtocolId = 0x4C554349414E4554ull;
    NetKey PrivateKey{};
    std::string ServerAddress;
    uint32 MaxSlots = kDefaultMaxServerSlots;
    uint32 MaxPendingChallenges = kDefaultMaxPendingChallenges;
    uint64 ChallengeTimeoutMs = kDefaultChallengeTimeoutMs;
    uint32 TokenReplayCapacity = kDefaultTokenReplayCacheCapacity;
};

struct ServerClientSlot
{
    ServerSlotState State = ServerSlotState::Empty;
    uint32 SlotIndex = kInvalidServerSlotIndex;
    uint64 ClientId = 0u;
    std::string ClientAddress;
    NetKey ClientToServerKey{};
    NetKey ServerToClientKey{};
    std::array<uint8, kConnectTokenUserDataBytes> UserData{};
    ReplayProtection Replay{};
};

struct HandshakeResponse
{
    HandshakeResult Result = HandshakeResult::MalformedPacket;
    bool HasOutgoingPacket = false;
    std::vector<uint8> OutgoingPacket;
    uint32 AssignedSlotIndex = kInvalidServerSlotIndex;
    uint64 ClientId = 0u;
};

/// Server-side UDP challenge-response handshake processor (transport-agnostic, deterministic time).
class SecureHandshakeServer
{
  public:
    explicit SecureHandshakeServer(const SecureHandshakeConfig& config);

    /// Removes pending challenges whose expiration time is <= `currentTimeMs`.
    void PruneExpiredChallenges(uint64 currentTimeMs);

    /// Processes an incoming handshake packet from `senderAddress` at `currentTimeMs`
    /// (`currentTimestampSec` is used for connect-token expiry checks).
    HandshakeResponse HandlePacket(std::string_view senderAddress,
                                   std::span<const uint8> packet,
                                   uint64 currentTimeMs,
                                   uint64 currentTimestampSec);

    bool DisconnectClient(uint32 slotIndex);
    const ServerClientSlot* GetSlot(uint32 slotIndex) const;
    const ServerClientSlot* FindSlotByAddress(std::string_view clientAddress) const;

    uint32 GetConnectedClientCount() const;
    uint32 GetPendingChallengeCount() const;

  private:
    struct PendingChallenge
    {
        uint64 ChallengeSequence = 0u;
        std::array<uint8, kChallengeTokenSaltBytes> Salt{};
        uint64 ClientId = 0u;
        NetKey ClientToServerKey{};
        NetKey ServerToClientKey{};
        std::array<uint8, kConnectTokenUserDataBytes> UserData{};
        uint64 ExpireTimeMs = 0u;
        uint64 NextServerSequence = 1u;
    };

    HandshakeResponse HandleConnectionRequest(std::string_view senderAddress,
                                              std::span<const uint8> packet,
                                              uint64 currentTimeMs,
                                              uint64 currentTimestampSec);
    HandshakeResponse HandleChallengeResponse(std::string_view senderAddress,
                                              std::span<const uint8> packet,
                                              uint64 currentTimeMs);
    HandshakeResponse MakeDeniedResponse(HandshakeResult reason) const;
    uint32 FindFreeSlot() const;

    SecureHandshakeConfig m_Config;
    ConnectTokenReplayCache m_TokenReplayCache;
    std::vector<ServerClientSlot> m_Slots;
    FlatMap<std::string, PendingChallenge> m_PendingChallenges;
    uint64 m_NextChallengeSequence = 1u;
};

/// Client-side UDP challenge-response handshake state machine.
class SecureHandshakeClient
{
  public:
    SecureHandshakeClient() = default;

    /// Initializes a connection attempt using a backend-issued sealed token and its session keys.
    bool BeginConnect(const SealedConnectToken& token,
                      const NetKey& clientToServerKey,
                      const NetKey& serverToClientKey,
                      std::vector<uint8>& outRequestPacket);

    /// Handles a server handshake response (`ConnectionChallenge`, `ConnectionKeepAlive`, or
    /// `ConnectionDenied`) and optionally produces the next outgoing handshake packet.
    HandshakeResponse HandlePacket(std::span<const uint8> packet);

    void Reset();

    ClientHandshakeState GetState() const { return m_State; }
    HandshakeResult GetDenialReason() const { return m_DenialReason; }
    uint32 GetAssignedSlotIndex() const { return m_AssignedSlotIndex; }
    uint64 GetClientId() const { return m_ClientId; }
    const NetKey& GetClientToServerKey() const { return m_ClientToServerKey; }
    const NetKey& GetServerToClientKey() const { return m_ServerToClientKey; }

  private:
    ClientHandshakeState m_State = ClientHandshakeState::Idle;
    HandshakeResult m_DenialReason = HandshakeResult::Ok;
    uint8 m_ProtocolVersion = 1u;
    uint64 m_ProtocolId = 0u;
    NetKey m_ClientToServerKey{};
    NetKey m_ServerToClientKey{};
    uint64 m_NextClientSequence = 1u;
    uint32 m_AssignedSlotIndex = kInvalidServerSlotIndex;
    uint64 m_ClientId = 0u;
    ReplayProtection m_ServerReplay{};
};

} // namespace GameEngine::Networking
