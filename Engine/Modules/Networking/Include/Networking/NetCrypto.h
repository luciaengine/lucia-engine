// Clean-room RFC 8439 ChaCha20-Poly1305 AEAD and encrypted packet framing.
// Protocol framing design inspired by mas-bandwidth/netcode (BSD-3-Clause,
// https://github.com/mas-bandwidth/netcode).

#pragma once

#include "Types/Types.h"

#include <array>
#include <span>
#include <vector>

namespace GameEngine::Networking
{

inline constexpr uint32 kNetKeyBytes = 32u;
inline constexpr uint32 kNetNonceBytes = 12u;
inline constexpr uint32 kNetAuthTagBytes = 16u;
inline constexpr uint32 kNetMaxTrimmedSequenceBytes = 8u;
inline constexpr uint32 kNetPacketAadBytes = 10u; // 1B version + 8B LE protocolId + 1B prefix

using NetKey = std::array<uint8, kNetKeyBytes>;
using NetNonce = std::array<uint8, kNetNonceBytes>;
using NetAuthTag = std::array<uint8, kNetAuthTagBytes>;

/// Packet type encoded in the low 4 bits of the framing prefix byte.
enum class SecurePacketType : uint8
{
    ConnectionRequest = 0u,
    ConnectionDenied = 1u,
    ConnectionChallenge = 2u,
    ConnectionChallengeResponse = 3u,
    ConnectionKeepAlive = 4u,
    ConnectionPayload = 5u,
    ConnectionDisconnect = 6u,
};

struct SecurePacketHeader
{
    uint8 ProtocolVersion = 1u;
    uint64 ProtocolId = 0u;
    SecurePacketType Type = SecurePacketType::ConnectionPayload;
    uint64 Sequence = 0u;
};

struct OpenedPacket
{
    SecurePacketHeader Header{};
    std::vector<uint8> Payload;
};

/// Constant-time comparison of two byte spans. Returns false on size mismatch.
bool ConstantTimeEquals(std::span<const uint8> lhs, std::span<const uint8> rhs);

/// Fills `outBytes` with cryptographically secure random bytes from the OS entropy source.
bool FillSecureRandomBytes(std::span<uint8> outBytes);

/// RFC 8439 ChaCha20-Poly1305 AEAD encryption.
/// Writes `plaintext.size() + kNetAuthTagBytes` bytes (ciphertext followed by 16-byte tag).
bool ChaCha20Poly1305Encrypt(const NetKey& key,
                             const NetNonce& nonce,
                             std::span<const uint8> aad,
                             std::span<const uint8> plaintext,
                             std::vector<uint8>& outCiphertextAndTag);

/// RFC 8439 ChaCha20-Poly1305 AEAD decryption with constant-time tag verification.
/// Returns false without modifying `outPlaintext` if the input is too short or authentication fails.
bool ChaCha20Poly1305Decrypt(const NetKey& key,
                             const NetNonce& nonce,
                             std::span<const uint8> aad,
                             std::span<const uint8> ciphertextAndTag,
                             std::vector<uint8>& outPlaintext);

/// Builds the 12-byte nonce `[4 zero bytes][8-byte LE sequence]`.
NetNonce MakeSequenceNonce(uint64 sequence);

/// Returns the minimum byte count in [1, 8] required to encode `sequence` in little-endian form.
uint8 CountTrimmedSequenceBytes(uint64 sequence);

/// Encodes the framing prefix byte (low 4 bits = packet type, high 4 bits = sequence byte count).
uint8 EncodePacketPrefix(SecurePacketType type, uint8 sequenceByteCount);

/// Decodes the framing prefix byte. Returns false if packet type or byte count is invalid.
bool DecodePacketPrefix(uint8 prefix, SecurePacketType& outType, uint8& outSequenceByteCount);

/// Builds the 10-byte AAD `[protocolVersion][8-byte LE protocolId][prefixByte]`.
std::array<uint8, kNetPacketAadBytes> BuildPacketAad(uint8 protocolVersion,
                                                     uint64 protocolId,
                                                     uint8 prefixByte);

/// Frames and seals a packet as `[prefix][trimmed LE sequence][ciphertext][16B tag]`.
bool SealPacket(const SecurePacketHeader& header,
                const NetKey& key,
                std::span<const uint8> payload,
                std::vector<uint8>& outPacket);

/// Parses the unauthenticated prefix and trimmed sequence number for replay pre-checking.
bool PeekPacketHeader(std::span<const uint8> packet,
                      uint8 expectedProtocolVersion,
                      uint64 expectedProtocolId,
                      SecurePacketHeader& outHeader,
                      uint32& outBodyOffset);

/// Authenticates and decrypts a framed packet using the supplied per-direction key.
bool OpenPacket(std::span<const uint8> packet,
                uint8 expectedProtocolVersion,
                uint64 expectedProtocolId,
                const NetKey& key,
                OpenedPacket& outPacket);

} // namespace GameEngine::Networking
