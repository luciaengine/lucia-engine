#pragma once

#include "AlltagTypes.h"
#include "Mathematics/Vector3.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string_view>

namespace GameEngine::AlltagJs::Math
{

inline constexpr float kPi = 3.14159265358979323846f;
inline constexpr float kTwoPi = 6.28318530717958647692f;
inline constexpr float kHalfPi = 1.57079632679489661923f;
inline constexpr float kDegToRad = kPi / 180.0f;

inline constexpr Mathematics::Vector3 kAxisX{1.0f, 0.0f, 0.0f};
inline constexpr Mathematics::Vector3 kAxisY{0.0f, 1.0f, 0.0f};
inline constexpr Mathematics::Vector3 kAxisZ{0.0f, 0.0f, 1.0f};
inline constexpr Mathematics::Vector3 kOrigin{0.0f, 0.0f, 0.0f};

inline float Dot(const Mathematics::Vector3& a, const Mathematics::Vector3& b) noexcept
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

inline Mathematics::Vector3 Cross(const Mathematics::Vector3& a, const Mathematics::Vector3& b) noexcept
{
    return Mathematics::Vector3(
        a.y * b.z - a.z * b.y,
        a.z * b.x - a.x * b.z,
        a.x * b.y - a.y * b.x);
}

inline float Length(const Mathematics::Vector3& a) noexcept
{
    return std::sqrt(Dot(a, a));
}

inline Mathematics::Vector3 SafeNormalize(const Mathematics::Vector3& a,
                                          const Mathematics::Vector3& fallback = kAxisY) noexcept
{
    const float len = Length(a);
    if (!(len > 1e-8f) || !std::isfinite(len))
        return fallback;
    const float inv = 1.0f / len;
    return Mathematics::Vector3(a.x * inv, a.y * inv, a.z * inv);
}

inline float Clamp(float value, float lo = 0.0f, float hi = 1.0f) noexcept
{
    return std::min(hi, std::max(lo, value));
}

inline bool IsFinite(const Mathematics::Vector3& v) noexcept
{
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

inline uint32_t HashMix(uint32_t h, std::string_view key) noexcept
{
    for (unsigned char c : key)
    {
        h ^= static_cast<uint32_t>(c);
        h *= 16777619u;
    }
    h ^= 255u;
    h *= 16777619u;
    return h;
}

inline uint32_t HashFinalize(uint32_t h) noexcept
{
    h ^= h >> 16u;
    h *= 0x7feb352du;
    h ^= h >> 15u;
    h *= 0x846ca68bu;
    h ^= h >> 16u;
    return h;
}

inline uint32_t HashKeys(uint32_t seed, std::string_view k1, std::string_view k2 = {}) noexcept
{
    uint32_t h = 2166136261u;
    // Hash decimal seed string to match AlltagJS Math.hash semantics.
    char buf[16];
    int len = 0;
    uint32_t v = seed;
    if (v == 0u)
    {
        buf[len++] = '0';
    }
    else
    {
        char rev[16];
        int rlen = 0;
        while (v > 0u)
        {
            rev[rlen++] = static_cast<char>('0' + (v % 10u));
            v /= 10u;
        }
        while (rlen > 0)
            buf[len++] = rev[--rlen];
    }
    h = HashMix(h, std::string_view(buf, static_cast<std::size_t>(len)));
    if (!k1.empty())
        h = HashMix(h, k1);
    if (!k2.empty())
        h = HashMix(h, k2);
    return HashFinalize(h);
}

inline float SampleUnit(uint32_t seed, std::string_view k1, std::string_view k2 = {}) noexcept
{
    return static_cast<float>(HashKeys(seed, k1, k2)) / 4294967296.0f;
}

inline Mathematics::Vector3 TransformDir(const AlltagRigidFrame& f, const Mathematics::Vector3& v) noexcept
{
    return Mathematics::Vector3(
        v.x * f.X.x + v.y * f.Y.x + v.z * f.Z.x,
        v.x * f.X.y + v.y * f.Y.y + v.z * f.Z.y,
        v.x * f.X.z + v.y * f.Y.z + v.z * f.Z.z);
}

inline Mathematics::Vector3 TransformPoint(const AlltagRigidFrame& f, const Mathematics::Vector3& p) noexcept
{
    const Mathematics::Vector3 d = TransformDir(f, p);
    return Mathematics::Vector3(f.Origin.x + d.x, f.Origin.y + d.y, f.Origin.z + d.z);
}

inline Mathematics::Vector3 InverseTransformDir(const AlltagRigidFrame& f, const Mathematics::Vector3& v) noexcept
{
    return Mathematics::Vector3(Dot(f.X, v), Dot(f.Y, v), Dot(f.Z, v));
}

inline AlltagRigidFrame Compose(const AlltagRigidFrame& a, const AlltagRigidFrame& b) noexcept
{
    AlltagRigidFrame out{};
    out.X = TransformDir(a, b.X);
    out.Y = TransformDir(a, b.Y);
    out.Z = TransformDir(a, b.Z);
    out.Origin = TransformPoint(a, b.Origin);
    return out;
}

inline AlltagRigidFrame Translate(const Mathematics::Vector3& origin) noexcept
{
    AlltagRigidFrame f{};
    f.Origin = origin;
    return f;
}

// Rodrigues rotation around unit `axis` carrying rest `pivot` to `to`.
inline AlltagRigidFrame Hinge(const Mathematics::Vector3& axis,
                              float angle,
                              const Mathematics::Vector3& pivot = kOrigin,
                              const Mathematics::Vector3& to = kOrigin) noexcept
{
    const Mathematics::Vector3 u = SafeNormalize(axis, kAxisY);
    const float s = std::sin(angle);
    const float c = std::cos(angle);
    const float k = 1.0f - c;
    auto turn = [&](const Mathematics::Vector3& v) -> Mathematics::Vector3 {
        const Mathematics::Vector3 cx = Cross(u, v);
        const float d = Dot(u, v) * k;
        return Mathematics::Vector3(
            v.x * c + cx.x * s + u.x * d,
            v.y * c + cx.y * s + u.y * d,
            v.z * c + cx.z * s + u.z * d);
    };
    AlltagRigidFrame f{};
    f.X = turn(kAxisX);
    f.Y = turn(kAxisY);
    f.Z = turn(kAxisZ);
    const Mathematics::Vector3 rp = TransformDir(f, pivot);
    f.Origin = Mathematics::Vector3(to.x - rp.x, to.y - rp.y, to.z - rp.z);
    return f;
}

inline AlltagRigidFrame HingeInPlace(const Mathematics::Vector3& axis,
                                     float angle,
                                     const Mathematics::Vector3& pivot) noexcept
{
    return Hinge(axis, angle, pivot, pivot);
}

inline bool IsRightHandedRigid(const AlltagRigidFrame& f) noexcept
{
    if (!IsFinite(f.Origin) || !IsFinite(f.X) || !IsFinite(f.Y) || !IsFinite(f.Z))
        return false;
    if (std::fabs(Dot(f.X, f.X) - 1.0f) > 1e-3f ||
        std::fabs(Dot(f.Y, f.Y) - 1.0f) > 1e-3f ||
        std::fabs(Dot(f.Z, f.Z) - 1.0f) > 1e-3f)
        return false;
    return std::fabs(Dot(Cross(f.X, f.Y), f.Z) - 1.0f) <= 1e-3f;
}

inline std::array<float, 16> ToMatrixColumnMajor(const AlltagRigidFrame& f) noexcept
{
    return {{
        f.X.x, f.X.y, f.X.z, 0.0f,
        f.Y.x, f.Y.y, f.Y.z, 0.0f,
        f.Z.x, f.Z.y, f.Z.z, 0.0f,
        f.Origin.x, f.Origin.y, f.Origin.z, 1.0f,
    }};
}

} // namespace GameEngine::AlltagJs::Math
