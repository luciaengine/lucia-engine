// Clean-room RFC 8439 ChaCha20-Poly1305 AEAD and encrypted packet framing.

#include "Networking/NetCrypto.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstring>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <bcrypt.h>
#elif defined(__APPLE__) || defined(__FreeBSD__) || defined(__OpenBSD__) || defined(__NetBSD__)
#include <stdlib.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <unistd.h>
#endif

namespace GameEngine::Networking
{
namespace
{

constexpr uint32 kChaChaBlockBytes = 64u;
constexpr uint32 kPolyBlockBytes = 16u;
constexpr uint64 kLimbMask26 = 0x03ffffffull;

uint32 LoadLe32(const uint8* bytes)
{
    return static_cast<uint32>(bytes[0]) | (static_cast<uint32>(bytes[1]) << 8u) |
           (static_cast<uint32>(bytes[2]) << 16u) | (static_cast<uint32>(bytes[3]) << 24u);
}

void StoreLe32(uint8* out, uint32 value)
{
    out[0] = static_cast<uint8>(value & 0xffu);
    out[1] = static_cast<uint8>((value >> 8u) & 0xffu);
    out[2] = static_cast<uint8>((value >> 16u) & 0xffu);
    out[3] = static_cast<uint8>((value >> 24u) & 0xffu);
}

void StoreLe64(uint8* out, uint64 value)
{
    for (uint32 i = 0u; i < 8u; ++i)
    {
        out[i] = static_cast<uint8>((value >> (8u * i)) & 0xffu);
    }
}

void SecureZero(uint8* data, size_t size)
{
    volatile uint8* ptr = data;
    for (size_t i = 0u; i < size; ++i)
    {
        ptr[i] = 0u;
    }
}

void QuarterRound(uint32& a, uint32& b, uint32& c, uint32& d)
{
    a += b;
    d ^= a;
    d = std::rotl(d, 16);
    c += d;
    b ^= c;
    b = std::rotl(b, 12);
    a += b;
    d ^= a;
    d = std::rotl(d, 8);
    c += d;
    b ^= c;
    b = std::rotl(b, 7);
}

void ChaCha20Block(const NetKey& key,
                   uint32 counter,
                   const NetNonce& nonce,
                   std::array<uint8, kChaChaBlockBytes>& outBlock)
{
    std::array<uint32, 16> state{};
    // RFC 8439 Section 2.3 constant words ("expand 32-byte k").
    state[0] = 0x61707865u;
    state[1] = 0x3320646eu;
    state[2] = 0x79622d32u;
    state[3] = 0x6b206574u;

    for (uint32 i = 0u; i < 8u; ++i)
    {
        state[4u + i] = LoadLe32(key.data() + i * 4u);
    }
    state[12] = counter;
    state[13] = LoadLe32(nonce.data());
    state[14] = LoadLe32(nonce.data() + 4u);
    state[15] = LoadLe32(nonce.data() + 8u);

    std::array<uint32, 16> working = state;
    for (uint32 round = 0u; round < 10u; ++round)
    {
        QuarterRound(working[0], working[4], working[8], working[12]);
        QuarterRound(working[1], working[5], working[9], working[13]);
        QuarterRound(working[2], working[6], working[10], working[14]);
        QuarterRound(working[3], working[7], working[11], working[15]);

        QuarterRound(working[0], working[5], working[10], working[15]);
        QuarterRound(working[1], working[6], working[11], working[12]);
        QuarterRound(working[2], working[7], working[8], working[13]);
        QuarterRound(working[3], working[4], working[9], working[14]);
    }

    for (uint32 i = 0u; i < 16u; ++i)
    {
        StoreLe32(outBlock.data() + i * 4u, working[i] + state[i]);
    }
}

bool ChaCha20Xor(const NetKey& key,
                 uint32 initialCounter,
                 const NetNonce& nonce,
                 std::span<const uint8> input,
                 std::span<uint8> output)
{
    const uint64 blockCount = (static_cast<uint64>(input.size()) + kChaChaBlockBytes - 1u) / kChaChaBlockBytes;
    if (blockCount > (static_cast<uint64>(UINT32_MAX) - static_cast<uint64>(initialCounter)) + 1ull)
    {
        return false;
    }
    std::array<uint8, kChaChaBlockBytes> block{};
    uint32 counter = initialCounter;
    size_t offset = 0u;
    while (offset < input.size())
    {
        ChaCha20Block(key, counter, nonce, block);
        ++counter;
        const size_t chunk = std::min<size_t>(kChaChaBlockBytes, input.size() - offset);
        for (size_t i = 0u; i < chunk; ++i)
        {
            output[offset + i] = static_cast<uint8>(input[offset + i] ^ block[i]);
        }
        offset += chunk;
    }
    SecureZero(block.data(), block.size());
    return true;
}

// Constant-time 5-limb radix-2^26 Poly1305 authenticator (RFC 8439 Section 2.5).
class Poly1305
{
  public:
    explicit Poly1305(const uint8 key[32])
    {
        m_R[0] = static_cast<uint64>(LoadLe32(key)) & 0x3ffffffull;
        m_R[1] = static_cast<uint64>(LoadLe32(key + 3u) >> 2u) & 0x3ffff03ull;
        m_R[2] = static_cast<uint64>(LoadLe32(key + 6u) >> 4u) & 0x3ffc0ffull;
        m_R[3] = static_cast<uint64>(LoadLe32(key + 9u) >> 6u) & 0x3f03fffull;
        m_R[4] = static_cast<uint64>(LoadLe32(key + 12u) >> 8u) & 0x00fffffull;

        m_S[0] = m_R[1] * 5ull;
        m_S[1] = m_R[2] * 5ull;
        m_S[2] = m_R[3] * 5ull;
        m_S[3] = m_R[4] * 5ull;

        m_Pad[0] = static_cast<uint64>(LoadLe32(key + 16u));
        m_Pad[1] = static_cast<uint64>(LoadLe32(key + 20u));
        m_Pad[2] = static_cast<uint64>(LoadLe32(key + 24u));
        m_Pad[3] = static_cast<uint64>(LoadLe32(key + 28u));
    }

    ~Poly1305()
    {
        SecureZero(reinterpret_cast<uint8*>(m_R.data()), m_R.size() * sizeof(uint64));
        SecureZero(reinterpret_cast<uint8*>(m_S.data()), m_S.size() * sizeof(uint64));
        SecureZero(reinterpret_cast<uint8*>(m_Pad.data()), m_Pad.size() * sizeof(uint64));
        SecureZero(reinterpret_cast<uint8*>(m_H.data()), m_H.size() * sizeof(uint64));
        SecureZero(m_Buffer.data(), m_Buffer.size());
    }

    void Update(std::span<const uint8> data)
    {
        size_t offset = 0u;
        if (m_Buffered > 0u)
        {
            const size_t needed = kPolyBlockBytes - m_Buffered;
            const size_t take = std::min(needed, data.size());
            std::memcpy(m_Buffer.data() + m_Buffered, data.data(), take);
            m_Buffered += take;
            offset += take;
            if (m_Buffered == kPolyBlockBytes)
            {
                ProcessBlock(m_Buffer.data(), false);
                m_Buffered = 0u;
            }
        }

        while (offset + kPolyBlockBytes <= data.size())
        {
            ProcessBlock(data.data() + offset, false);
            offset += kPolyBlockBytes;
        }

        if (offset < data.size())
        {
            const size_t remaining = data.size() - offset;
            std::memcpy(m_Buffer.data(), data.data() + offset, remaining);
            m_Buffered = remaining;
        }
    }

    void UpdateZeroPadding(size_t length)
    {
        const size_t padLen = (kPolyBlockBytes - (length & 15u)) & 15u;
        if (padLen == 0u)
        {
            return;
        }
        static constexpr std::array<uint8, kPolyBlockBytes> kZeros{};
        Update(std::span<const uint8>(kZeros.data(), padLen));
    }

    void UpdateLe64(uint64 value)
    {
        std::array<uint8, 8> encoded{};
        StoreLe64(encoded.data(), value);
        Update(encoded);
    }

    void Finish(NetAuthTag& outTag)
    {
        if (m_Buffered > 0u)
        {
            m_Buffer[m_Buffered] = 1u;
            for (size_t i = m_Buffered + 1u; i < kPolyBlockBytes; ++i)
            {
                m_Buffer[i] = 0u;
            }
            ProcessBlock(m_Buffer.data(), true);
            m_Buffered = 0u;
        }

        uint64 h0 = m_H[0];
        uint64 h1 = m_H[1];
        uint64 h2 = m_H[2];
        uint64 h3 = m_H[3];
        uint64 h4 = m_H[4];

        uint64 carry = h1 >> 26u;
        h1 &= kLimbMask26;
        h2 += carry;
        carry = h2 >> 26u;
        h2 &= kLimbMask26;
        h3 += carry;
        carry = h3 >> 26u;
        h3 &= kLimbMask26;
        h4 += carry;
        carry = h4 >> 26u;
        h4 &= kLimbMask26;
        h0 += carry * 5ull;
        carry = h0 >> 26u;
        h0 &= kLimbMask26;
        h1 += carry;

        // Compute g = h - (2^130 - 5) = h + 5 - 2^130.
        uint64 g0 = h0 + 5ull;
        carry = g0 >> 26u;
        g0 &= kLimbMask26;
        uint64 g1 = h1 + carry;
        carry = g1 >> 26u;
        g1 &= kLimbMask26;
        uint64 g2 = h2 + carry;
        carry = g2 >> 26u;
        g2 &= kLimbMask26;
        uint64 g3 = h3 + carry;
        carry = g3 >> 26u;
        g3 &= kLimbMask26;
        uint64 g4 = h4 + carry - (1ull << 26u);

        // Constant-time select: mask = 0 if h < p (g4 negative), all 1s if h >= p.
        uint64 selectG = (g4 >> 63u) - 1ull;
        uint64 selectH = ~selectG;
        h0 = (h0 & selectH) | (g0 & selectG);
        h1 = (h1 & selectH) | (g1 & selectG);
        h2 = (h2 & selectH) | (g2 & selectG);
        h3 = (h3 & selectH) | (g3 & selectG);
        h4 = (h4 & selectH) | (g4 & selectG);

        const uint64 t0 = (h0 | (h1 << 26u)) & 0xffffffffull;
        const uint64 t1 = ((h1 >> 6u) | (h2 << 20u)) & 0xffffffffull;
        const uint64 t2 = ((h2 >> 12u) | (h3 << 14u)) & 0xffffffffull;
        const uint64 t3 = ((h3 >> 18u) | (h4 << 8u)) & 0xffffffffull;

        uint64 sum = t0 + m_Pad[0];
        StoreLe32(outTag.data(), static_cast<uint32>(sum));
        sum = (sum >> 32u) + t1 + m_Pad[1];
        StoreLe32(outTag.data() + 4u, static_cast<uint32>(sum));
        sum = (sum >> 32u) + t2 + m_Pad[2];
        StoreLe32(outTag.data() + 8u, static_cast<uint32>(sum));
        sum = (sum >> 32u) + t3 + m_Pad[3];
        StoreLe32(outTag.data() + 12u, static_cast<uint32>(sum));
    }

  private:
    void ProcessBlock(const uint8 block[kPolyBlockBytes], bool isFinalPartial)
    {
        const uint64 hiBit = isFinalPartial ? 0ull : (1ull << 24u);

        uint64 h0 = m_H[0] + (static_cast<uint64>(LoadLe32(block)) & kLimbMask26);
        uint64 h1 = m_H[1] + (static_cast<uint64>(LoadLe32(block + 3u) >> 2u) & kLimbMask26);
        uint64 h2 = m_H[2] + (static_cast<uint64>(LoadLe32(block + 6u) >> 4u) & kLimbMask26);
        uint64 h3 = m_H[3] + (static_cast<uint64>(LoadLe32(block + 9u) >> 6u) & kLimbMask26);
        uint64 h4 = m_H[4] + (static_cast<uint64>(LoadLe32(block + 12u) >> 8u) | hiBit);

        uint64 d0 = h0 * m_R[0] + h1 * m_S[3] + h2 * m_S[2] + h3 * m_S[1] + h4 * m_S[0];
        uint64 d1 = h0 * m_R[1] + h1 * m_R[0] + h2 * m_S[3] + h3 * m_S[2] + h4 * m_S[1];
        uint64 d2 = h0 * m_R[2] + h1 * m_R[1] + h2 * m_R[0] + h3 * m_S[3] + h4 * m_S[2];
        uint64 d3 = h0 * m_R[3] + h1 * m_R[2] + h2 * m_R[1] + h3 * m_R[0] + h4 * m_S[3];
        uint64 d4 = h0 * m_R[4] + h1 * m_R[3] + h2 * m_R[2] + h3 * m_R[1] + h4 * m_R[0];

        uint64 carry = d0 >> 26u;
        m_H[0] = d0 & kLimbMask26;
        d1 += carry;
        carry = d1 >> 26u;
        m_H[1] = d1 & kLimbMask26;
        d2 += carry;
        carry = d2 >> 26u;
        m_H[2] = d2 & kLimbMask26;
        d3 += carry;
        carry = d3 >> 26u;
        m_H[3] = d3 & kLimbMask26;
        d4 += carry;
        carry = d4 >> 26u;
        m_H[4] = d4 & kLimbMask26;
        m_H[0] += carry * 5ull;
        carry = m_H[0] >> 26u;
        m_H[0] &= kLimbMask26;
        m_H[1] += carry;
    }

    std::array<uint64, 5> m_R{};
    std::array<uint64, 4> m_S{};
    std::array<uint64, 4> m_Pad{};
    std::array<uint64, 5> m_H{};
    std::array<uint8, kPolyBlockBytes> m_Buffer{};
    size_t m_Buffered = 0u;
};

void ComputeAeadTag(const std::array<uint8, kChaChaBlockBytes>& polyKeyBlock,
                    std::span<const uint8> aad,
                    std::span<const uint8> ciphertext,
                    NetAuthTag& outTag)
{
    Poly1305 poly(polyKeyBlock.data());
    poly.Update(aad);
    poly.UpdateZeroPadding(aad.size());
    poly.Update(ciphertext);
    poly.UpdateZeroPadding(ciphertext.size());
    poly.UpdateLe64(static_cast<uint64>(aad.size()));
    poly.UpdateLe64(static_cast<uint64>(ciphertext.size()));
    poly.Finish(outTag);
}

} // namespace

bool ConstantTimeEquals(std::span<const uint8> lhs, std::span<const uint8> rhs)
{
    if (lhs.size() != rhs.size())
    {
        return false;
    }
    volatile uint8 diff = 0u;
    for (size_t i = 0u; i < lhs.size(); ++i)
    {
        diff = static_cast<uint8>(diff | (lhs[i] ^ rhs[i]));
    }
    return diff == 0u;
}

bool FillSecureRandomBytes(std::span<uint8> outBytes)
{
    if (outBytes.empty())
    {
        return true;
    }

#ifdef _WIN32
    const NTSTATUS status = BCryptGenRandom(
        nullptr,
        outBytes.data(),
        static_cast<ULONG>(outBytes.size()),
        BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    return status >= 0;
#elif defined(__APPLE__) || defined(__FreeBSD__) || defined(__OpenBSD__) || defined(__NetBSD__)
    arc4random_buf(outBytes.data(), outBytes.size());
    return true;
#else
    const int fd = open("/dev/urandom", O_RDONLY);
    if (fd < 0)
    {
        return false;
    }
    size_t totalRead = 0u;
    while (totalRead < outBytes.size())
    {
        const ssize_t n = read(fd, outBytes.data() + totalRead, outBytes.size() - totalRead);
        if (n < 0 && errno == EINTR)
        {
            continue;
        }
        if (n <= 0)
        {
            close(fd);
            return false;
        }
        totalRead += static_cast<size_t>(n);
    }
    close(fd);
    return true;
#endif
}

bool ChaCha20Poly1305Encrypt(const NetKey& key,
                             const NetNonce& nonce,
                             std::span<const uint8> aad,
                             std::span<const uint8> plaintext,
                             std::vector<uint8>& outCiphertextAndTag)
{
    std::array<uint8, kChaChaBlockBytes> polyKeyBlock{};
    ChaCha20Block(key, 0u, nonce, polyKeyBlock);

    outCiphertextAndTag.resize(plaintext.size() + kNetAuthTagBytes);
    std::span<uint8> ciphertext(outCiphertextAndTag.data(), plaintext.size());
    if (!ChaCha20Xor(key, 1u, nonce, plaintext, ciphertext))
    {
        SecureZero(polyKeyBlock.data(), polyKeyBlock.size());
        outCiphertextAndTag.clear();
        return false;
    }

    NetAuthTag tag{};
    ComputeAeadTag(polyKeyBlock, aad, ciphertext, tag);
    SecureZero(polyKeyBlock.data(), polyKeyBlock.size());

    std::memcpy(outCiphertextAndTag.data() + plaintext.size(), tag.data(), tag.size());
    return true;
}

bool ChaCha20Poly1305Decrypt(const NetKey& key,
                             const NetNonce& nonce,
                             std::span<const uint8> aad,
                             std::span<const uint8> ciphertextAndTag,
                             std::vector<uint8>& outPlaintext)
{
    if (ciphertextAndTag.size() < kNetAuthTagBytes)
    {
        return false;
    }

    const size_t ciphertextSize = ciphertextAndTag.size() - kNetAuthTagBytes;
    std::span<const uint8> ciphertext = ciphertextAndTag.subspan(0u, ciphertextSize);
    std::span<const uint8> receivedTag = ciphertextAndTag.subspan(ciphertextSize, kNetAuthTagBytes);

    std::array<uint8, kChaChaBlockBytes> polyKeyBlock{};
    ChaCha20Block(key, 0u, nonce, polyKeyBlock);

    NetAuthTag expectedTag{};
    ComputeAeadTag(polyKeyBlock, aad, ciphertext, expectedTag);
    SecureZero(polyKeyBlock.data(), polyKeyBlock.size());

    if (!ConstantTimeEquals(expectedTag, receivedTag))
    {
        return false;
    }

    outPlaintext.resize(ciphertextSize);
    if (!ChaCha20Xor(key, 1u, nonce, ciphertext, outPlaintext))
    {
        SecureZero(outPlaintext.data(), outPlaintext.size());
        outPlaintext.clear();
        return false;
    }
    return true;
}

NetNonce MakeSequenceNonce(uint64 sequence)
{
    NetNonce nonce{};
    StoreLe64(nonce.data() + 4u, sequence);
    return nonce;
}

uint8 CountTrimmedSequenceBytes(uint64 sequence)
{
    uint8 count = 1u;
    uint64 remaining = sequence >> 8u;
    while (remaining != 0u && count < kNetMaxTrimmedSequenceBytes)
    {
        remaining >>= 8u;
        ++count;
    }
    return count;
}

uint8 EncodePacketPrefix(SecurePacketType type, uint8 sequenceByteCount)
{
    const uint8 clampedCount = std::clamp<uint8>(sequenceByteCount, 1u, kNetMaxTrimmedSequenceBytes);
    return static_cast<uint8>((static_cast<uint8>(type) & 0x0fu) | ((clampedCount & 0x0fu) << 4u));
}

bool DecodePacketPrefix(uint8 prefix, SecurePacketType& outType, uint8& outSequenceByteCount)
{
    const uint8 typeValue = static_cast<uint8>(prefix & 0x0fu);
    const uint8 byteCount = static_cast<uint8>((prefix >> 4u) & 0x0fu);
    if (byteCount < 1u || byteCount > kNetMaxTrimmedSequenceBytes)
    {
        return false;
    }
    if (typeValue > static_cast<uint8>(SecurePacketType::ConnectionDisconnect))
    {
        return false;
    }
    outType = static_cast<SecurePacketType>(typeValue);
    outSequenceByteCount = byteCount;
    return true;
}

std::array<uint8, kNetPacketAadBytes> BuildPacketAad(uint8 protocolVersion,
                                                     uint64 protocolId,
                                                     uint8 prefixByte)
{
    std::array<uint8, kNetPacketAadBytes> aad{};
    aad[0] = protocolVersion;
    StoreLe64(aad.data() + 1u, protocolId);
    aad[9] = prefixByte;
    return aad;
}

bool SealPacket(const SecurePacketHeader& header,
                const NetKey& key,
                std::span<const uint8> payload,
                std::vector<uint8>& outPacket)
{
    const uint8 sequenceBytes = CountTrimmedSequenceBytes(header.Sequence);
    const uint8 prefix = EncodePacketPrefix(header.Type, sequenceBytes);
    const std::array<uint8, kNetPacketAadBytes> aad =
        BuildPacketAad(header.ProtocolVersion, header.ProtocolId, prefix);
    const NetNonce nonce = MakeSequenceNonce(header.Sequence);

    std::vector<uint8> sealedBody;
    if (!ChaCha20Poly1305Encrypt(key, nonce, aad, payload, sealedBody))
    {
        return false;
    }

    outPacket.clear();
    outPacket.reserve(1u + sequenceBytes + sealedBody.size());
    outPacket.push_back(prefix);
    for (uint8 i = 0u; i < sequenceBytes; ++i)
    {
        outPacket.push_back(static_cast<uint8>((header.Sequence >> (8u * i)) & 0xffu));
    }
    outPacket.insert(outPacket.end(), sealedBody.begin(), sealedBody.end());
    return true;
}

bool PeekPacketHeader(std::span<const uint8> packet,
                      uint8 expectedProtocolVersion,
                      uint64 expectedProtocolId,
                      SecurePacketHeader& outHeader,
                      uint32& outBodyOffset)
{
    if (packet.empty())
    {
        return false;
    }

    SecurePacketType type = SecurePacketType::ConnectionPayload;
    uint8 sequenceBytes = 0u;
    if (!DecodePacketPrefix(packet[0], type, sequenceBytes))
    {
        return false;
    }

    const size_t bodyOffset = 1u + static_cast<size_t>(sequenceBytes);
    if (packet.size() < bodyOffset + kNetAuthTagBytes)
    {
        return false;
    }

    uint64 sequence = 0u;
    for (uint8 i = 0u; i < sequenceBytes; ++i)
    {
        sequence |= static_cast<uint64>(packet[1u + i]) << (8u * i);
    }

    outHeader.ProtocolVersion = expectedProtocolVersion;
    outHeader.ProtocolId = expectedProtocolId;
    outHeader.Type = type;
    outHeader.Sequence = sequence;
    outBodyOffset = static_cast<uint32>(bodyOffset);
    return true;
}

bool OpenPacket(std::span<const uint8> packet,
                uint8 expectedProtocolVersion,
                uint64 expectedProtocolId,
                const NetKey& key,
                OpenedPacket& outPacket)
{
    SecurePacketHeader header{};
    uint32 bodyOffset = 0u;
    if (!PeekPacketHeader(packet, expectedProtocolVersion, expectedProtocolId, header, bodyOffset))
    {
        return false;
    }

    const std::array<uint8, kNetPacketAadBytes> aad =
        BuildPacketAad(expectedProtocolVersion, expectedProtocolId, packet[0]);
    const NetNonce nonce = MakeSequenceNonce(header.Sequence);
    std::span<const uint8> sealedBody = packet.subspan(bodyOffset);

    std::vector<uint8> plaintext;
    if (!ChaCha20Poly1305Decrypt(key, nonce, aad, sealedBody, plaintext))
    {
        return false;
    }

    outPacket.Header = header;
    outPacket.Payload = std::move(plaintext);
    return true;
}

} // namespace GameEngine::Networking
