#include "Networking/NatTraversal.h"

#include "Networking/NetCrypto.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>

namespace GameEngine::Networking
{
namespace
{

constexpr uint16 kAttrMappedAddress = 0x0001u;
constexpr uint16 kAttrErrorCode = 0x0009u;
constexpr uint16 kAttrXorMappedAddress = 0x0020u;
constexpr uint16 kAttrSoftware = 0x8022u;
constexpr uint16 kAttrFingerprint = 0x8028u;

constexpr uint8 kStunFamilyIPv4 = 0x01u;
constexpr uint8 kStunFamilyIPv6 = 0x02u;
constexpr uint32 kStunFingerprintXor = 0x5354554Eu;

constexpr std::array<uint8, 4> kPunchMagic{'L', 'P', 'C', 'H'};
constexpr size_t kPunchPacketBytes = 13u; // 4B magic + 8B LE token + 1B kind
constexpr uint8 kPunchKindProbe = 1u;
constexpr uint8 kPunchKindAck = 2u;
constexpr uint8 kPunchKindKeepalive = 3u;

void WriteBe16(std::vector<uint8>& out, uint16 value)
{
    out.push_back(static_cast<uint8>((value >> 8u) & 0xFFu));
    out.push_back(static_cast<uint8>(value & 0xFFu));
}

void WriteBe32(std::vector<uint8>& out, uint32 value)
{
    out.push_back(static_cast<uint8>((value >> 24u) & 0xFFu));
    out.push_back(static_cast<uint8>((value >> 16u) & 0xFFu));
    out.push_back(static_cast<uint8>((value >> 8u) & 0xFFu));
    out.push_back(static_cast<uint8>(value & 0xFFu));
}

void PatchBe16(std::vector<uint8>& out, size_t offset, uint16 value)
{
    out[offset] = static_cast<uint8>((value >> 8u) & 0xFFu);
    out[offset + 1u] = static_cast<uint8>(value & 0xFFu);
}

uint16 ReadBe16(const uint8* ptr)
{
    return (static_cast<uint16>(ptr[0]) << 8u) | static_cast<uint16>(ptr[1]);
}

uint32 ReadBe32(const uint8* ptr)
{
    return (static_cast<uint32>(ptr[0]) << 24u) | (static_cast<uint32>(ptr[1]) << 16u) |
           (static_cast<uint32>(ptr[2]) << 8u) | static_cast<uint32>(ptr[3]);
}

uint64 ReadLe64(const uint8* ptr)
{
    uint64 value = 0ull;
    for (uint32 i = 0u; i < 8u; ++i)
        value |= static_cast<uint64>(ptr[i]) << (i * 8u);
    return value;
}

void WriteLe64(std::vector<uint8>& out, uint64 value)
{
    for (uint32 i = 0u; i < 8u; ++i)
        out.push_back(static_cast<uint8>((value >> (i * 8u)) & 0xFFu));
}

// IEEE 802.3 CRC-32 used by RFC 5389 STUN FINGERPRINT attribute.
uint32 ComputeCrc32(std::span<const uint8> bytes)
{
    uint32 crc = 0xFFFFFFFFu;
    for (uint8 b : bytes)
    {
        crc ^= static_cast<uint32>(b);
        for (uint32 bit = 0u; bit < 8u; ++bit)
        {
            const uint32 mask = 0u - (crc & 1u);
            crc = (crc >> 1u) ^ (0xEDB88320u & mask);
        }
    }
    return ~crc;
}

void AppendAttributePadding(std::vector<uint8>& out, size_t payloadLength)
{
    const size_t pad = (4u - (payloadLength % 4u)) % 4u;
    for (size_t i = 0u; i < pad; ++i)
        out.push_back(0u);
}

void WriteStunHeader(std::vector<uint8>& out,
                     StunMessageType type,
                     const StunTransactionId& transactionId)
{
    out.clear();
    out.reserve(64u);
    WriteBe16(out, static_cast<uint16>(type));
    WriteBe16(out, 0u); // Length patched once attributes are appended.
    WriteBe32(out, kStunMagicCookie);
    out.insert(out.end(), transactionId.begin(), transactionId.end());
}

void AppendFingerprint(std::vector<uint8>& packet)
{
    // Header length must already include the 8-byte FINGERPRINT attribute when computing CRC-32.
    const uint16 totalAttrLength = static_cast<uint16>((packet.size() - kStunHeaderBytes) + 8u);
    PatchBe16(packet, 2u, totalAttrLength);
    const uint32 crc = ComputeCrc32(packet) ^ kStunFingerprintXor;
    WriteBe16(packet, kAttrFingerprint);
    WriteBe16(packet, 4u);
    WriteBe32(packet, crc);
}

bool DecodeAddressAttribute(const uint8* value,
                            uint16 length,
                            bool xored,
                            const StunTransactionId& txId,
                            NetEndpointAddress& outAddr)
{
    if (length < 4u)
        return false;
    const uint8 family = value[1];
    uint16 port = ReadBe16(value + 2u);
    if (xored)
        port ^= static_cast<uint16>(kStunMagicCookie >> 16u);

    std::array<uint8, 4> cookieBytes{
        static_cast<uint8>((kStunMagicCookie >> 24u) & 0xFFu),
        static_cast<uint8>((kStunMagicCookie >> 16u) & 0xFFu),
        static_cast<uint8>((kStunMagicCookie >> 8u) & 0xFFu),
        static_cast<uint8>(kStunMagicCookie & 0xFFu),
    };

    if (family == kStunFamilyIPv4)
    {
        if (length != 8u)
            return false;
        NetEndpointAddress addr{};
        addr.AddressFamily = NetEndpointAddress::Family::IPv4;
        addr.Port = port;
        for (size_t i = 0u; i < 4u; ++i)
            addr.Bytes[i] = xored ? static_cast<uint8>(value[4u + i] ^ cookieBytes[i]) : value[4u + i];
        outAddr = addr;
        return true;
    }

    if (family == kStunFamilyIPv6)
    {
        if (length != 20u)
            return false;
        NetEndpointAddress addr{};
        addr.AddressFamily = NetEndpointAddress::Family::IPv6;
        addr.Port = port;
        for (size_t i = 0u; i < 4u; ++i)
            addr.Bytes[i] = xored ? static_cast<uint8>(value[4u + i] ^ cookieBytes[i]) : value[4u + i];
        for (size_t i = 0u; i < 12u; ++i)
            addr.Bytes[4u + i] = xored ? static_cast<uint8>(value[8u + i] ^ txId[i]) : value[8u + i];
        outAddr = addr;
        return true;
    }

    return false;
}

} // namespace

// ── NetEndpointAddress ───────────────────────────────────────────────────────

NetEndpointAddress NetEndpointAddress::FromIPv4(uint8 a, uint8 b, uint8 c, uint8 d, uint16 port)
{
    NetEndpointAddress addr{};
    addr.AddressFamily = Family::IPv4;
    addr.Bytes[0] = a;
    addr.Bytes[1] = b;
    addr.Bytes[2] = c;
    addr.Bytes[3] = d;
    addr.Port = port;
    return addr;
}

NetEndpointAddress NetEndpointAddress::FromIPv6(const std::array<uint8, 16>& bytes, uint16 port)
{
    NetEndpointAddress addr{};
    addr.AddressFamily = Family::IPv6;
    addr.Bytes = bytes;
    addr.Port = port;
    return addr;
}

std::string NetEndpointAddress::Format() const
{
    char buf[96]{};
    if (AddressFamily == Family::IPv4)
    {
        std::snprintf(buf, sizeof(buf), "%u.%u.%u.%u:%u",
                      static_cast<unsigned>(Bytes[0]), static_cast<unsigned>(Bytes[1]),
                      static_cast<unsigned>(Bytes[2]), static_cast<unsigned>(Bytes[3]),
                      static_cast<unsigned>(Port));
        return std::string(buf);
    }
    if (AddressFamily == Family::IPv6)
    {
        std::snprintf(buf, sizeof(buf), "[%02x%02x:%02x%02x:%02x%02x:%02x%02x:%02x%02x:%02x%02x:%02x%02x:%02x%02x]:%u",
                      Bytes[0], Bytes[1], Bytes[2], Bytes[3],
                      Bytes[4], Bytes[5], Bytes[6], Bytes[7],
                      Bytes[8], Bytes[9], Bytes[10], Bytes[11],
                      Bytes[12], Bytes[13], Bytes[14], Bytes[15],
                      static_cast<unsigned>(Port));
        return std::string(buf);
    }
    return {};
}

// ── StunCodec ────────────────────────────────────────────────────────────────

StunTransactionId StunCodec::GenerateTransactionId()
{
    StunTransactionId txId{};
    if (!FillSecureRandomBytes(txId))
    {
        // Deterministic fallback if OS entropy is unavailable (should never happen in production).
        static uint64 s_FallbackCounter = 0x51A7E2C39D4B0123ull;
        ++s_FallbackCounter;
        for (size_t i = 0u; i < txId.size(); ++i)
            txId[i] = static_cast<uint8>((s_FallbackCounter >> ((i % 8u) * 8u)) ^ (i * 0x3Du));
    }
    return txId;
}

bool StunCodec::IsStunPacket(std::span<const uint8> packet)
{
    if (packet.size() < kStunHeaderBytes)
        return false;
    if ((packet[0] & 0xC0u) != 0u)
        return false;
    return ReadBe32(packet.data() + 4u) == kStunMagicCookie;
}

std::vector<uint8> StunCodec::EncodeBindingRequest(const StunTransactionId& transactionId,
                                                   bool includeFingerprint,
                                                   std::string_view software)
{
    std::vector<uint8> packet;
    WriteStunHeader(packet, StunMessageType::BindingRequest, transactionId);

    if (!software.empty())
    {
        const size_t clampedLen = std::min<size_t>(software.size(), 128u);
        WriteBe16(packet, kAttrSoftware);
        WriteBe16(packet, static_cast<uint16>(clampedLen));
        packet.insert(packet.end(), software.begin(), software.begin() + static_cast<std::ptrdiff_t>(clampedLen));
        AppendAttributePadding(packet, clampedLen);
    }

    if (includeFingerprint)
        AppendFingerprint(packet);
    else
        PatchBe16(packet, 2u, static_cast<uint16>(packet.size() - kStunHeaderBytes));
    return packet;
}

std::vector<uint8> StunCodec::EncodeBindingResponse(const StunTransactionId& transactionId,
                                                    const NetEndpointAddress& reflexiveAddress,
                                                    bool includeFingerprint)
{
    if (reflexiveAddress.AddressFamily == NetEndpointAddress::Family::Unknown)
        return {};

    std::vector<uint8> packet;
    WriteStunHeader(packet, StunMessageType::BindingSuccessResponse, transactionId);

    const std::array<uint8, 4> cookieBytes{
        static_cast<uint8>((kStunMagicCookie >> 24u) & 0xFFu),
        static_cast<uint8>((kStunMagicCookie >> 16u) & 0xFFu),
        static_cast<uint8>((kStunMagicCookie >> 8u) & 0xFFu),
        static_cast<uint8>(kStunMagicCookie & 0xFFu),
    };
    const uint16 xPort = static_cast<uint16>(reflexiveAddress.Port ^ static_cast<uint16>(kStunMagicCookie >> 16u));

    WriteBe16(packet, kAttrXorMappedAddress);
    if (reflexiveAddress.AddressFamily == NetEndpointAddress::Family::IPv4)
    {
        WriteBe16(packet, 8u);
        packet.push_back(0u);
        packet.push_back(kStunFamilyIPv4);
        WriteBe16(packet, xPort);
        for (size_t i = 0u; i < 4u; ++i)
            packet.push_back(static_cast<uint8>(reflexiveAddress.Bytes[i] ^ cookieBytes[i]));
    }
    else
    {
        WriteBe16(packet, 20u);
        packet.push_back(0u);
        packet.push_back(kStunFamilyIPv6);
        WriteBe16(packet, xPort);
        for (size_t i = 0u; i < 4u; ++i)
            packet.push_back(static_cast<uint8>(reflexiveAddress.Bytes[i] ^ cookieBytes[i]));
        for (size_t i = 0u; i < 12u; ++i)
            packet.push_back(static_cast<uint8>(reflexiveAddress.Bytes[4u + i] ^ transactionId[i]));
    }

    if (includeFingerprint)
        AppendFingerprint(packet);
    else
        PatchBe16(packet, 2u, static_cast<uint16>(packet.size() - kStunHeaderBytes));
    return packet;
}

std::vector<uint8> StunCodec::EncodeBindingErrorResponse(const StunTransactionId& transactionId,
                                                         uint16 errorCode,
                                                         std::string_view reason)
{
    std::vector<uint8> packet;
    WriteStunHeader(packet, StunMessageType::BindingErrorResponse, transactionId);

    const uint16 clampedCode = std::clamp<uint16>(errorCode, 300u, 699u);
    const uint8 errClass = static_cast<uint8>(clampedCode / 100u);
    const uint8 errNumber = static_cast<uint8>(clampedCode % 100u);
    const size_t reasonLen = std::min<size_t>(reason.size(), 128u);
    const size_t attrLen = 4u + reasonLen;

    WriteBe16(packet, kAttrErrorCode);
    WriteBe16(packet, static_cast<uint16>(attrLen));
    packet.push_back(0u);
    packet.push_back(0u);
    packet.push_back(static_cast<uint8>(errClass & 0x07u));
    packet.push_back(errNumber);
    packet.insert(packet.end(), reason.begin(), reason.begin() + static_cast<std::ptrdiff_t>(reasonLen));
    AppendAttributePadding(packet, attrLen);

    PatchBe16(packet, 2u, static_cast<uint16>(packet.size() - kStunHeaderBytes));
    return packet;
}

bool StunCodec::DecodeMessage(std::span<const uint8> packet,
                              StunMessage& outMessage,
                              const StunTransactionId* expectedTransactionId)
{
    if (!IsStunPacket(packet))
        return false;

    const uint16 rawType = ReadBe16(packet.data());
    const uint16 msgLen = ReadBe16(packet.data() + 2u);
    if ((msgLen % 4u) != 0u || kStunHeaderBytes + static_cast<size_t>(msgLen) != packet.size())
        return false;

    if (rawType != static_cast<uint16>(StunMessageType::BindingRequest) &&
        rawType != static_cast<uint16>(StunMessageType::BindingSuccessResponse) &&
        rawType != static_cast<uint16>(StunMessageType::BindingErrorResponse))
    {
        return false;
    }

    StunMessage msg{};
    msg.Type = static_cast<StunMessageType>(rawType);
    std::memcpy(msg.TransactionId.data(), packet.data() + 8u, kStunTransactionIdBytes);
    if (expectedTransactionId != nullptr && msg.TransactionId != *expectedTransactionId)
        return false;

    bool hasXorMapped = false;
    size_t offset = kStunHeaderBytes;
    while (offset < packet.size())
    {
        if (offset + 4u > packet.size())
            return false;
        const uint16 attrType = ReadBe16(packet.data() + offset);
        const uint16 attrLen = ReadBe16(packet.data() + offset + 2u);
        const size_t valueOffset = offset + 4u;
        const size_t paddedLen = static_cast<size_t>(attrLen) + ((4u - (attrLen % 4u)) % 4u);
        if (valueOffset + paddedLen > packet.size())
            return false;

        const uint8* valuePtr = packet.data() + valueOffset;
        switch (attrType)
        {
        case kAttrXorMappedAddress:
        {
            NetEndpointAddress addr{};
            if (!DecodeAddressAttribute(valuePtr, attrLen, true, msg.TransactionId, addr))
                return false;
            msg.MappedAddress = addr;
            msg.HasMappedAddress = true;
            hasXorMapped = true;
            break;
        }
        case kAttrMappedAddress:
        {
            if (!hasXorMapped)
            {
                NetEndpointAddress addr{};
                if (!DecodeAddressAttribute(valuePtr, attrLen, false, msg.TransactionId, addr))
                    return false;
                msg.MappedAddress = addr;
                msg.HasMappedAddress = true;
            }
            break;
        }
        case kAttrSoftware:
            msg.Software.assign(reinterpret_cast<const char*>(valuePtr), attrLen);
            break;
        case kAttrErrorCode:
        {
            if (attrLen < 4u)
                return false;
            const uint16 errClass = static_cast<uint16>(valuePtr[2] & 0x07u);
            const uint16 errNumber = static_cast<uint16>(valuePtr[3]);
            msg.ErrorCode = static_cast<uint16>(errClass * 100u + errNumber);
            if (attrLen > 4u)
                msg.ErrorReason.assign(reinterpret_cast<const char*>(valuePtr + 4u), attrLen - 4u);
            break;
        }
        case kAttrFingerprint:
        {
            if (attrLen != 4u)
                return false;
            const uint32 expectedCrc = ReadBe32(valuePtr);
            const uint32 actualCrc =
                ComputeCrc32(packet.subspan(0u, offset)) ^ kStunFingerprintXor;
            if (expectedCrc != actualCrc)
                return false;
            msg.HasFingerprint = true;
            break;
        }
        default:
            break;
        }

        offset = valueOffset + paddedLen;
    }

    outMessage = std::move(msg);
    return true;
}

// ── NatPunchSession ──────────────────────────────────────────────────────────

NatPunchSession::NatPunchSession(const NatTraversalConfig& config) : m_Config(config)
{
    m_Config.StunRetryIntervalSec = std::max(0.05, m_Config.StunRetryIntervalSec);
    m_Config.MaxStunAttempts = std::max(1u, m_Config.MaxStunAttempts);
    m_Config.PunchIntervalSec = std::max(0.05, m_Config.PunchIntervalSec);
    m_Config.PunchTimeoutSec = std::max(0.5, m_Config.PunchTimeoutSec);
    m_Config.KeepaliveIntervalSec = std::max(1.0, m_Config.KeepaliveIntervalSec);
}

void NatPunchSession::Reset()
{
    m_State = NatTraversalState::Idle;
    m_StunServer = {};
    m_TransactionId = {};
    m_HasReflexiveAddress = false;
    m_ReflexiveAddress = {};
    m_RemoteCandidates.clear();
    m_SessionToken = 0ull;
    m_ActivePeerEndpoint = {};
    m_PeerConnectedConfirmed = false;
    m_StunAttemptsSent = 0u;
    m_LastStunSentSeconds = -1.0;
    m_PunchStartSeconds = 0.0;
    m_LastPunchSentSeconds = -1.0;
    m_LastKeepaliveSentSeconds = -1.0;
    m_LastReceivedSeconds = 0.0;
    m_PendingImmediatePackets.clear();
}

void NatPunchSession::StartGathering(const NetEndpointAddress& stunServer, float64 nowSeconds)
{
    Reset();
    if (!stunServer.IsValid())
    {
        m_State = NatTraversalState::Failed;
        return;
    }
    m_StunServer = stunServer;
    m_TransactionId = StunCodec::GenerateTransactionId();
    m_State = NatTraversalState::GatheringReflexive;
    m_LastStunSentSeconds = nowSeconds - m_Config.StunRetryIntervalSec;
}

void NatPunchSession::StartPunching(std::span<const NetEndpointAddress> remoteCandidates,
                                    uint64 sessionToken,
                                    float64 nowSeconds)
{
    m_RemoteCandidates.clear();
    for (const NetEndpointAddress& addr : remoteCandidates)
    {
        if (addr.IsValid())
            m_RemoteCandidates.push_back(addr);
    }
    if (m_RemoteCandidates.empty())
    {
        m_State = NatTraversalState::Failed;
        return;
    }

    m_SessionToken = sessionToken;
    m_ActivePeerEndpoint = {};
    m_PeerConnectedConfirmed = false;
    m_PunchStartSeconds = nowSeconds;
    m_LastPunchSentSeconds = nowSeconds - m_Config.PunchIntervalSec;
    m_State = NatTraversalState::Punching;
}

std::vector<uint8> NatPunchSession::BuildPunchPacket(uint8 kindByte) const
{
    std::vector<uint8> packet;
    packet.reserve(kPunchPacketBytes);
    packet.insert(packet.end(), kPunchMagic.begin(), kPunchMagic.end());
    WriteLe64(packet, m_SessionToken);
    packet.push_back(kindByte);
    return packet;
}

bool NatPunchSession::HandleIncomingPacket(const NetEndpointAddress& from,
                                           std::span<const uint8> payload,
                                           float64 nowSeconds)
{
    if (StunCodec::IsStunPacket(payload))
    {
        if (m_State != NatTraversalState::GatheringReflexive)
            return false;
        StunMessage msg{};
        if (!StunCodec::DecodeMessage(payload, msg, &m_TransactionId))
            return false;
        if (msg.Type == StunMessageType::BindingSuccessResponse && msg.HasMappedAddress)
        {
            m_HasReflexiveAddress = true;
            m_ReflexiveAddress = msg.MappedAddress;
            m_LastReceivedSeconds = nowSeconds;
            if (!m_RemoteCandidates.empty())
            {
                m_State = NatTraversalState::Punching;
                m_PunchStartSeconds = nowSeconds;
                m_LastPunchSentSeconds = nowSeconds - m_Config.PunchIntervalSec;
            }
            else
            {
                m_State = NatTraversalState::Idle;
            }
            return true;
        }
        if (msg.Type == StunMessageType::BindingErrorResponse)
        {
            m_State = NatTraversalState::Failed;
            return true;
        }
        return false;
    }

    if (payload.size() == kPunchPacketBytes &&
        std::memcmp(payload.data(), kPunchMagic.data(), kPunchMagic.size()) == 0)
    {
        const uint64 token = ReadLe64(payload.data() + kPunchMagic.size());
        if (token != m_SessionToken ||
            (m_State != NatTraversalState::Punching && m_State != NatTraversalState::Connected))
        {
            return false;
        }

        const uint8 kind = payload[kPunchMagic.size() + 8u];
        m_LastReceivedSeconds = nowSeconds;
        if (kind == kPunchKindProbe)
        {
            m_ActivePeerEndpoint = from;
            m_PendingImmediatePackets.push_back(NatOutgoingPacket{
                NatOutgoingPacket::Kind::PunchAck, from, BuildPunchPacket(kPunchKindAck)});
            return true;
        }
        if (kind == kPunchKindAck)
        {
            m_ActivePeerEndpoint = from;
            m_PeerConnectedConfirmed = true;
            m_State = NatTraversalState::Connected;
            m_LastKeepaliveSentSeconds = nowSeconds;
            return true;
        }
        if (kind == kPunchKindKeepalive)
        {
            if (m_State == NatTraversalState::Connected && from == m_ActivePeerEndpoint)
                return true;
            return false;
        }
    }

    return false;
}

std::vector<NatOutgoingPacket> NatPunchSession::Update(float64 nowSeconds)
{
    std::vector<NatOutgoingPacket> out = std::move(m_PendingImmediatePackets);
    m_PendingImmediatePackets.clear();

    switch (m_State)
    {
    case NatTraversalState::GatheringReflexive:
        if (nowSeconds - m_LastStunSentSeconds >= m_Config.StunRetryIntervalSec)
        {
            if (m_StunAttemptsSent >= m_Config.MaxStunAttempts)
            {
                m_State = NatTraversalState::Failed;
                break;
            }
            ++m_StunAttemptsSent;
            m_LastStunSentSeconds = nowSeconds;
            out.push_back(NatOutgoingPacket{
                NatOutgoingPacket::Kind::StunBindingRequest,
                m_StunServer,
                StunCodec::EncodeBindingRequest(m_TransactionId, true),
            });
        }
        break;

    case NatTraversalState::Punching:
        if (nowSeconds - m_PunchStartSeconds >= m_Config.PunchTimeoutSec)
        {
            m_State = NatTraversalState::Failed;
            break;
        }
        if (nowSeconds - m_LastPunchSentSeconds >= m_Config.PunchIntervalSec)
        {
            m_LastPunchSentSeconds = nowSeconds;
            const std::vector<uint8> probe = BuildPunchPacket(kPunchKindProbe);
            for (const NetEndpointAddress& candidate : m_RemoteCandidates)
                out.push_back(NatOutgoingPacket{NatOutgoingPacket::Kind::PunchProbe, candidate, probe});
        }
        break;

    case NatTraversalState::Connected:
        if (m_PeerConnectedConfirmed &&
            nowSeconds - m_LastKeepaliveSentSeconds >= m_Config.KeepaliveIntervalSec)
        {
            m_LastKeepaliveSentSeconds = nowSeconds;
            out.push_back(NatOutgoingPacket{
                NatOutgoingPacket::Kind::Keepalive,
                m_ActivePeerEndpoint,
                BuildPunchPacket(kPunchKindKeepalive),
            });
        }
        break;

    case NatTraversalState::Idle:
    case NatTraversalState::Failed:
    default:
        break;
    }

    return out;
}

} // namespace GameEngine::Networking
