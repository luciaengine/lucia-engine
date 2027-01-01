#pragma once

#include "Mathematics/MulAdd.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>

namespace GameEngine::Math
{

namespace InterpolationDetail
{
constexpr double Fraction(float a, float b, float value)
{
    return (static_cast<double>(value) - a) / (static_cast<double>(b) - a);
}

constexpr float Blend(float a, float b, double t)
{
    if (t == 1.0)
        return b;
    return static_cast<float>(a + (static_cast<double>(b) - a) * t);
}
} // namespace InterpolationDetail

namespace FloatToIntegerDetail
{

// 2^digits of `Integer` as a `Float`: exact, and one past the largest value that `Integer` holds.
template <typename Integer, typename Float>
constexpr Float IntegerRangeEnd()
{
    Float end = 1;
    for (int bit = 0; bit < std::numeric_limits<Integer>::digits; ++bit)
        end *= 2;
    return end;
}

// `whole` (a float with no fraction, or NaN, or an infinity) as an `Integer`. NaN fails both compares.
template <typename Integer, typename Float>
bool TryWholeToInteger(Float whole, Integer& outValue)
{
    constexpr Float kEnd = IntegerRangeEnd<Integer, Float>();
    constexpr Float kStart = std::numeric_limits<Integer>::is_signed ? -kEnd : Float(0);
    if (!(whole >= kStart && whole < kEnd))
        return false;
    outValue = static_cast<Integer>(whole);
    return true;
}

} // namespace FloatToIntegerDetail

/// The floor of `value` as an `Integer`. False, with `outValue` unchanged, for NaN, an infinity or a floor
/// that `Integer` does not hold: the cast of such a value is undefined, and CPUs give different results.
template <typename Integer, typename Float>
bool TryFloorToInteger(Float value, Integer& outValue)
{
    return FloatToIntegerDetail::TryWholeToInteger(std::floor(value), outValue);
}

/// The ceiling of `value` as an `Integer`. False, with `outValue` unchanged, as TryFloorToInteger.
template <typename Integer, typename Float>
bool TryCeilToInteger(Float value, Integer& outValue)
{
    return FloatToIntegerDetail::TryWholeToInteger(std::ceil(value), outValue);
}

constexpr float Lerp(float a, float b, float t) { return InterpolationDetail::Blend(a, b, t); }
constexpr double Lerp(double a, double b, double t) { return t == 1.0 ? b : a + (b - a) * t; }

constexpr float InverseLerp(float a, float b, float value)
{
    return a != b ? static_cast<float>(InterpolationDetail::Fraction(a, b, value)) : 0.0f;
}
constexpr float Clamp01(float t) { return t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t); }
constexpr double Clamp01(double t) { return t < 0.0 ? 0.0 : (t > 1.0 ? 1.0 : t); }

/// current moved toward target by at most maxStep. maxStep is a distance for one call, in the
/// unit of current and target: multiply a rate by the time step. The result never passes
/// target. A zero, negative or NaN maxStep returns current.
constexpr float MoveTowards(float current, float target, float maxStep)
{
    if (!(maxStep > 0.0f))
        return current;
    const float delta = target - current;
    if (delta > maxStep)
        return current + maxStep;
    if (delta < -maxStep)
        return current - maxStep;
    return target;
}

constexpr float SmoothStep(float edge0, float edge1, float x)
{
    const float t = static_cast<float>(std::clamp(InterpolationDetail::Fraction(edge0, edge1, x), 0.0, 1.0));
    return t * t * MulAdd(-2.0f, t, 3.0f);
}

constexpr double SmoothStep(double edge0, double edge1, double x)
{
    const double t = std::clamp((x - edge0) / (edge1 - edge0), 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

// The quintic step: like SmoothStep, with zero first and second derivatives at
// both edges.
constexpr float SmootherStep(float edge0, float edge1, float x)
{
    const float t = static_cast<float>(std::clamp(InterpolationDetail::Fraction(edge0, edge1, x), 0.0, 1.0));
    return t * t * t * MulAdd(t, MulAdd(t, 6.0f, -15.0f), 10.0f);
}

// The fractional part, in [0, 1): x - floor(x). Negative inputs wrap upward
// (Fract(-0.25) is 0.75), as in shading languages.
inline float Fract(float x)
{
    const float fraction = x - std::floor(x);
    return fraction == 1.0f ? std::nextafter(1.0f, 0.0f) : fraction;
}
inline double Fract(double x) { return x - std::floor(x); }

// Wrap into [0, period). If a negative remainder rounds up to the finite period,
// use the closest float below that endpoint.
// A period of zero or less returns value unchanged.
inline float Wrap(float value, float period)
{
    if (period <= 0.0f)
        return value;
    float wrapped = std::fmod(value, period);
    if (wrapped < 0.0f)
    {
        wrapped += period;
        if (wrapped == period && std::isfinite(period))
            return std::nextafter(period, 0.0f);
    }
    return wrapped;
}
inline double Wrap(double value, double period)
{
    if (period <= 0.0)
        return value;
    double wrapped = std::fmod(value, period);
    if (wrapped < 0.0)
        wrapped += period;
    return wrapped;
}

constexpr float Remap(float inMin, float inMax, float outMin, float outMax, float v)
{
    if (inMin == inMax || v == inMin)
        return outMin;
    if (v == inMax)
        return outMax;

    const double inputSpan = static_cast<double>(inMax) - inMin;
    const double outputSpan = static_cast<double>(outMax) - outMin;
    const double fromStart = static_cast<double>(v) - inMin;
    const double fromEnd = static_cast<double>(v) - inMax;

    // Use the nearest of the two endpoints and zero as the affine origin.
    // Subtracting a distant origin can erase the entire input before scaling.
    // std::abs(double) becomes constexpr in C++23.
    const auto magnitude = [](double x) { return x < 0.0 ? -x : x; };
    if (magnitude(v) < std::min(magnitude(fromStart), magnitude(fromEnd)))
    {
        // Products of two float endpoints are exact in double.
        const double interceptNumerator = static_cast<double>(inMax) * outMin - static_cast<double>(inMin) * outMax;
        return static_cast<float>((interceptNumerator + v * outputSpan) / inputSpan);
    }
    if (magnitude(fromEnd) < magnitude(fromStart))
        return static_cast<float>(outMax + fromEnd * outputSpan / inputSpan);
    return static_cast<float>(outMin + fromStart * outputSpan / inputSpan);
}

// Interpolates two 0xAARRGGBB colours in PREMULTIPLIED alpha, as css-color-4
// 13.3 requires: each colour's channels are scaled by its own alpha, the
// results are interpolated, and the interpolated channels are divided back out
// by the interpolated alpha.
//
// The premultiply step is what keeps a colour's hue constant while it fades.
// CSS `transparent` is rgba(0, 0, 0, 0), so interpolating channels directly
// would pull them toward black on the way out and the element would darken
// rather than simply disappear.
inline uint32_t LerpColorARGB(uint32_t a, uint32_t b, float t)
{
    auto channel = [](uint32_t c, int shift) -> float {
        return static_cast<float>((c >> shift) & 0xFFu);
    };
    auto pack = [](float v) -> uint32_t {
        return static_cast<uint32_t>(std::clamp(v + 0.5f, 0.0f, 255.0f));
    };

    const float aA = channel(a, 24);
    const float bA = channel(b, 24);
    const float outA = Lerp(aA, bA, t);
    // Fully transparent result: premultiplied space holds no colour to recover,
    // and un-premultiplying would divide by zero.
    if (outA <= 0.0f)
        return 0u;

    const float aWeight = aA * (1.0f / 255.0f);
    const float bWeight = bA * (1.0f / 255.0f);
    const float unPremultiply = 255.0f / outA;

    auto lerpChannel = [&](int shift) -> uint32_t {
        const float premultiplied =
            Lerp(channel(a, shift) * aWeight, channel(b, shift) * bWeight, t);
        return pack(premultiplied * unPremultiply);
    };

    return (pack(outA) << 24) |
           (lerpChannel(16) << 16) |
           (lerpChannel(8) << 8) |
            lerpChannel(0);
}

} // namespace GameEngine::Math
