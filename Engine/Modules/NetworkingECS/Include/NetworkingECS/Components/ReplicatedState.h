#pragma once

#include "Networking/NetworkSession.h"
#include "Types/Types.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <span>

namespace GameEngine::NetworkingECS
{

// Opaque versioned property payload synchronized alongside Transform snapshots (e.g. C# [Networked] fields).
struct ReplicatedState
{
    uint32 Version = 0u;
    uint16 PayloadSize = 0u;
    std::array<uint8, Networking::kMaxReplicatedCustomBytes> Payload{};
    bool Dirty = false;

    bool SetBytes(std::span<const uint8> bytes)
    {
        if (bytes.size() > Payload.size())
            return false;
        PayloadSize = static_cast<uint16>(bytes.size());
        if (PayloadSize > 0u)
            std::memcpy(Payload.data(), bytes.data(), PayloadSize);
        ++Version;
        Dirty = true;
        return true;
    }

    std::span<const uint8> Bytes() const
    {
        const size_t n = std::min<size_t>(PayloadSize, Payload.size());
        return std::span<const uint8>(Payload.data(), n);
    }
};

} // namespace GameEngine::NetworkingECS
