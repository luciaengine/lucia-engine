#pragma once

#include "Types/Types.h"

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::Networking
{

inline constexpr uint32 kStunMagicCookie = 0x2112A442u;
inline constexpr size_t kStunHeaderBytes = 20u;
inline constexpr size_t kStunTransactionIdBytes = 12u;

using StunTransactionId = std::array<uint8, kStunTransactionIdBytes>;

enum class StunMessageType : uint16
{
    BindingRequest = 0x0001u,
    BindingSuccessResponse = 0x0101u,
    BindingErrorResponse = 0x0111u,
};

/// Platform-independent IPv4/IPv6 transport endpoint (address bytes in network order, port in host order).
struct NetEndpointAddress
{
    enum class Family : uint8
    {
        Unknown = 0u,
        IPv4 = 1u,
        IPv6 = 2u,
    };

    Family AddressFamily = Family::Unknown;
    std::array<uint8, 16> Bytes{};
    uint16 Port = 0u;

    static NetEndpointAddress FromIPv4(uint8 a, uint8 b, uint8 c, uint8 d, uint16 port);
    static NetEndpointAddress FromIPv6(const std::array<uint8, 16>& bytes, uint16 port);
    bool IsValid() const { return AddressFamily != Family::Unknown && Port != 0u; }
    std::string Format() const;

    bool operator==(const NetEndpointAddress& other) const = default;
};

struct StunMessage
{
    StunMessageType Type = StunMessageType::BindingRequest;
    StunTransactionId TransactionId{};
    bool HasMappedAddress = false;
    NetEndpointAddress MappedAddress{};
    bool HasFingerprint = false;
    uint16 ErrorCode = 0u;
    std::string ErrorReason;
    std::string Software;
};

/// Pure RFC 5389 STUN Binding codec (zero socket or external dependencies).
/// Supports XOR-MAPPED-ADDRESS (IPv4 and IPv6), MAPPED-ADDRESS fallback,
/// SOFTWARE, ERROR-CODE, and CRC-32 FINGERPRINT verification.
class StunCodec
{
  public:
    static StunTransactionId GenerateTransactionId();

    /// Quick RFC 5389 demultiplex check (top two bits zero, >= 20 bytes, matching magic cookie).
    static bool IsStunPacket(std::span<const uint8> packet);

    static std::vector<uint8> EncodeBindingRequest(const StunTransactionId& transactionId,
                                                   bool includeFingerprint = false,
                                                   std::string_view software = {});

    static std::vector<uint8> EncodeBindingResponse(const StunTransactionId& transactionId,
                                                    const NetEndpointAddress& reflexiveAddress,
                                                    bool includeFingerprint = false);

    static std::vector<uint8> EncodeBindingErrorResponse(const StunTransactionId& transactionId,
                                                         uint16 errorCode,
                                                         std::string_view reason);

    static bool DecodeMessage(std::span<const uint8> packet,
                              StunMessage& outMessage,
                              const StunTransactionId* expectedTransactionId = nullptr);
};

enum class NatTraversalState : uint8
{
    Idle = 0u,
    GatheringReflexive = 1u,
    Punching = 2u,
    Connected = 3u,
    Failed = 4u,
};

struct NatTraversalConfig
{
    float64 StunRetryIntervalSec = 0.5;
    uint32 MaxStunAttempts = 5u;
    float64 PunchIntervalSec = 0.2;
    float64 PunchTimeoutSec = 10.0;
    float64 KeepaliveIntervalSec = 15.0;
};

struct NatOutgoingPacket
{
    enum class Kind : uint8
    {
        StunBindingRequest = 0u,
        PunchProbe = 1u,
        PunchAck = 2u,
        Keepalive = 3u,
    };

    Kind PacketKind = Kind::PunchProbe;
    NetEndpointAddress Destination{};
    std::vector<uint8> Payload;
};

/// Socket-agnostic STUN gathering and UDP hole-punch keepalive state machine.
/// Feed received datagrams into HandleIncomingPacket() and transmit packets returned by Update().
class NatPunchSession
{
  public:
    explicit NatPunchSession(const NatTraversalConfig& config = {});

    void Reset();
    void StartGathering(const NetEndpointAddress& stunServer, float64 nowSeconds);
    void StartPunching(std::span<const NetEndpointAddress> remoteCandidates,
                       uint64 sessionToken,
                       float64 nowSeconds);

    /// Consumes a STUN response or hole-punch packet. Returns true if the packet belonged to this session.
    bool HandleIncomingPacket(const NetEndpointAddress& from,
                              std::span<const uint8> payload,
                              float64 nowSeconds);

    /// Advances retries, hole-punch probes, timeouts, and keepalives, returning packets to transmit.
    std::vector<NatOutgoingPacket> Update(float64 nowSeconds);

    NatTraversalState State() const { return m_State; }
    bool HasReflexiveAddress() const { return m_HasReflexiveAddress; }
    const NetEndpointAddress& ReflexiveAddress() const { return m_ReflexiveAddress; }
    const NetEndpointAddress& ActivePeerEndpoint() const { return m_ActivePeerEndpoint; }
    const StunTransactionId& ActiveTransactionId() const { return m_TransactionId; }
    float64 LastReceivedSeconds() const { return m_LastReceivedSeconds; }
    uint32 StunAttemptsSent() const { return m_StunAttemptsSent; }

  private:
    std::vector<uint8> BuildPunchPacket(uint8 kindByte) const;

    NatTraversalConfig m_Config{};
    NatTraversalState m_State = NatTraversalState::Idle;
    NetEndpointAddress m_StunServer{};
    StunTransactionId m_TransactionId{};
    bool m_HasReflexiveAddress = false;
    NetEndpointAddress m_ReflexiveAddress{};
    std::vector<NetEndpointAddress> m_RemoteCandidates;
    uint64 m_SessionToken = 0ull;
    NetEndpointAddress m_ActivePeerEndpoint{};
    bool m_PeerConnectedConfirmed = false;
    uint32 m_StunAttemptsSent = 0u;
    float64 m_LastStunSentSeconds = -1.0;
    float64 m_PunchStartSeconds = 0.0;
    float64 m_LastPunchSentSeconds = -1.0;
    float64 m_LastKeepaliveSentSeconds = -1.0;
    float64 m_LastReceivedSeconds = 0.0;
    std::vector<NatOutgoingPacket> m_PendingImmediatePackets;
};

} // namespace GameEngine::Networking
