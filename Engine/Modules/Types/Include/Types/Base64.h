#pragma once

#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>

namespace GameEngine
{

namespace Base64Detail
{
inline size_t EncodedSize(size_t length, size_t maxSize)
{
    const size_t groups = length / 3 + (length % 3 != 0);
    if (groups > maxSize / 4)
        throw std::length_error("Base64 output exceeds maximum string size");
    return groups * 4;
}
} // namespace Base64Detail

/// Standard Base64 (RFC 4648, `+` and `/`, `=` padding) of `length` bytes at `data`.
inline std::string Base64Encode(const uint8_t* data, size_t length)
{
    static constexpr char kTable[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

    std::string result;
    result.resize(Base64Detail::EncodedSize(length, result.max_size()), '=');
    size_t input = 0;
    size_t output = 0;
    for (; length - input >= 3; input += 3)
    {
        const uint32_t bits = (static_cast<uint32_t>(data[input]) << 16) |
                              (static_cast<uint32_t>(data[input + 1]) << 8) | data[input + 2];
        result[output++] = kTable[bits >> 18];
        result[output++] = kTable[(bits >> 12) & 0x3F];
        result[output++] = kTable[(bits >> 6) & 0x3F];
        result[output++] = kTable[bits & 0x3F];
    }
    if (input < length)
    {
        const bool hasSecond = length - input == 2;
        const uint32_t second = hasSecond ? data[input + 1] : 0u;
        result[output] = kTable[data[input] >> 2];
        result[output + 1] = kTable[((data[input] & 3u) << 4) | (second >> 4)];
        if (hasSecond)
            result[output + 2] = kTable[(second & 15u) << 2];
    }
    return result;
}

/// Base64 of the bytes a string holds.
inline std::string Base64Encode(std::string_view bytes)
{
    return Base64Encode(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size());
}

} // namespace GameEngine
