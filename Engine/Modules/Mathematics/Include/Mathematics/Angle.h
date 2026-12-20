#pragma once

#include <cmath>
#include <numbers>

namespace GameEngine::Mathematics
{

/// An angle in radians. A script API declaration spells an angle with this alias, so every
/// binding knows the value is an angle: C++ and C# keep radians, and the public TypeScript API
/// takes degrees.
using Radians = float;

/// Degrees to radians.
constexpr Radians ToRadians(float degrees) noexcept { return degrees * (std::numbers::pi_v<float> / 180.0f); }

/// Radians to degrees.
constexpr float ToDegrees(Radians radians) noexcept { return radians * static_cast<float>(180.0 / std::numbers::pi); }

/// The angle wrapped into one turn, in radians, in the range [-pi, pi). The remainder is exact, so
/// an angle that is already in the range comes back unchanged.
inline Radians WrapAngle(Radians radians) noexcept
{
    constexpr Radians kTurn = 2.0f * std::numbers::pi_v<float>;
    const Radians wrapped = std::remainder(radians, kTurn);
    return wrapped >= std::numbers::pi_v<float> ? wrapped - kTurn : wrapped;
}

/// The shortest signed turn from `from` to `to`, in radians, in the range [-pi, pi). A positive
/// value turns in the direction of increasing angle.
inline Radians SignedAngleDifference(Radians from, Radians to) noexcept
{
    constexpr Radians kHalfTurn = std::numbers::pi_v<float>;
    if (std::abs(from) > kHalfTurn)
        from = WrapAngle(from);
    if (std::abs(to) > kHalfTurn)
        to = WrapAngle(to);

    double difference = static_cast<double>(to) - from;
    if (std::abs(difference) >= kHalfTurn)
    {
        // Shift the larger endpoint first so a tiny offset from the half-turn keeps its sign.
        const double halfTurn = std::copysign(static_cast<double>(kHalfTurn), difference);
        const double excess = std::abs(to) >= std::abs(from) ? (to - halfTurn) - from : to - (from + halfTurn);
        if (excess == 0.0)
            return -kHalfTurn;
        if (std::signbit(excess) == std::signbit(difference))
            difference = excess - halfTurn;
    }
    const Radians result = static_cast<Radians>(difference);
    // A positive turn just below pi can round up to the excluded endpoint.
    return result == kHalfTurn ? std::nextafter(kHalfTurn, 0.0f) : result;
}

/// The angle a fraction `t` of the shortest turn from `from` to `to`, in radians, wrapped into
/// [-pi, pi). At `t` 0, and at any `t` when the angles are equal, it is `from` when `from` is in that range.
inline Radians LerpAngle(Radians from, Radians to, float t) noexcept
{
    return WrapAngle(from + SignedAngleDifference(from, to) * t);
}

} // namespace GameEngine::Mathematics
