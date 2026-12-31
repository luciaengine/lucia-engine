// Clean-room AEAD connect token authentication and single-use replay cache.

#include "Networking/ConnectToken.h"

#include "Types/LittleEndianReader.h"
#include "Types/LittleEndianWriter.h"

#include <algorithm>
#include <cstring>

namespace GameEngine::Networking
{
namespace
{

constexpr uint32 kTokenAadBytes = 17u; // 1B version + 8B LE protocolId + 8B LE expireTimestamp

void SecureZeroBytes(uint8* data, size_t size)
{
    volatile uint8* ptr = data;
    for (size_t i = 0u; i < size; ++i)
    {
        ptr[i] = 0u;
    }
}

std::array<uint8, kTokenAadBytes> BuildTokenAad(uint8 protocolVersion,
                                                uint64 protocolId,
                                                uint64 expireTimestampSec)
{
    std::array<uint8, kTokenAadBytes> aad{};
    aad[0] = protocolVersion;
    for (uint32 i = 0u; i < 8u; ++i)
    {
        aad[1u + i] = static_cast<uint8>((protocolId >> (8u * i)) & 0xffu);
        aad[9u + i] = static_cast<uint8>((expireTimestampSec >> (8u * i)) & 0xffu);
    }
    return aad;
}

bool ValidateAddressList(const std::vector<std::string>& addresses)
{
    if (addresses.empty() || addresses.size() > kMaxConnectTokenServerAddresses)
    {
        return false;
    }
    for (const std::string& address : addresses)
    {
        if (address.empty() || address.size() > kMaxConnectTokenAddressBytes)
        {
            return false;
        }
    }
    return true;
}

void SerializePayload(const ConnectTokenPayload& payload, std::vector<uint8>& outBytes)
{
    outBytes.clear();
    LittleEndianWriter writer(outBytes);
    writer.Write<uint8>(payload.ProtocolVersion);
    writer.Write<uint64>(payload.ProtocolId);
    writer.Write<uint64>(payload.ClientId);
    writer.Write<uint64>(payload.CreateTimestampSec);
    writer.Write<uint64>(payload.ExpireTimestampSec);
    outBytes.insert(outBytes.end(), payload.ClientToServerKey.begin(), payload.ClientToServerKey.end());
    outBytes.insert(outBytes.end(), payload.ServerToClientKey.begin(), payload.ServerToClientKey.end());

    writer.Write<uint8>(static_cast<uint8>(payload.AllowedServerAddresses.size()));
    for (const std::string& address : payload.AllowedServerAddresses)
    {
        writer.Write<uint16>(static_cast<uint16>(address.size()));
        outBytes.insert(outBytes.end(), address.begin(), address.end());
    }
    outBytes.insert(outBytes.end(), payload.UserData.begin(), payload.UserData.end());
}

bool DeserializePayload(std::span<const uint8> bytes, ConnectTokenPayload& outPayload)
{
    LittleEndianReader reader(bytes);
    ConnectTokenPayload payload{};

    if (!reader.Read(payload.ProtocolVersion) ||
        !reader.Read(payload.ProtocolId) ||
        !reader.Read(payload.ClientId) ||
        !reader.Read(payload.CreateTimestampSec) ||
        !reader.Read(payload.ExpireTimestampSec))
    {
        return false;
    }

    const uint8* rawBytes = nullptr;
    if (!reader.Take(kNetKeyBytes, rawBytes))
    {
        return false;
    }
    std::memcpy(payload.ClientToServerKey.data(), rawBytes, kNetKeyBytes);

    if (!reader.Take(kNetKeyBytes, rawBytes))
    {
        return false;
    }
    std::memcpy(payload.ServerToClientKey.data(), rawBytes, kNetKeyBytes);

    uint8 addressCount = 0u;
    if (!reader.Read(addressCount) || addressCount == 0u ||
        addressCount > kMaxConnectTokenServerAddresses)
    {
        return false;
    }

    payload.AllowedServerAddresses.reserve(addressCount);
    for (uint8 i = 0u; i < addressCount; ++i)
    {
        uint16 length = 0u;
        if (!reader.Read(length) || length == 0u || length > kMaxConnectTokenAddressBytes)
        {
            return false;
        }
        if (!reader.Take(length, rawBytes))
        {
            return false;
        }
        payload.AllowedServerAddresses.emplace_back(reinterpret_cast<const char*>(rawBytes), length);
    }

    if (!reader.Take(kConnectTokenUserDataBytes, rawBytes))
    {
        return false;
    }
    std::memcpy(payload.UserData.data(), rawBytes, kConnectTokenUserDataBytes);

    if (!reader.AtEnd())
    {
        return false;
    }

    outPayload = std::move(payload);
    return true;
}

} // namespace

ConnectTokenResult SealConnectToken(const ConnectTokenPayload& payload,
                                    const NetKey& privateKey,
                                    SealedConnectToken& outToken,
                                    const NetNonce* explicitNonce)
{
    if (payload.ExpireTimestampSec <= payload.CreateTimestampSec)
    {
        return ConnectTokenResult::InvalidToken;
    }
    if (!ValidateAddressList(payload.AllowedServerAddresses))
    {
        return ConnectTokenResult::InvalidAddressList;
    }

    NetNonce nonce{};
    if (explicitNonce != nullptr)
    {
        nonce = *explicitNonce;
    }
    else if (!FillSecureRandomBytes(nonce))
    {
        return ConnectTokenResult::InvalidToken;
    }

    std::vector<uint8> plaintext;
    SerializePayload(payload, plaintext);

    const std::array<uint8, kTokenAadBytes> aad =
        BuildTokenAad(payload.ProtocolVersion, payload.ProtocolId, payload.ExpireTimestampSec);

    std::vector<uint8> sealed;
    const bool encrypted = ChaCha20Poly1305Encrypt(privateKey, nonce, aad, plaintext, sealed);
    if (!plaintext.empty())
    {
        SecureZeroBytes(plaintext.data(), plaintext.size());
    }
    if (!encrypted)
    {
        return ConnectTokenResult::InvalidToken;
    }

    outToken.ProtocolVersion = payload.ProtocolVersion;
    outToken.ProtocolId = payload.ProtocolId;
    outToken.ExpireTimestampSec = payload.ExpireTimestampSec;
    outToken.Nonce = nonce;
    outToken.CiphertextAndTag = std::move(sealed);
    return ConnectTokenResult::Ok;
}

ConnectTokenResult OpenConnectToken(const SealedConnectToken& token,
                                    const NetKey& privateKey,
                                    uint8 expectedProtocolVersion,
                                    uint64 expectedProtocolId,
                                    uint64 currentTimestampSec,
                                    ConnectTokenPayload& outPayload)
{
    if (token.CiphertextAndTag.size() < kNetAuthTagBytes)
    {
        return ConnectTokenResult::InvalidToken;
    }
    if (token.ProtocolVersion != expectedProtocolVersion || token.ProtocolId != expectedProtocolId)
    {
        return ConnectTokenResult::ProtocolMismatch;
    }
    if (currentTimestampSec >= token.ExpireTimestampSec)
    {
        return ConnectTokenResult::Expired;
    }

    const std::array<uint8, kTokenAadBytes> aad =
        BuildTokenAad(token.ProtocolVersion, token.ProtocolId, token.ExpireTimestampSec);

    std::vector<uint8> plaintext;
    if (!ChaCha20Poly1305Decrypt(privateKey, token.Nonce, aad, token.CiphertextAndTag, plaintext))
    {
        return ConnectTokenResult::AuthenticationFailed;
    }

    ConnectTokenPayload payload{};
    const bool deserialized = DeserializePayload(plaintext, payload);
    if (!plaintext.empty())
    {
        SecureZeroBytes(plaintext.data(), plaintext.size());
    }
    if (!deserialized)
    {
        return ConnectTokenResult::InvalidToken;
    }

    if (payload.ProtocolVersion != token.ProtocolVersion ||
        payload.ProtocolId != token.ProtocolId ||
        payload.ExpireTimestampSec != token.ExpireTimestampSec ||
        payload.ExpireTimestampSec <= payload.CreateTimestampSec)
    {
        return ConnectTokenResult::InvalidToken;
    }

    outPayload = std::move(payload);
    return ConnectTokenResult::Ok;
}

void SerializeSealedConnectToken(const SealedConnectToken& token, std::vector<uint8>& outBytes)
{
    outBytes.clear();
    LittleEndianWriter writer(outBytes);
    writer.Write<uint8>(token.ProtocolVersion);
    writer.Write<uint64>(token.ProtocolId);
    writer.Write<uint64>(token.ExpireTimestampSec);
    outBytes.insert(outBytes.end(), token.Nonce.begin(), token.Nonce.end());
    writer.Write<uint32>(static_cast<uint32>(token.CiphertextAndTag.size()));
    outBytes.insert(outBytes.end(), token.CiphertextAndTag.begin(), token.CiphertextAndTag.end());
}

bool DeserializeSealedConnectToken(std::span<const uint8> bytes, SealedConnectToken& outToken)
{
    LittleEndianReader reader(bytes);
    SealedConnectToken token{};

    if (!reader.Read(token.ProtocolVersion) ||
        !reader.Read(token.ProtocolId) ||
        !reader.Read(token.ExpireTimestampSec))
    {
        return false;
    }

    const uint8* rawBytes = nullptr;
    if (!reader.Take(kNetNonceBytes, rawBytes))
    {
        return false;
    }
    std::memcpy(token.Nonce.data(), rawBytes, kNetNonceBytes);

    uint32 bodySize = 0u;
    if (!reader.Read(bodySize) || bodySize < kNetAuthTagBytes)
    {
        return false;
    }
    if (!reader.Take(bodySize, rawBytes))
    {
        return false;
    }
    token.CiphertextAndTag.assign(rawBytes, rawBytes + bodySize);

    if (!reader.AtEnd())
    {
        return false;
    }

    outToken = std::move(token);
    return true;
}

bool ExtractConnectTokenTag(const SealedConnectToken& token, NetAuthTag& outTag)
{
    if (token.CiphertextAndTag.size() < kNetAuthTagBytes)
    {
        return false;
    }
    const size_t offset = token.CiphertextAndTag.size() - kNetAuthTagBytes;
    std::memcpy(outTag.data(), token.CiphertextAndTag.data() + offset, kNetAuthTagBytes);
    return true;
}

bool IsServerAddressAllowed(const ConnectTokenPayload& payload, std::string_view serverAddress)
{
    for (const std::string& allowed : payload.AllowedServerAddresses)
    {
        if (allowed == serverAddress)
        {
            return true;
        }
    }
    return false;
}

ConnectTokenReplayCache::ConnectTokenReplayCache(uint32 capacity)
    : m_Capacity(std::max<uint32>(1u, capacity))
{
}

void ConnectTokenReplayCache::PruneExpired(uint64 currentTimestampSec)
{
    std::erase_if(m_Entries, [currentTimestampSec](const Entry& entry) {
        return entry.ExpireTimestampSec <= currentTimestampSec;
    });
}

bool ConnectTokenReplayCache::Contains(const NetAuthTag& tokenTag, uint64 currentTimestampSec) const
{
    for (const Entry& entry : m_Entries)
    {
        if (entry.ExpireTimestampSec > currentTimestampSec &&
            ConstantTimeEquals(entry.Tag, tokenTag))
        {
            return true;
        }
    }
    return false;
}

bool ConnectTokenReplayCache::TryConsume(const NetAuthTag& tokenTag,
                                         uint64 expireTimestampSec,
                                         uint64 currentTimestampSec)
{
    PruneExpired(currentTimestampSec);
    if (expireTimestampSec <= currentTimestampSec)
    {
        return false;
    }
    if (Contains(tokenTag, currentTimestampSec))
    {
        return false;
    }

    if (m_Entries.size() >= m_Capacity)
    {
        m_Entries.pop_front();
    }
    m_Entries.push_back(Entry{tokenTag, expireTimestampSec});
    return true;
}

void ConnectTokenReplayCache::Clear()
{
    m_Entries.clear();
}

} // namespace GameEngine::Networking
