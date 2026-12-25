// Apple macOS 15 deployment-target compatibility helper for upstream-native floating-point parsing.
// Apple libc++ gates std::from_chars(..., double&) on macOS 26.0+, so on Apple targets generated
// wrappers substitute thread-safe C-locale strtod_l while keeping upstream-native/ verbatim.
#pragma once

#include <charconv>
#include <cstdlib>
#include <cstring>
#include <string>
#include <xlocale.h>

namespace treegen_apple_compat
{

inline std::from_chars_result FromCharsDouble(const char* first, const char* last, double& value)
{
    const char* scan = first;
    while (scan < last && *scan != ',' && *scan != ' ')
        ++scan;
    const size_t len = static_cast<size_t>(scan - first);

    char stackBuf[64];
    char* endPtr = nullptr;
    if (len < sizeof(stackBuf))
    {
        std::memcpy(stackBuf, first, len);
        stackBuf[len] = '\0';
        const double parsed = strtod_l(stackBuf, &endPtr, nullptr);
        if (endPtr == stackBuf)
            return {first, std::errc::invalid_argument};
        value = parsed;
        return {first + (endPtr - stackBuf), std::errc{}};
    }

    std::string owned(first, len);
    const double parsed = strtod_l(owned.c_str(), &endPtr, nullptr);
    if (endPtr == owned.c_str())
        return {first, std::errc::invalid_argument};
    value = parsed;
    return {first + (endPtr - owned.c_str()), std::errc{}};
}

} // namespace treegen_apple_compat
