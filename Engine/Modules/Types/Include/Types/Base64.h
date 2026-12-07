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
inline constexpr char kStandardTable[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
inline constexpr char kUrlTable[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";

inline size_t EncodedSize(size_t length, size_t maxSize)
{
    const size_t groups = length / 3 + (length % 3 != 0);
    if (groups > maxSize / 4)
        throw std::length_error("Base64 output exceeds maximum string size");
    return groups * 4;
}

/// Base64 of `length` bytes at `data` with the 64-character alphabet `table`.
/// When `pad` is true, `=` fills the final group to 4 characters.
inline std::string Encode(const uint8_t* data, size_t length, const char* table, bool pad)
{
    std::string result;
    result.resize(EncodedSize(length, result.max_size()), '=');
    size_t input = 0;
    size_t output = 0;
    for (; length - input >= 3; input += 3)
    {
        const uint32_t bits = (static_cast<uint32_t>(data[input]) << 16) |
                              (static_cast<uint32_t>(data[input + 1]) << 8) | data[input + 2];
        result[output++] = table[bits >> 18];
        result[output++] = table[(bits >> 12) & 0x3F];
        result[output++] = table[(bits >> 6) & 0x3F];
        result[output++] = table[bits & 0x3F];
    }
    if (input < length)
    {
        const bool hasSecond = length - input == 2;
        const uint32_t second = hasSecond ? data[input + 1] : 0u;
        result[output++] = table[data[input] >> 2];
        result[output++] = table[((data[input] & 3u) << 4) | (second >> 4)];
        if (hasSecond)
            result[output++] = table[(second & 15u) << 2];
    }
    if (!pad)
        result.resize(output);
    return result;
}
} // namespace Base64Detail

/// Standard Base64 (RFC 4648, `+` and `/`, `=` padding) of `length` bytes at `data`.
inline std::string Base64Encode(const uint8_t* data, size_t length)
{
    return Base64Detail::Encode(data, length, Base64Detail::kStandardTable, true);
}

/// Base64 of the bytes a string holds.
inline std::string Base64Encode(std::string_view bytes)
{
    return Base64Encode(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size());
}

/// URL-safe Base64 (RFC 4648 section 5, `-` and `_`, no padding) of `length` bytes at `data`.
inline std::string Base64UrlEncode(const uint8_t* data, size_t length)
{
    return Base64Detail::Encode(data, length, Base64Detail::kUrlTable, false);
}

} // namespace GameEngine
