#pragma once

#include "Types/Fnv1a.h"
#include "Types/Types.h"

#include <cstdint>
#include <span>
#include <string_view>

namespace GameEngine::Simulation::Detail
{

/// Folds a single byte into an FNV-1a 64-bit hash.
inline uint64 FoldByte(uint64 hash, uint8 byteValue) noexcept
{
    return Hashing::Fnv1a64(&byteValue, 1u, hash);
}

/// Folds a 32-bit unsigned integer in little-endian byte order so digests match across platforms and TypeScript.
inline uint64 FoldLittleEndianU32(uint64 hash, uint32 value) noexcept
{
    const uint8 bytes[4] = {
        static_cast<uint8>(value & 0xFFu),
        static_cast<uint8>((value >> 8u) & 0xFFu),
        static_cast<uint8>((value >> 16u) & 0xFFu),
        static_cast<uint8>((value >> 24u) & 0xFFu),
    };
    return Hashing::Fnv1a64(bytes, sizeof(bytes), hash);
}

/// Folds a 64-bit unsigned integer in little-endian byte order so digests match across platforms and TypeScript.
inline uint64 FoldLittleEndianU64(uint64 hash, uint64 value) noexcept
{
    const uint8 bytes[8] = {
        static_cast<uint8>(value & 0xFFu),
        static_cast<uint8>((value >> 8u) & 0xFFu),
        static_cast<uint8>((value >> 16u) & 0xFFu),
        static_cast<uint8>((value >> 24u) & 0xFFu),
        static_cast<uint8>((value >> 32u) & 0xFFu),
        static_cast<uint8>((value >> 40u) & 0xFFu),
        static_cast<uint8>((value >> 48u) & 0xFFu),
        static_cast<uint8>((value >> 56u) & 0xFFu),
    };
    return Hashing::Fnv1a64(bytes, sizeof(bytes), hash);
}

/// Folds a byte span prefixed by its 64-bit little-endian length to avoid boundary collisions.
inline uint64 FoldLengthPrefixedBytes(uint64 hash, std::span<const uint8> bytes) noexcept
{
    hash = FoldLittleEndianU64(hash, static_cast<uint64>(bytes.size()));
    if (!bytes.empty())
        hash = Hashing::Fnv1a64(bytes.data(), bytes.size(), hash);
    return hash;
}

/// Folds UTF-8 text prefixed by its 64-bit little-endian byte length.
inline uint64 FoldLengthPrefixedText(uint64 hash, std::string_view text) noexcept
{
    hash = FoldLittleEndianU64(hash, static_cast<uint64>(text.size()));
    if (!text.empty())
        hash = Hashing::Fnv1a64(text, hash);
    return hash;
}

} // namespace GameEngine::Simulation::Detail
