#pragma once

#include "Types/StringUtils.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>

// Detect whether std::from_chars supports float/double on this platform.
// MSVC and GCC 11+ (libstdc++) provide full charconv; Apple Clang does not.
#include <charconv>
#if defined(__cpp_lib_to_chars) && __cpp_lib_to_chars >= 201611L
    #define GE_FLOAT_CHARCONV_AVAILABLE 1
#elif defined(_MSC_VER) && _MSC_VER >= 1924
    #define GE_FLOAT_CHARCONV_AVAILABLE 1
#endif

#ifndef GE_FLOAT_CHARCONV_AVAILABLE
    #include <cerrno>
    #include <cstdlib>
    #include <cstring>
    #ifdef __APPLE__
        #include <xlocale.h>
    #else
        #include <locale.h>
    #endif
#endif

namespace GameEngine
{

// The outcome of a locale-independent number parse.
enum class ParseNumberStatus : uint8_t
{
    Ok,
    // No number starts the text.
    NoNumber,
    // The text is a number, but past the type's range: an overflow, or an underflow that would
    // round to zero. A subnormal is in range.
    OutOfRange,
};

// Locale-independent float parse of the number at the start of `s`. On Ok, outValue holds the
// value and charsConsumed the count of characters that were part of the number (callers can use
// this to inspect trailing suffixes like "px" or "%"); on any other status both are unchanged.
inline ParseNumberStatus ParseFloat(std::string_view s, float& outValue, size_t& charsConsumed)
{
    if (s.empty())
        return ParseNumberStatus::NoNumber;

#ifdef GE_FLOAT_CHARCONV_AVAILABLE
    float result = 0.0f;
    auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), result);
    if (ec == std::errc::result_out_of_range)
        return ParseNumberStatus::OutOfRange;
    if (ec != std::errc{})
        return ParseNumberStatus::NoNumber;
    outValue = result;
    charsConsumed = static_cast<size_t>(ptr - s.data());
    return ParseNumberStatus::Ok;
#else
    constexpr size_t kBufSize = 128;
    char buf[kBufSize];
    const char* str;
    std::string heap;
    if (s.size() < kBufSize)
    {
        std::memcpy(buf, s.data(), s.size());
        buf[s.size()] = '\0';
        str = buf;
    }
    else
    {
        heap.assign(s.data(), s.size());
        str = heap.c_str();
    }

    static locale_t cLocale = newlocale(LC_NUMERIC_MASK, "C", (locale_t)0);
    char* end = nullptr;
    errno = 0;
    float result = strtof_l(str, &end, cLocale);
    if (end == str)
        return ParseNumberStatus::NoNumber;
    // libc may set ERANGE for a subnormal it represents; from_chars accepts those.
    if (errno == ERANGE && (result == 0.0f || std::isinf(result)))
        return ParseNumberStatus::OutOfRange;
    outValue = result;
    charsConsumed = static_cast<size_t>(end - str);
    return ParseNumberStatus::Ok;
#endif
}

// ParseFloat above for double.
inline ParseNumberStatus ParseDouble(std::string_view s, double& outValue, size_t& charsConsumed)
{
    if (s.empty())
        return ParseNumberStatus::NoNumber;

#ifdef GE_FLOAT_CHARCONV_AVAILABLE
    double result = 0.0;
    auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), result);
    if (ec == std::errc::result_out_of_range)
        return ParseNumberStatus::OutOfRange;
    if (ec != std::errc{})
        return ParseNumberStatus::NoNumber;
    outValue = result;
    charsConsumed = static_cast<size_t>(ptr - s.data());
    return ParseNumberStatus::Ok;
#else
    constexpr size_t kBufSize = 128;
    char buf[kBufSize];
    const char* str;
    std::string heap;
    if (s.size() < kBufSize)
    {
        std::memcpy(buf, s.data(), s.size());
        buf[s.size()] = '\0';
        str = buf;
    }
    else
    {
        heap.assign(s.data(), s.size());
        str = heap.c_str();
    }

    static locale_t cLocale = newlocale(LC_NUMERIC_MASK, "C", (locale_t)0);
    char* end = nullptr;
    errno = 0;
    double result = strtod_l(str, &end, cLocale);
    if (end == str)
        return ParseNumberStatus::NoNumber;
    // libc may set ERANGE for a subnormal it represents; from_chars accepts those.
    if (errno == ERANGE && (result == 0.0 || std::isinf(result)))
        return ParseNumberStatus::OutOfRange;
    outValue = result;
    charsConsumed = static_cast<size_t>(end - str);
    return ParseNumberStatus::Ok;
#endif
}

// Locale-independent float parse. Returns the value on success, nullopt when no number starts
// the text or it is out of a float's range. If charsConsumed is non-null, stores the number of
// characters that were part of the parsed number.
inline std::optional<float> ParseFloat(std::string_view s, size_t* charsConsumed = nullptr)
{
    float value = 0.0f;
    size_t consumed = 0;
    if (ParseFloat(s, value, consumed) != ParseNumberStatus::Ok)
        return std::nullopt;
    if (charsConsumed)
        *charsConsumed = consumed;
    return value;
}

inline std::optional<double> ParseDouble(std::string_view s, size_t* charsConsumed = nullptr)
{
    double value = 0.0;
    size_t consumed = 0;
    if (ParseDouble(s, value, consumed) != ParseNumberStatus::Ok)
        return std::nullopt;
    if (charsConsumed)
        *charsConsumed = consumed;
    return value;
}

namespace Detail
{
inline constexpr std::string_view kNumberWhitespace = " \t\n\r\f\v";

// Both conversion backends receive the same prefix. libc accepts extra signs
// or whitespace if they become the start of a second parse.
inline std::string_view SkipNumberPrefix(std::string_view text)
{
    const auto first = text.find_first_not_of(kNumberWhitespace);
    if (first == std::string_view::npos)
        return {};
    text.remove_prefix(first);
    if (text.front() == '+')
    {
        text.remove_prefix(1);
        if (text.empty() || text.front() == '+' || text.front() == '-' ||
            kNumberWhitespace.find(text.front()) != std::string_view::npos)
            return {};
    }
    return text;
}

inline std::string_view StrictDecimalToken(std::string_view text)
{
    auto number = SkipNumberPrefix(text);
    if (number.empty())
        return {};
    number = number.substr(0, number.find_last_not_of(kNumberWhitespace) + 1);
    const auto magnitude = number.front() == '-' ? number.substr(1) : number;
    if (magnitude.starts_with("0x") || magnitude.starts_with("0X"))
        return {};
    return number;
}
} // namespace Detail

// The number at the start of `text` as std::stof reads one, without its throw: leading ASCII
// space and one '+' are skipped, then ParseFloat reads the number, locale-independent. With
// std::from_chars for float that reads decimal numbers, inf, infinity and nan as std::stof does,
// and no hex, which std::stof takes; where ParseFloat falls back to strtof_l, hex is read too.
// Nullopt when no number starts the text or it is out of a float's range, where std::stof throws.
// If charsConsumed is non-null, it counts the characters read, the leading space and sign
// included. For authored data whose parse must never throw: the web build has no exception
// catching.
inline std::optional<float> ParseLeadingFloat(std::string_view text, size_t* charsConsumed = nullptr)
{
    const auto number = Detail::SkipNumberPrefix(text);
    size_t consumed = 0;
    const auto value = ParseFloat(number, &consumed);
    if (value && charsConsumed)
        *charsConsumed = text.size() - number.size() + consumed;
    return value;
}

// A finite decimal with an optional sign and surrounding ASCII whitespace.
// The entire token must parse, and hex notation is refused on both backends.
inline bool ParseStrictDecimal(std::string_view text, double& outValue)
{
    const auto number = Detail::StrictDecimalToken(text);
    std::size_t consumed = 0;
    const std::optional<double> parsed = ParseDouble(number, &consumed);
    if (!parsed || consumed != number.size() || !std::isfinite(*parsed))
        return false;
    outValue = *parsed;
    return true;
}

// ParseStrictDecimal for a float: the same strict decimal, refused when its magnitude is past a
// float's largest finite value. A refusal leaves outValue unchanged.
inline bool ParseStrictDecimalFloat(std::string_view text, float& outValue)
{
    const auto number = Detail::StrictDecimalToken(text);
    size_t consumed = 0;
    float value = 0.0f;
    const auto status = ParseFloat(number, value, consumed);
    if (status == ParseNumberStatus::NoNumber)
        return false;
    if (status == ParseNumberStatus::Ok && (consumed != number.size() || !std::isfinite(value)))
        return false;

    // Check the wider range only at the boundaries. A value just above float max
    // can round down to it. Underflow within double range may round to signed zero.
    if (status == ParseNumberStatus::OutOfRange || std::abs(value) == std::numeric_limits<float>::max())
    {
        const auto wide = ParseDouble(number, &consumed);
        if (!wide || consumed != number.size() || std::abs(*wide) > std::numeric_limits<float>::max())
            return false;
        if (status == ParseNumberStatus::OutOfRange)
            value = std::copysign(0.0f, static_cast<float>(*wide));
    }
    outValue = value;
    return true;
}

// A whole decimal integer: an optional '-' and digits, nothing before or after them (no space, no
// '+', no hex). The whole text is the number, where ParseFloat reads the number at its start.
// Locale-independent and never throws, unlike std::stoi. Nullopt when the text is not such a number
// or it is past int64_t's range.
inline std::optional<int64_t> ParseInt(std::string_view text)
{
    if (text.empty())
        return std::nullopt;
    int64_t value = 0;
    const char* end = text.data() + text.size();
    const auto [ptr, ec] = std::from_chars(text.data(), end, value);
    if (ec != std::errc{} || ptr != end)
        return std::nullopt;
    return value;
}

// ParseInt above for an unsigned integer: digits only, so "-1" is refused rather than wrapped as
// std::stoull wraps it. Nullopt past uint64_t's range. Base 16 reads hex digits of either case,
// with no "0x" prefix. Bases outside [2, 36] are refused.
inline std::optional<uint64_t> ParseUnsigned(std::string_view text, int base = 10)
{
    if (text.empty() || base < 2 || base > 36)
        return std::nullopt;
    uint64_t value = 0;
    const char* end = text.data() + text.size();
    const auto [ptr, ec] = std::from_chars(text.data(), end, value, base);
    if (ec != std::errc{} || ptr != end)
        return std::nullopt;
    return value;
}

/// Removes the thousands spaces that the number fields show: "-300 000.0001" -> "-300000.0001". The integer
/// part must be a group of 1 to 3 digits, then groups of 3 digits after single spaces. Other text comes back
/// as it is, so "30 00" stays "30 00" and a strict parse then refuses it.
inline std::string RemoveThousandsSpaces(std::string_view text)
{
    const std::string_view trimmed = TrimWhitespaceView(text);
    const std::size_t start = (!trimmed.empty() && (trimmed[0] == '-' || trimmed[0] == '+')) ? 1 : 0;
    const std::size_t intEnd = std::min(trimmed.find_first_of(".eE", start), trimmed.size());
    const std::string_view integer = trimmed.substr(start, intEnd - start);
    if (integer.find(' ') == std::string_view::npos)
        return std::string(text);

    constexpr std::size_t kGroupDigits = 3;
    std::string digits;
    std::size_t groupStart = 0;
    while (groupStart <= integer.size())
    {
        const std::size_t groupEnd = std::min(integer.find(' ', groupStart), integer.size());
        const std::string_view group = integer.substr(groupStart, groupEnd - groupStart);
        const bool sizeValid = groupStart == 0 ? (!group.empty() && group.size() <= kGroupDigits) : group.size() == kGroupDigits;
        if (!sizeValid || !std::all_of(group.begin(), group.end(), [](char c) { return c >= '0' && c <= '9'; }))
            return std::string(text);
        digits += group;
        groupStart = groupEnd + 1;
    }
    std::string result(trimmed.substr(0, start));
    result += digits;
    result += trimmed.substr(intEnd);
    return result;
}

} // namespace GameEngine
