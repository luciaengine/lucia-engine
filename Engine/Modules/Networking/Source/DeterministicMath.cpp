#include "Networking/DeterministicMath.h"

#include "Mathematics/Transcendental.h"
#include "Types/Fnv1a.h"

#include <cmath>
#include <limits>

namespace GameEngine::Networking
{
namespace DMath
{

namespace Detail = GameEngine::Math::TranscendentalDetail;

float64 Sqrt(float64 x)
{
    // IEEE-754 sqrt is required to be correctly rounded to nearest-even by hardware/spec.
    return std::sqrt(x);
}

float64 Floor(float64 x)
{
    return std::floor(x);
}

float64 Ceil(float64 x)
{
    return std::ceil(x);
}

float64 Sin(float64 x)
{
    return GameEngine::Math::Sin(x);
}

float64 Cos(float64 x)
{
    const float64 ax = std::fabs(x);
    if (!(ax <= Detail::kMediumLimit))
        return std::numeric_limits<float64>::quiet_NaN();
    if (ax < 0x1p-27)
        return 1.0;
    if (ax <= Detail::kKernelLimit)
        return Detail::KernelCos(x, 0.0);
    float64 y0 = 0.0;
    float64 y1 = 0.0;
    const int32 n = Detail::ReduceMedium(x, y0, y1);
    return Detail::CosOfQuadrant(n, y0, y1);
}

float64 Tan(float64 x)
{
    const float64 c = Cos(x);
    if (c == 0.0)
        return std::numeric_limits<float64>::quiet_NaN();
    return Sin(x) / c;
}

float64 Atan(float64 x)
{
    if (std::isnan(x))
        return std::numeric_limits<float64>::quiet_NaN();
    return Detail::Atan(x);
}

float64 Atan2(float64 y, float64 x)
{
    return GameEngine::Math::Atan2(y, x);
}

float64 Asin(float64 x)
{
    if (std::isnan(x) || x < -1.0 || x > 1.0)
        return std::numeric_limits<float64>::quiet_NaN();
    if (x == 1.0)
        return 0.5 * Detail::kPi;
    if (x == -1.0)
        return -0.5 * Detail::kPi;
    return Atan2(x, Sqrt(1.0 - x * x));
}

float64 Acos(float64 x)
{
    if (std::isnan(x) || x < -1.0 || x > 1.0)
        return std::numeric_limits<float64>::quiet_NaN();
    if (x == 1.0)
        return 0.0;
    if (x == -1.0)
        return Detail::kPi;
    return Atan2(Sqrt(1.0 - x * x), x);
}

float64 Exp(float64 x)
{
    if (std::isnan(x))
        return std::numeric_limits<float64>::quiet_NaN();
    constexpr float64 kLog2E = 1.44269504088896340736;
    const float64 t = x * kLog2E;
    if (t >= 1024.0)
        return std::numeric_limits<float64>::infinity();
    if (t <= -1075.0)
        return 0.0;
    return Detail::Exp2(t);
}

float64 Log(float64 x)
{
    if (std::isnan(x) || x < 0.0)
        return std::numeric_limits<float64>::quiet_NaN();
    if (x == 0.0)
        return -std::numeric_limits<float64>::infinity();
    if (std::isinf(x))
        return std::numeric_limits<float64>::infinity();
    constexpr float64 kLn2 = 6.93147180559945309417e-01;
    return Detail::Log2(x) * kLn2;
}

float64 Pow(float64 base, float64 exponent)
{
    if (exponent == 0.0)
        return 1.0;
    if (base == 1.0)
        return 1.0;
    if (std::isnan(base) || std::isnan(exponent))
        return std::numeric_limits<float64>::quiet_NaN();
    const float64 absBase = std::fabs(base);
    const float64 absExp = std::fabs(exponent);
    const bool expIsInt = absExp >= 0x1p52 || Floor(absExp) == absExp;
    const bool expIsOdd = expIsInt && absExp < 0x1p52 && (static_cast<int64>(absExp) & 1) != 0;
    const bool negative = base < 0.0 && expIsOdd;
    if (absBase == 0.0)
        return exponent < 0.0 ? std::numeric_limits<float64>::infinity() : 0.0;
    if (base < 0.0 && !expIsInt)
        return std::numeric_limits<float64>::quiet_NaN();

    const float64 t = exponent * Detail::Log2(absBase);
    float64 mag = 0.0;
    if (t >= 1024.0)
        mag = std::numeric_limits<float64>::infinity();
    else if (t > -1075.0)
        mag = Detail::Exp2(t);
    return negative ? -mag : mag;
}

} // namespace DMath

namespace
{

uint64 Rotl64(uint64 x, int k)
{
    return (x << k) | (x >> (64 - k));
}

} // namespace

DeterministicRng::DeterministicRng(uint64 seed)
{
    Seed(seed);
}

void DeterministicRng::Seed(uint64 seed)
{
    uint64 s = seed;
    for (int i = 0; i < 4; ++i)
    {
        s = Hashing::SplitMix64(s);
        m_State[i] = s;
    }
}

uint64 DeterministicRng::NextU64()
{
    const uint64 result = Rotl64(m_State[1] * 5ull, 7) * 9ull;
    const uint64 t = m_State[1] << 17;

    m_State[2] ^= m_State[0];
    m_State[3] ^= m_State[1];
    m_State[1] ^= m_State[2];
    m_State[0] ^= m_State[3];

    m_State[2] ^= t;
    m_State[3] = Rotl64(m_State[3], 45);
    return result;
}

uint32 DeterministicRng::NextU32()
{
    return static_cast<uint32>(NextU64() >> 32u);
}

float64 DeterministicRng::NextUnitFloat64()
{
    constexpr float64 kScale = 1.0 / static_cast<float64>(1ull << 53);
    return static_cast<float64>(NextU64() >> 11u) * kScale;
}

int32 DeterministicRng::NextRange(int32 minInclusive, int32 maxExclusive)
{
    if (maxExclusive <= minInclusive)
        return minInclusive;
    const uint64 span = static_cast<uint64>(static_cast<int64>(maxExclusive) - minInclusive);
    return static_cast<int32>(static_cast<int64>(minInclusive) +
                              static_cast<int64>(NextU64() % span));
}

} // namespace GameEngine::Networking
