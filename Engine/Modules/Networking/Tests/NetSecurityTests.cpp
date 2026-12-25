#include "Networking/ConnectToken.h"
#include "Networking/NetCrypto.h"
#include "Networking/ReplayProtection.h"
#include "Networking/SecureHandshake.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::Networking;

namespace
{

std::vector<uint8> HexToBytes(std::string_view hex)
{
    auto nibble = [](char c) -> uint8 {
        if (c >= '0' && c <= '9')
            return static_cast<uint8>(c - '0');
        if (c >= 'a' && c <= 'f')
            return static_cast<uint8>(10 + (c - 'a'));
        if (c >= 'A' && c <= 'F')
            return static_cast<uint8>(10 + (c - 'A'));
        return 0u;
    };

    std::vector<uint8> out;
    out.reserve(hex.size() / 2u);
    for (size_t i = 0u; i + 1u < hex.size(); i += 2u)
    {
        out.push_back(static_cast<uint8>((nibble(hex[i]) << 4u) | nibble(hex[i + 1u])));
    }
    return out;
}

NetKey MakeKey(uint8 seed)
{
    NetKey key{};
    for (uint32 i = 0u; i < kNetKeyBytes; ++i)
    {
        key[i] = static_cast<uint8>(seed + i * 7u);
    }
    return key;
}

ConnectTokenPayload MakeSampleTokenPayload(uint8 protocolVersion,
                                           uint64 protocolId,
                                           uint64 clientId,
                                           uint64 createSec,
                                           uint64 expireSec,
                                           std::string serverAddress = "127.0.0.1:40000")
{
    ConnectTokenPayload payload{};
    payload.ProtocolVersion = protocolVersion;
    payload.ProtocolId = protocolId;
    payload.ClientId = clientId;
    payload.CreateTimestampSec = createSec;
    payload.ExpireTimestampSec = expireSec;
    payload.ClientToServerKey = MakeKey(0x11u);
    payload.ServerToClientKey = MakeKey(0x55u);
    payload.AllowedServerAddresses.push_back(std::move(serverAddress));
    for (uint32 i = 0u; i < kConnectTokenUserDataBytes; ++i)
    {
        payload.UserData[i] = static_cast<uint8>((i * 13u + clientId) & 0xffu);
    }
    return payload;
}

} // namespace

// ── RFC 8439 Section 2.8.2 AEAD_CHACHA20_POLY1305 Test Vector ────────────────

TEST(NetCryptoTests, Rfc8439Section282TestVectorMatchesExactly)
{
    const std::vector<uint8> keyBytes =
        HexToBytes("808182838485868788898a8b8c8d8e8f909192939495969798999a9b9c9d9e9f");
    const std::vector<uint8> nonceBytes = HexToBytes("070000004041424344454647");
    const std::vector<uint8> aad = HexToBytes("50515253c0c1c2c3c4c5c6c7");
    const std::string_view message =
        "Ladies and Gentlemen of the class of '99: If I could offer you only one tip for the "
        "future, sunscreen would be it.";
    const std::vector<uint8> plaintext(message.begin(), message.end());

    const std::vector<uint8> expectedCiphertext = HexToBytes(
        "d31a8d34648e60db7b86afbc53ef7ec2a4aded51296e08fea9e2b5a736ee62d6"
        "3dbea45e8ca9671282fafb69da92728b1a71de0a9e060b2905d6a5b67ecd3b36"
        "92ddbd7f2d778b8c9803aee328091b58fab324e4fad675945585808b4831d7bc"
        "3ff4def08e4b7a9de576d26586cec64b6116");
    const std::vector<uint8> expectedTag = HexToBytes("1ae10b594f09e26a7e902ecbd0600691");

    NetKey key{};
    NetNonce nonce{};
    ASSERT_EQ(keyBytes.size(), key.size());
    ASSERT_EQ(nonceBytes.size(), nonce.size());
    std::copy(keyBytes.begin(), keyBytes.end(), key.begin());
    std::copy(nonceBytes.begin(), nonceBytes.end(), nonce.begin());

    std::vector<uint8> sealed;
    ASSERT_TRUE(ChaCha20Poly1305Encrypt(key, nonce, aad, plaintext, sealed));
    ASSERT_EQ(sealed.size(), expectedCiphertext.size() + expectedTag.size());

    std::vector<uint8> actualCiphertext(sealed.begin(),
                                        sealed.begin() + static_cast<std::ptrdiff_t>(expectedCiphertext.size()));
    std::vector<uint8> actualTag(sealed.begin() + static_cast<std::ptrdiff_t>(expectedCiphertext.size()),
                                 sealed.end());
    EXPECT_EQ(actualCiphertext, expectedCiphertext);
    EXPECT_EQ(actualTag, expectedTag);

    std::vector<uint8> decrypted;
    ASSERT_TRUE(ChaCha20Poly1305Decrypt(key, nonce, aad, sealed, decrypted));
    EXPECT_EQ(decrypted, plaintext);

    // Tampering with ciphertext, tag, or AAD must fail without overwriting output.
    std::vector<uint8> sentinel = {0xdeu, 0xadu, 0xbeu, 0xefu};
    std::vector<uint8> tampered = sealed;
    tampered[0] ^= 0x01u;
    EXPECT_FALSE(ChaCha20Poly1305Decrypt(key, nonce, aad, tampered, sentinel));
    EXPECT_EQ(sentinel, (std::vector<uint8>{0xdeu, 0xadu, 0xbeu, 0xefu}));

    tampered = sealed;
    tampered.back() ^= 0x80u;
    EXPECT_FALSE(ChaCha20Poly1305Decrypt(key, nonce, aad, tampered, sentinel));
    EXPECT_EQ(sentinel, (std::vector<uint8>{0xdeu, 0xadu, 0xbeu, 0xefu}));

    std::vector<uint8> tamperedAad = aad;
    tamperedAad[0] ^= 0x02u;
    EXPECT_FALSE(ChaCha20Poly1305Decrypt(key, nonce, tamperedAad, sealed, sentinel));
    EXPECT_EQ(sentinel, (std::vector<uint8>{0xdeu, 0xadu, 0xbeu, 0xefu}));
}

TEST(NetCryptoTests, EmptyPayloadAndAadRoundTripAndSecureRandom)
{
    const NetKey key = MakeKey(0x23u);
    const NetNonce nonce = MakeSequenceNonce(42u);
    std::vector<uint8> sealed;
    ASSERT_TRUE(ChaCha20Poly1305Encrypt(key, nonce, {}, {}, sealed));
    ASSERT_EQ(sealed.size(), kNetAuthTagBytes);

    std::vector<uint8> opened = {1u, 2u, 3u};
    ASSERT_TRUE(ChaCha20Poly1305Decrypt(key, nonce, {}, sealed, opened));
    EXPECT_TRUE(opened.empty());

    std::array<uint8, 32> randomA{};
    std::array<uint8, 32> randomB{};
    ASSERT_TRUE(FillSecureRandomBytes(randomA));
    ASSERT_TRUE(FillSecureRandomBytes(randomB));
    EXPECT_FALSE(ConstantTimeEquals(randomA, randomB));
    EXPECT_TRUE(ConstantTimeEquals(randomA, randomA));
}

TEST(NetCryptoTests, PacketFramingHandlesAllTrimmedSequenceLengthsAndRejectsTampering)
{
    const uint8 protocolVersion = 1u;
    const uint64 protocolId = 0x1122334455667788ull;
    const NetKey clientToServerKey = MakeKey(0x01u);
    const NetKey serverToClientKey = MakeKey(0x81u);
    const std::vector<uint8> payload = {10u, 20u, 30u, 40u, 50u};

    const std::array<uint64, 8> sequences = {
        0x0000000000000000ull, // 1 byte
        0x0000000000000100ull, // 2 bytes
        0x0000000000010203ull, // 3 bytes
        0x0000000001020304ull, // 4 bytes
        0x0000000102030405ull, // 5 bytes
        0x0000010203040506ull, // 6 bytes
        0x0001020304050607ull, // 7 bytes
        0x0102030405060708ull, // 8 bytes
    };

    for (size_t i = 0u; i < sequences.size(); ++i)
    {
        const uint8 expectedSeqBytes = static_cast<uint8>(i + 1u);
        EXPECT_EQ(CountTrimmedSequenceBytes(sequences[i]), expectedSeqBytes);

        SecurePacketHeader header{};
        header.ProtocolVersion = protocolVersion;
        header.ProtocolId = protocolId;
        header.Type = SecurePacketType::ConnectionPayload;
        header.Sequence = sequences[i];

        std::vector<uint8> wire;
        ASSERT_TRUE(SealPacket(header, clientToServerKey, payload, wire));
        EXPECT_EQ(wire.size(), 1u + expectedSeqBytes + payload.size() + kNetAuthTagBytes);

        SecurePacketHeader peeked{};
        uint32 bodyOffset = 0u;
        ASSERT_TRUE(PeekPacketHeader(wire, protocolVersion, protocolId, peeked, bodyOffset));
        EXPECT_EQ(peeked.Sequence, sequences[i]);
        EXPECT_EQ(peeked.Type, SecurePacketType::ConnectionPayload);
        EXPECT_EQ(bodyOffset, 1u + expectedSeqBytes);

        OpenedPacket opened{};
        ASSERT_TRUE(OpenPacket(wire, protocolVersion, protocolId, clientToServerKey, opened));
        EXPECT_EQ(opened.Header.Sequence, sequences[i]);
        EXPECT_EQ(opened.Header.Type, SecurePacketType::ConnectionPayload);
        EXPECT_EQ(opened.Payload, payload);

        // Wrong direction key must fail.
        EXPECT_FALSE(OpenPacket(wire, protocolVersion, protocolId, serverToClientKey, opened));
        // Wrong protocolId / protocolVersion (AAD mismatch) must fail.
        EXPECT_FALSE(OpenPacket(wire, protocolVersion, protocolId ^ 1ull, clientToServerKey, opened));
        EXPECT_FALSE(OpenPacket(wire, static_cast<uint8>(protocolVersion + 1u), protocolId, clientToServerKey, opened));
        // Tampered ciphertext body must fail.
        std::vector<uint8> tamperedBody = wire;
        tamperedBody[bodyOffset] ^= 0x40u;
        EXPECT_FALSE(OpenPacket(tamperedBody, protocolVersion, protocolId, clientToServerKey, opened));
        // Tampered prefix byte (AAD mismatch) must fail.
        std::vector<uint8> tamperedPrefix = wire;
        tamperedPrefix[0] ^= 0x01u;
        EXPECT_FALSE(OpenPacket(tamperedPrefix, protocolVersion, protocolId, clientToServerKey, opened));
    }
}

// ── ReplayProtection Tests ───────────────────────────────────────────────────

TEST(ReplayProtectionTests, WindowAcceptsOutOfOrderRejectsDuplicatesAndStale)
{
    ReplayProtection replay;
    EXPECT_FALSE(replay.HasAcceptedAny());
    EXPECT_EQ(replay.GetRejectedCount(), 0u);

    // Querying without RecordAuthenticated must NOT record the sequence.
    EXPECT_FALSE(replay.IsDuplicateOrTooOld(100u));
    EXPECT_FALSE(replay.HasAcceptedAny());
    EXPECT_FALSE(replay.IsDuplicateOrTooOld(100u));
    EXPECT_EQ(replay.GetRejectedCount(), 0u);

    // Accept 100, then out-of-order 95 and 99.
    replay.RecordAuthenticated(100u);
    EXPECT_TRUE(replay.HasAcceptedAny());
    EXPECT_EQ(replay.GetHighestAcceptedSequence(), 100u);

    EXPECT_FALSE(replay.IsDuplicateOrTooOld(95u));
    replay.RecordAuthenticated(95u);
    EXPECT_FALSE(replay.IsDuplicateOrTooOld(99u));
    replay.RecordAuthenticated(99u);
    EXPECT_EQ(replay.GetHighestAcceptedSequence(), 100u);

    // Duplicates rejected.
    EXPECT_TRUE(replay.IsDuplicateOrTooOld(100u));
    EXPECT_TRUE(replay.IsDuplicateOrTooOld(95u));
    EXPECT_EQ(replay.GetRejectedCount(), 2u);

    // Advance highest to 300; sequence 45 is inside window (300 - 45 = 255 < 256).
    EXPECT_FALSE(replay.IsDuplicateOrTooOld(300u));
    replay.RecordAuthenticated(300u);
    EXPECT_EQ(replay.GetHighestAcceptedSequence(), 300u);
    EXPECT_FALSE(replay.IsDuplicateOrTooOld(45u));
    replay.RecordAuthenticated(45u);
    EXPECT_TRUE(replay.IsDuplicateOrTooOld(45u));

    // Sequence 44 (256 behind) and sequence 30 (270 behind) are rejected.
    EXPECT_TRUE(replay.IsDuplicateOrTooOld(44u));
    EXPECT_TRUE(replay.IsDuplicateOrTooOld(30u));
    EXPECT_EQ(replay.GetRejectedCount(), 5u);

    // Calling RecordAuthenticated on a stale sequence must not regress highest.
    replay.RecordAuthenticated(10u);
    EXPECT_EQ(replay.GetHighestAcceptedSequence(), 300u);

    // Large forward jump clears previous window slots.
    EXPECT_FALSE(replay.IsDuplicateOrTooOld(2000u));
    replay.RecordAuthenticated(2000u);
    EXPECT_TRUE(replay.IsDuplicateOrTooOld(300u));
    EXPECT_FALSE(replay.IsDuplicateOrTooOld(1900u));

    replay.Reset();
    EXPECT_FALSE(replay.HasAcceptedAny());
    EXPECT_EQ(replay.GetHighestAcceptedSequence(), 0u);
    EXPECT_EQ(replay.GetRejectedCount(), 0u);
    EXPECT_FALSE(replay.IsDuplicateOrTooOld(0u));
    replay.RecordAuthenticated(0u);
    EXPECT_TRUE(replay.IsDuplicateOrTooOld(0u));
}

// ── ConnectToken Tests ───────────────────────────────────────────────────────

TEST(ConnectTokenTests, SealOpenSerializeAndValidationRules)
{
    const uint8 protocolVersion = 1u;
    const uint64 protocolId = 0x55AA66BB77CC88DDull;
    const NetKey privateKey = MakeKey(0xA0u);
    const NetKey wrongPrivateKey = MakeKey(0xB0u);

    const ConnectTokenPayload payload =
        MakeSampleTokenPayload(protocolVersion, protocolId, 9001u, 1000u, 1060u, "127.0.0.1:41000");

    SealedConnectToken sealed{};
    ASSERT_EQ(SealConnectToken(payload, privateKey, sealed), ConnectTokenResult::Ok);

    std::vector<uint8> wire;
    SerializeSealedConnectToken(sealed, wire);
    SealedConnectToken roundTripped{};
    ASSERT_TRUE(DeserializeSealedConnectToken(wire, roundTripped));

    ConnectTokenPayload opened{};
    ASSERT_EQ(OpenConnectToken(roundTripped, privateKey, protocolVersion, protocolId, 1030u, opened),
              ConnectTokenResult::Ok);
    EXPECT_EQ(opened.ClientId, 9001u);
    EXPECT_EQ(opened.ClientToServerKey, payload.ClientToServerKey);
    EXPECT_EQ(opened.ServerToClientKey, payload.ServerToClientKey);
    EXPECT_EQ(opened.UserData, payload.UserData);
    EXPECT_TRUE(IsServerAddressAllowed(opened, "127.0.0.1:41000"));
    EXPECT_FALSE(IsServerAddressAllowed(opened, "10.0.0.1:41000"));

    // Expired token rejected.
    EXPECT_EQ(OpenConnectToken(roundTripped, privateKey, protocolVersion, protocolId, 1060u, opened),
              ConnectTokenResult::Expired);
    // Wrong private key rejected.
    EXPECT_EQ(OpenConnectToken(roundTripped, wrongPrivateKey, protocolVersion, protocolId, 1030u, opened),
              ConnectTokenResult::AuthenticationFailed);
    // Wrong protocol ID rejected.
    EXPECT_EQ(OpenConnectToken(roundTripped, privateKey, protocolVersion, protocolId ^ 1ull, 1030u, opened),
              ConnectTokenResult::ProtocolMismatch);
    // Tampering with outer expiry fails AAD verification.
    SealedConnectToken extendedExpiry = roundTripped;
    extendedExpiry.ExpireTimestampSec += 300u;
    EXPECT_EQ(OpenConnectToken(extendedExpiry, privateKey, protocolVersion, protocolId, 1030u, opened),
              ConnectTokenResult::AuthenticationFailed);

    // Invalid address list rejected on seal.
    ConnectTokenPayload emptyAddresses = payload;
    emptyAddresses.AllowedServerAddresses.clear();
    EXPECT_EQ(SealConnectToken(emptyAddresses, privateKey, sealed),
              ConnectTokenResult::InvalidAddressList);

    ConnectTokenPayload tooManyAddresses = payload;
    tooManyAddresses.AllowedServerAddresses.assign(kMaxConnectTokenServerAddresses + 1u, "127.0.0.1:1");
    EXPECT_EQ(SealConnectToken(tooManyAddresses, privateKey, sealed),
              ConnectTokenResult::InvalidAddressList);
}

TEST(ConnectTokenTests, ReplayCacheRejectsDuplicateAndRespectsCapacityCap)
{
    ConnectTokenReplayCache cache(2u);
    NetAuthTag tagA{};
    NetAuthTag tagB{};
    NetAuthTag tagC{};
    tagA[0] = 0x11u;
    tagB[0] = 0x22u;
    tagC[0] = 0x33u;

    EXPECT_TRUE(cache.TryConsume(tagA, 110u, 100u));
    EXPECT_FALSE(cache.TryConsume(tagA, 110u, 105u));
    EXPECT_TRUE(cache.TryConsume(tagB, 120u, 105u));
    EXPECT_EQ(cache.GetEntryCount(), 2u);

    // Inserting tagC while at capacity evicts the oldest entry (tagA).
    EXPECT_TRUE(cache.TryConsume(tagC, 130u, 105u));
    EXPECT_EQ(cache.GetEntryCount(), 2u);
    EXPECT_FALSE(cache.Contains(tagA, 105u));
    EXPECT_TRUE(cache.Contains(tagB, 105u));
    EXPECT_TRUE(cache.Contains(tagC, 105u));

    // Expired entries are pruned before checking duplicates.
    cache.PruneExpired(125u);
    EXPECT_EQ(cache.GetEntryCount(), 1u);
    EXPECT_FALSE(cache.Contains(tagB, 125u));
    EXPECT_TRUE(cache.TryConsume(tagB, 150u, 125u));
}

// ── SecureHandshake Tests ────────────────────────────────────────────────────

TEST(SecureHandshakeTests, FullRequestChallengeResponseConnectedFlow)
{
    SecureHandshakeConfig config{};
    config.ProtocolVersion = 1u;
    config.ProtocolId = 0x4C554349414E4554ull;
    config.PrivateKey = MakeKey(0x33u);
    config.ServerAddress = "127.0.0.1:42000";
    config.MaxSlots = 2u;
    config.ChallengeTimeoutMs = 2000u;

    SecureHandshakeServer server(config);
    SecureHandshakeClient client;

    const ConnectTokenPayload payload =
        MakeSampleTokenPayload(config.ProtocolVersion, config.ProtocolId, 777u, 100u, 160u, config.ServerAddress);
    SealedConnectToken token{};
    ASSERT_EQ(SealConnectToken(payload, config.PrivateKey, token), ConnectTokenResult::Ok);

    std::vector<uint8> requestPacket;
    ASSERT_TRUE(client.BeginConnect(token, payload.ClientToServerKey, payload.ServerToClientKey, requestPacket));
    EXPECT_EQ(client.GetState(), ClientHandshakeState::SendingRequest);

    // Step 1: Server verifies token and sends encrypted challenge.
    const HandshakeResponse challengeResp =
        server.HandlePacket("192.0.2.10:50001", requestPacket, 1000u, 110u);
    ASSERT_EQ(challengeResp.Result, HandshakeResult::Ok);
    ASSERT_TRUE(challengeResp.HasOutgoingPacket);
    EXPECT_EQ(server.GetPendingChallengeCount(), 1u);
    EXPECT_EQ(server.GetConnectedClientCount(), 0u);

    // Step 2: Client opens challenge and sends encrypted challenge response.
    const HandshakeResponse clientReply = client.HandlePacket(challengeResp.OutgoingPacket);
    ASSERT_EQ(clientReply.Result, HandshakeResult::Ok);
    ASSERT_TRUE(clientReply.HasOutgoingPacket);
    EXPECT_EQ(client.GetState(), ClientHandshakeState::SendingChallengeResponse);

    // Step 3: Server verifies challenge response, allocates slot, sends ack.
    const HandshakeResponse serverAck =
        server.HandlePacket("192.0.2.10:50001", clientReply.OutgoingPacket, 1050u, 110u);
    ASSERT_EQ(serverAck.Result, HandshakeResult::Ok);
    ASSERT_TRUE(serverAck.HasOutgoingPacket);
    EXPECT_EQ(serverAck.AssignedSlotIndex, 0u);
    EXPECT_EQ(serverAck.ClientId, 777u);
    EXPECT_EQ(server.GetPendingChallengeCount(), 0u);
    EXPECT_EQ(server.GetConnectedClientCount(), 1u);

    // Step 4: Client receives ack and transitions to Connected.
    const HandshakeResponse clientConnected = client.HandlePacket(serverAck.OutgoingPacket);
    ASSERT_EQ(clientConnected.Result, HandshakeResult::Ok);
    EXPECT_EQ(client.GetState(), ClientHandshakeState::Connected);
    EXPECT_EQ(client.GetAssignedSlotIndex(), 0u);
    EXPECT_EQ(client.GetClientId(), 777u);

    // Verify slot preserves session keys & user data and can decrypt post-handshake payload.
    const ServerClientSlot* slot = server.GetSlot(0u);
    ASSERT_NE(slot, nullptr);
    EXPECT_EQ(slot->State, ServerSlotState::Connected);
    EXPECT_EQ(slot->UserData, payload.UserData);

    SecurePacketHeader dataHeader{};
    dataHeader.ProtocolVersion = config.ProtocolVersion;
    dataHeader.ProtocolId = config.ProtocolId;
    dataHeader.Type = SecurePacketType::ConnectionPayload;
    dataHeader.Sequence = 10u;
    const std::vector<uint8> gamePayload = {1u, 3u, 5u, 7u};
    std::vector<uint8> sealedData;
    ASSERT_TRUE(SealPacket(dataHeader, client.GetClientToServerKey(), gamePayload, sealedData));

    OpenedPacket openedData{};
    ASSERT_TRUE(OpenPacket(sealedData, config.ProtocolVersion, config.ProtocolId, slot->ClientToServerKey, openedData));
    EXPECT_EQ(openedData.Payload, gamePayload);

    // Replaying the same connect token must be rejected.
    const HandshakeResponse replayedResp =
        server.HandlePacket("192.0.2.99:50002", requestPacket, 1100u, 111u);
    EXPECT_EQ(replayedResp.Result, HandshakeResult::TokenReplayed);
}

TEST(SecureHandshakeTests, RejectsBadTokensSpoofedResponsesAndExpiredChallenges)
{
    SecureHandshakeConfig config{};
    config.ProtocolVersion = 1u;
    config.ProtocolId = 0x4C554349414E4554ull;
    config.PrivateKey = MakeKey(0x44u);
    config.ServerAddress = "127.0.0.1:43000";
    config.MaxSlots = 4u;
    config.ChallengeTimeoutMs = 1500u;

    SecureHandshakeServer server(config);

    // 1. Bad private key token rejected.
    {
        const ConnectTokenPayload payload =
            MakeSampleTokenPayload(config.ProtocolVersion, config.ProtocolId, 1u, 100u, 200u, config.ServerAddress);
        SealedConnectToken badToken{};
        ASSERT_EQ(SealConnectToken(payload, MakeKey(0x99u), badToken), ConnectTokenResult::Ok);
        SecureHandshakeClient client;
        std::vector<uint8> req;
        ASSERT_TRUE(client.BeginConnect(badToken, payload.ClientToServerKey, payload.ServerToClientKey, req));

        const HandshakeResponse resp = server.HandlePacket("192.0.2.1:1000", req, 1000u, 120u);
        EXPECT_EQ(resp.Result, HandshakeResult::TokenAuthenticationFailed);
        ASSERT_TRUE(resp.HasOutgoingPacket);
        const HandshakeResponse denied = client.HandlePacket(resp.OutgoingPacket);
        EXPECT_EQ(denied.Result, HandshakeResult::TokenAuthenticationFailed);
        EXPECT_EQ(client.GetState(), ClientHandshakeState::Denied);
    }

    // 2. Token for a different server address rejected.
    {
        const ConnectTokenPayload payload =
            MakeSampleTokenPayload(config.ProtocolVersion, config.ProtocolId, 2u, 100u, 200u, "127.0.0.1:9999");
        SealedConnectToken wrongAddrToken{};
        ASSERT_EQ(SealConnectToken(payload, config.PrivateKey, wrongAddrToken), ConnectTokenResult::Ok);
        SecureHandshakeClient client;
        std::vector<uint8> req;
        ASSERT_TRUE(client.BeginConnect(wrongAddrToken, payload.ClientToServerKey, payload.ServerToClientKey, req));
        const HandshakeResponse resp = server.HandlePacket("192.0.2.2:1000", req, 1000u, 120u);
        EXPECT_EQ(resp.Result, HandshakeResult::TokenAddressNotAllowed);
    }

    // 3. Spoofed challenge response (wrong sender address and wrong salt) rejected.
    {
        const ConnectTokenPayload payload =
            MakeSampleTokenPayload(config.ProtocolVersion, config.ProtocolId, 3u, 100u, 200u, config.ServerAddress);
        SealedConnectToken token{};
        ASSERT_EQ(SealConnectToken(payload, config.PrivateKey, token), ConnectTokenResult::Ok);
        SecureHandshakeClient client;
        std::vector<uint8> req;
        ASSERT_TRUE(client.BeginConnect(token, payload.ClientToServerKey, payload.ServerToClientKey, req));
        const HandshakeResponse challenge = server.HandlePacket("192.0.2.3:1000", req, 1000u, 120u);
        ASSERT_EQ(challenge.Result, HandshakeResult::Ok);

        const HandshakeResponse reply = client.HandlePacket(challenge.OutgoingPacket);
        ASSERT_EQ(reply.Result, HandshakeResult::Ok);

        // Same reply sent from a different spoofed source IP:port fails.
        const HandshakeResponse spoofedIp =
            server.HandlePacket("192.0.2.4:1000", reply.OutgoingPacket, 1100u, 120u);
        EXPECT_EQ(spoofedIp.Result, HandshakeResult::ChallengeNotFound);

        // Properly keyed packet with wrong salt fails with ChallengeMismatch.
        std::vector<uint8> bogusPayload(8u + kChallengeTokenSaltBytes, 0xabu);
        SecurePacketHeader bogusHeader{};
        bogusHeader.ProtocolVersion = config.ProtocolVersion;
        bogusHeader.ProtocolId = config.ProtocolId;
        bogusHeader.Type = SecurePacketType::ConnectionChallengeResponse;
        bogusHeader.Sequence = 5u;
        std::vector<uint8> bogusPacket;
        ASSERT_TRUE(SealPacket(bogusHeader, payload.ClientToServerKey, bogusPayload, bogusPacket));
        const HandshakeResponse badSalt = server.HandlePacket("192.0.2.3:1000", bogusPacket, 1150u, 120u);
        EXPECT_EQ(badSalt.Result, HandshakeResult::ChallengeMismatch);

        // 4. Waiting past ChallengeTimeoutMs rejects the legitimate reply as ChallengeExpired.
        const HandshakeResponse expired =
            server.HandlePacket("192.0.2.3:1000", reply.OutgoingPacket, 2500u, 122u);
        EXPECT_EQ(expired.Result, HandshakeResult::ChallengeExpired);
        EXPECT_EQ(server.GetConnectedClientCount(), 0u);
    }
}
