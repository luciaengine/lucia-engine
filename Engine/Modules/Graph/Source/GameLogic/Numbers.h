#pragma once

#include "Types/ParseNumber.h"

#include <cmath>
#include <limits>
#include <optional>
#include <string_view>

namespace GameEngine::GameLogicNumbers
{

inline float ParseFloatText(std::string_view text, float fallback = 0.0f)
{
    float value;
    return ParseStrictDecimalFloat(text, value) ? value : fallback;
}

inline int TruncateToInt(double value, int fallback = 0)
{
    const double whole = std::trunc(value);
    return whole >= std::numeric_limits<int>::min() && whole <= std::numeric_limits<int>::max()
        ? static_cast<int>(whole) : fallback;
}

inline int ParseIntText(std::string_view text, int fallback = 0)
{
    double value;
    return ParseStrictDecimal(text, value) ? TruncateToInt(value, fallback) : fallback;
}

inline std::optional<int> SequenceIndex(std::string_view port)
{
    constexpr std::string_view kPrefix = "out";
    if (!port.starts_with(kPrefix))
        return std::nullopt;
    const auto index = ParseUnsigned(port.substr(kPrefix.size()));
    if (!index || *index > std::numeric_limits<int>::max())
        return std::nullopt;
    return static_cast<int>(*index);
}

} // namespace GameEngine::GameLogicNumbers
