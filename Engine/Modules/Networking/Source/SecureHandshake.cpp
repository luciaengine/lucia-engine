// Clean-room challenge-response UDP connection handshake state machine.

#include "Networking/SecureHandshake.h"

#include "Types/LittleEndianReader.h"
#include "Types/LittleEndianWriter.h"

#include <algorithm>
#include <cstring>

namespace GameEngine::Networking
{
namespace
{

constexpr uint32 kRequestHeaderBytes = 10u; // 1B prefix + 1B version + 8B LE protocolId
constexpr uint32 kDeniedPacketBytes = 11u;  // 1B prefix + 1B version + 8B LE protocolId + 1B reason

HandshakeResponse MakeResultResponse(HandshakeResult result)
{
    HandshakeResponse response{};
    response.Result = result;
    return response;
}

HandshakeResult MapTokenResult(ConnectTokenResult result)
{
    switch (result)
    {
    case ConnectTokenResult::Ok:
        return HandshakeResult::Ok;
    case ConnectTokenResult::ProtocolMismatch:
        return HandshakeResult::ProtocolMismatch;
    case ConnectTokenResult::Expired:
        return HandshakeResult::TokenExpired;
    case ConnectTokenResult::AuthenticationFailed:
        return HandshakeResult::TokenAuthenticationFailed;
    case ConnectTokenResult::AddressNotAllowed:
        return HandshakeResult::TokenAddressNotAllowed;
    case ConnectTokenResult::Replayed:
        return HandshakeResult::TokenReplayed;
    case ConnectTokenResult::InvalidToken:
    case ConnectTokenResult::InvalidAddressList:
        return HandshakeResult::TokenInvalid;
    }
    return HandshakeResult::TokenInvalid;
}

void BuildConnectionRequestPacket(const SealedConnectToken& token, std::vector<uint8>& outPacket)
{
    std::vector<uint8> serializedToken;
    SerializeSealedConnectToken(token, serializedToken);

    outPacket.clear();
    outPacket.reserve(kRequestHeaderBytes + serializedToken.size());
    LittleEndianWriter writer(outPacket);
    writer.Write<uint8>(EncodePacketPrefix(SecurePacketType::ConnectionRequest, 1u));
    writer.Write<uint8>(token.ProtocolVersion);
    writer.Write<uint64>(token.ProtocolId);
    outPacket.insert(outPacket.end(), serializedToken.begin(), serializedToken.end());
}

void BuildDeniedPacket(uint8 protocolVersion,
                       uint64 protocolId,
                       HandshakeResult reason,
                       std::vector<uint8>& outPacket)
{
    outPacket.clear();
    outPacket.reserve(kDeniedPacketBytes);
    LittleEndianWriter writer(outPacket);
    writer.Write<uint8>(EncodePacketPrefix(SecurePacketType::ConnectionDenied, 1u));
    writer.Write<uint8>(protocolVersion);
    writer.Write<uint64>(protocolId);
    writer.Write<uint8>(static_cast<uint8>(reason));
}

bool ParseDeniedPacket(std::span<const uint8> packet,
                       uint8 expectedProtocolVersion,
                       uint64 expectedProtocolId,
                       HandshakeResult& outReason)
{
    LittleEndianReader reader(packet);
    uint8 prefix = 0u;
    uint8 version = 0u;
    uint64 protocolId = 0u;
    uint8 reason = 0u;
    if (!reader.Read(prefix) || !reader.Read(version) || !reader.Read(protocolId) ||
        !reader.Read(reason) || !reader.AtEnd())
    {
        return false;
    }
    if (version != expectedProtocolVersion || protocolId != expectedProtocolId)
    {
        return false;
    }
    outReason = static_cast<HandshakeResult>(reason);
    return true;
}

} // namespace

SecureHandshakeServer::SecureHandshakeServer(const SecureHandshakeConfig& config)
    : m_Config(config), m_TokenReplayCache(config.TokenReplayCapacity)
{
    const uint32 slotCount = std::max<uint32>(1u, m_Config.MaxSlots);
    m_Slots.resize(slotCount);
    for (uint32 i = 0u; i < slotCount; ++i)
    {
        m_Slots[i].SlotIndex = i;
    }
}

void SecureHandshakeServer::PruneExpiredChallenges(uint64 currentTimeMs)
{
    m_PendingChallenges.EraseIf([currentTimeMs](const std::string&, const PendingChallenge& challenge) {
        return currentTimeMs >= challenge.ExpireTimeMs;
    });
}

HandshakeResponse SecureHandshakeServer::HandlePacket(std::string_view senderAddress,
                                                      std::span<const uint8> packet,
                                                      uint64 currentTimeMs,
                                                      uint64 currentTimestampSec)
{
    if (packet.empty())
    {
        return MakeResultResponse(HandshakeResult::MalformedPacket);
    }

    SecurePacketType type = SecurePacketType::ConnectionPayload;
    uint8 sequenceBytes = 0u;
    if (!DecodePacketPrefix(packet[0], type, sequenceBytes))
    {
        return MakeResultResponse(HandshakeResult::MalformedPacket);
    }

    switch (type)
    {
    case SecurePacketType::ConnectionRequest:
        PruneExpiredChallenges(currentTimeMs);
        return HandleConnectionRequest(senderAddress, packet, currentTimeMs, currentTimestampSec);
    case SecurePacketType::ConnectionChallengeResponse:
        return HandleChallengeResponse(senderAddress, packet, currentTimeMs);
    default:
        return MakeResultResponse(HandshakeResult::MalformedPacket);
    }
}

HandshakeResponse SecureHandshakeServer::HandleConnectionRequest(std::string_view senderAddress,
                                                                 std::span<const uint8> packet,
                                                                 uint64 currentTimeMs,
                                                                 uint64 currentTimestampSec)
{
    LittleEndianReader reader(packet);
    uint8 prefix = 0u;
    uint8 protocolVersion = 0u;
    uint64 protocolId = 0u;
    if (!reader.Read(prefix) || !reader.Read(protocolVersion) || !reader.Read(protocolId))
    {
        return MakeResultResponse(HandshakeResult::MalformedPacket);
    }
    if (protocolVersion != m_Config.ProtocolVersion || protocolId != m_Config.ProtocolId)
    {
        return MakeDeniedResponse(HandshakeResult::ProtocolMismatch);
    }

    SealedConnectToken sealedToken{};
    if (!DeserializeSealedConnectToken(packet.subspan(reader.Offset()), sealedToken))
    {
        return MakeDeniedResponse(HandshakeResult::TokenInvalid);
    }

    ConnectTokenPayload payload{};
    const ConnectTokenResult openResult = OpenConnectToken(sealedToken,
                                                           m_Config.PrivateKey,
                                                           m_Config.ProtocolVersion,
                                                           m_Config.ProtocolId,
                                                           currentTimestampSec,
                                                           payload);
    if (openResult != ConnectTokenResult::Ok)
    {
        return MakeDeniedResponse(MapTokenResult(openResult));
    }

    if (!IsServerAddressAllowed(payload, m_Config.ServerAddress))
    {
        return MakeDeniedResponse(HandshakeResult::TokenAddressNotAllowed);
    }

    if (FindSlotByAddress(senderAddress) != nullptr)
    {
        return MakeDeniedResponse(HandshakeResult::AlreadyConnected);
    }

    if (FindFreeSlot() == kInvalidServerSlotIndex)
    {
        return MakeDeniedResponse(HandshakeResult::ServerFull);
    }

    NetAuthTag tokenTag{};
    if (!ExtractConnectTokenTag(sealedToken, tokenTag) ||
        !m_TokenReplayCache.TryConsume(tokenTag, sealedToken.ExpireTimestampSec, currentTimestampSec))
    {
        return MakeDeniedResponse(HandshakeResult::TokenReplayed);
    }

    const std::string addressKey(senderAddress);
    if (!m_PendingChallenges.Contains(addressKey) &&
        m_PendingChallenges.Size() >= m_Config.MaxPendingChallenges)
    {
        return MakeDeniedResponse(HandshakeResult::ServerFull);
    }

    PendingChallenge challenge{};
    challenge.ChallengeSequence = m_NextChallengeSequence++;
    if (!FillSecureRandomBytes(challenge.Salt))
    {
        return MakeDeniedResponse(HandshakeResult::TokenInvalid);
    }
    challenge.ClientId = payload.ClientId;
    challenge.ClientToServerKey = payload.ClientToServerKey;
    challenge.ServerToClientKey = payload.ServerToClientKey;
    challenge.UserData = payload.UserData;
    challenge.ExpireTimeMs = currentTimeMs + m_Config.ChallengeTimeoutMs;
    challenge.NextServerSequence = 2u;

    std::vector<uint8> challengePayload;
    challengePayload.reserve(8u + kChallengeTokenSaltBytes);
    LittleEndianWriter payloadWriter(challengePayload);
    payloadWriter.Write<uint64>(challenge.ChallengeSequence);
    challengePayload.insert(challengePayload.end(), challenge.Salt.begin(), challenge.Salt.end());

    SecurePacketHeader header{};
    header.ProtocolVersion = m_Config.ProtocolVersion;
    header.ProtocolId = m_Config.ProtocolId;
    header.Type = SecurePacketType::ConnectionChallenge;
    header.Sequence = 1u;

    HandshakeResponse response{};
    if (!SealPacket(header, challenge.ServerToClientKey, challengePayload, response.OutgoingPacket))
    {
        return MakeDeniedResponse(HandshakeResult::TokenInvalid);
    }

    m_PendingChallenges.InsertOrAssign(addressKey, challenge);
    response.Result = HandshakeResult::Ok;
    response.HasOutgoingPacket = true;
    response.ClientId = challenge.ClientId;
    return response;
}

HandshakeResponse SecureHandshakeServer::HandleChallengeResponse(std::string_view senderAddress,
                                                                 std::span<const uint8> packet,
                                                                 uint64 currentTimeMs)
{
    const std::string addressKey(senderAddress);
    PendingChallenge* foundChallenge = m_PendingChallenges.Find(addressKey);
    if (foundChallenge == nullptr)
    {
        return MakeResultResponse(HandshakeResult::ChallengeNotFound);
    }

    const PendingChallenge challenge = *foundChallenge;
    if (currentTimeMs >= challenge.ExpireTimeMs)
    {
        m_PendingChallenges.Erase(addressKey);
        return MakeDeniedResponse(HandshakeResult::ChallengeExpired);
    }

    OpenedPacket opened{};
    if (!OpenPacket(packet,
                    m_Config.ProtocolVersion,
                    m_Config.ProtocolId,
                    challenge.ClientToServerKey,
                    opened) ||
        opened.Header.Type != SecurePacketType::ConnectionChallengeResponse)
    {
        return MakeResultResponse(HandshakeResult::ChallengeAuthenticationFailed);
    }

    LittleEndianReader reader(opened.Payload);
    uint64 echoedSequence = 0u;
    const uint8* echoedSalt = nullptr;
    if (!reader.Read(echoedSequence) || !reader.Take(kChallengeTokenSaltBytes, echoedSalt) ||
        !reader.AtEnd())
    {
        return MakeResultResponse(HandshakeResult::MalformedPacket);
    }

    if (echoedSequence != challenge.ChallengeSequence ||
        !ConstantTimeEquals(std::span<const uint8>(echoedSalt, kChallengeTokenSaltBytes),
                            challenge.Salt))
    {
        return MakeResultResponse(HandshakeResult::ChallengeMismatch);
    }

    // Challenge is single-use once verified.
    m_PendingChallenges.Erase(addressKey);

    if (FindSlotByAddress(senderAddress) != nullptr)
    {
        return MakeDeniedResponse(HandshakeResult::AlreadyConnected);
    }

    const uint32 slotIndex = FindFreeSlot();
    if (slotIndex == kInvalidServerSlotIndex)
    {
        return MakeDeniedResponse(HandshakeResult::ServerFull);
    }

    ServerClientSlot& slot = m_Slots[slotIndex];
    slot.State = ServerSlotState::Connected;
    slot.SlotIndex = slotIndex;
    slot.ClientId = challenge.ClientId;
    slot.ClientAddress = addressKey;
    slot.ClientToServerKey = challenge.ClientToServerKey;
    slot.ServerToClientKey = challenge.ServerToClientKey;
    slot.UserData = challenge.UserData;
    slot.Replay.Reset();
    slot.Replay.RecordAuthenticated(opened.Header.Sequence);

    std::vector<uint8> ackPayload;
    ackPayload.reserve(12u);
    LittleEndianWriter ackWriter(ackPayload);
    ackWriter.Write<uint32>(slotIndex);
    ackWriter.Write<uint64>(slot.ClientId);

    SecurePacketHeader ackHeader{};
    ackHeader.ProtocolVersion = m_Config.ProtocolVersion;
    ackHeader.ProtocolId = m_Config.ProtocolId;
    ackHeader.Type = SecurePacketType::ConnectionKeepAlive;
    ackHeader.Sequence = challenge.NextServerSequence;

    HandshakeResponse response{};
    response.Result = HandshakeResult::Ok;
    response.HasOutgoingPacket =
        SealPacket(ackHeader, slot.ServerToClientKey, ackPayload, response.OutgoingPacket);
    response.AssignedSlotIndex = slotIndex;
    response.ClientId = slot.ClientId;
    return response;
}

HandshakeResponse SecureHandshakeServer::MakeDeniedResponse(HandshakeResult reason) const
{
    HandshakeResponse response{};
    response.Result = reason;
    response.HasOutgoingPacket = true;
    BuildDeniedPacket(m_Config.ProtocolVersion, m_Config.ProtocolId, reason, response.OutgoingPacket);
    return response;
}

uint32 SecureHandshakeServer::FindFreeSlot() const
{
    for (uint32 i = 0u; i < static_cast<uint32>(m_Slots.size()); ++i)
    {
        if (m_Slots[i].State == ServerSlotState::Empty)
        {
            return i;
        }
    }
    return kInvalidServerSlotIndex;
}

bool SecureHandshakeServer::DisconnectClient(uint32 slotIndex)
{
    if (slotIndex >= m_Slots.size() || m_Slots[slotIndex].State != ServerSlotState::Connected)
    {
        return false;
    }
    m_Slots[slotIndex] = ServerClientSlot{};
    m_Slots[slotIndex].SlotIndex = slotIndex;
    return true;
}

const ServerClientSlot* SecureHandshakeServer::GetSlot(uint32 slotIndex) const
{
    if (slotIndex >= m_Slots.size())
    {
        return nullptr;
    }
    return &m_Slots[slotIndex];
}

const ServerClientSlot* SecureHandshakeServer::FindSlotByAddress(std::string_view clientAddress) const
{
    for (const ServerClientSlot& slot : m_Slots)
    {
        if (slot.State == ServerSlotState::Connected && slot.ClientAddress == clientAddress)
        {
            return &slot;
        }
    }
    return nullptr;
}

uint32 SecureHandshakeServer::GetConnectedClientCount() const
{
    uint32 count = 0u;
    for (const ServerClientSlot& slot : m_Slots)
    {
        if (slot.State == ServerSlotState::Connected)
        {
            ++count;
        }
    }
    return count;
}

uint32 SecureHandshakeServer::GetPendingChallengeCount() const
{
    return static_cast<uint32>(m_PendingChallenges.Size());
}

bool SecureHandshakeClient::BeginConnect(const SealedConnectToken& token,
                                         const NetKey& clientToServerKey,
                                         const NetKey& serverToClientKey,
                                         std::vector<uint8>& outRequestPacket)
{
    Reset();
    m_ProtocolVersion = token.ProtocolVersion;
    m_ProtocolId = token.ProtocolId;
    m_ClientToServerKey = clientToServerKey;
    m_ServerToClientKey = serverToClientKey;
    m_State = ClientHandshakeState::SendingRequest;
    BuildConnectionRequestPacket(token, outRequestPacket);
    return true;
}

HandshakeResponse SecureHandshakeClient::HandlePacket(std::span<const uint8> packet)
{
    if (packet.empty())
    {
        return MakeResultResponse(HandshakeResult::MalformedPacket);
    }

    SecurePacketType type = SecurePacketType::ConnectionPayload;
    uint8 sequenceBytes = 0u;
    if (!DecodePacketPrefix(packet[0], type, sequenceBytes))
    {
        return MakeResultResponse(HandshakeResult::MalformedPacket);
    }

    if (type == SecurePacketType::ConnectionDenied)
    {
        HandshakeResult reason = HandshakeResult::MalformedPacket;
        if (!ParseDeniedPacket(packet, m_ProtocolVersion, m_ProtocolId, reason))
        {
            return MakeResultResponse(HandshakeResult::MalformedPacket);
        }
        m_State = ClientHandshakeState::Denied;
        m_DenialReason = reason;
        return MakeResultResponse(reason);
    }

    if (m_State != ClientHandshakeState::SendingRequest &&
        m_State != ClientHandshakeState::SendingChallengeResponse)
    {
        return MakeResultResponse(HandshakeResult::InvalidState);
    }

    SecurePacketHeader peeked{};
    uint32 bodyOffset = 0u;
    if (!PeekPacketHeader(packet, m_ProtocolVersion, m_ProtocolId, peeked, bodyOffset))
    {
        return MakeResultResponse(HandshakeResult::MalformedPacket);
    }
    if (m_ServerReplay.IsDuplicateOrTooOld(peeked.Sequence))
    {
        return MakeResultResponse(HandshakeResult::ChallengeAuthenticationFailed);
    }

    OpenedPacket opened{};
    if (!OpenPacket(packet, m_ProtocolVersion, m_ProtocolId, m_ServerToClientKey, opened))
    {
        return MakeResultResponse(HandshakeResult::ChallengeAuthenticationFailed);
    }
    m_ServerReplay.RecordAuthenticated(opened.Header.Sequence);

    if (opened.Header.Type == SecurePacketType::ConnectionChallenge &&
        m_State == ClientHandshakeState::SendingRequest)
    {
        if (opened.Payload.size() != 8u + kChallengeTokenSaltBytes)
        {
            return MakeResultResponse(HandshakeResult::MalformedPacket);
        }

        SecurePacketHeader replyHeader{};
        replyHeader.ProtocolVersion = m_ProtocolVersion;
        replyHeader.ProtocolId = m_ProtocolId;
        replyHeader.Type = SecurePacketType::ConnectionChallengeResponse;
        replyHeader.Sequence = m_NextClientSequence++;

        HandshakeResponse response{};
        if (!SealPacket(replyHeader, m_ClientToServerKey, opened.Payload, response.OutgoingPacket))
        {
            return MakeResultResponse(HandshakeResult::ChallengeAuthenticationFailed);
        }
        m_State = ClientHandshakeState::SendingChallengeResponse;
        response.Result = HandshakeResult::Ok;
        response.HasOutgoingPacket = true;
        return response;
    }

    if (opened.Header.Type == SecurePacketType::ConnectionKeepAlive &&
        m_State == ClientHandshakeState::SendingChallengeResponse)
    {
        LittleEndianReader reader(opened.Payload);
        uint32 slotIndex = kInvalidServerSlotIndex;
        uint64 clientId = 0u;
        if (!reader.Read(slotIndex) || !reader.Read(clientId) || !reader.AtEnd())
        {
            return MakeResultResponse(HandshakeResult::MalformedPacket);
        }
        m_AssignedSlotIndex = slotIndex;
        m_ClientId = clientId;
        m_State = ClientHandshakeState::Connected;

        HandshakeResponse response{};
        response.Result = HandshakeResult::Ok;
        response.AssignedSlotIndex = slotIndex;
        response.ClientId = clientId;
        return response;
    }

    return MakeResultResponse(HandshakeResult::InvalidState);
}

void SecureHandshakeClient::Reset()
{
    m_State = ClientHandshakeState::Idle;
    m_DenialReason = HandshakeResult::Ok;
    m_ProtocolVersion = 1u;
    m_ProtocolId = 0u;
    m_ClientToServerKey.fill(0u);
    m_ServerToClientKey.fill(0u);
    m_NextClientSequence = 1u;
    m_AssignedSlotIndex = kInvalidServerSlotIndex;
    m_ClientId = 0u;
    m_ServerReplay.Reset();
}

} // namespace GameEngine::Networking
