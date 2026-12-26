#pragma once

#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/Vector4.h"

#include <algorithm>
#include <cmath>
#include <compare>
#include <cstddef>
#include <type_traits>

namespace GameEngine::Rendering::CpuShader {

// ----------------------------------------------------------------------------
// Mathematical constants
// ----------------------------------------------------------------------------

inline constexpr float kPi = 3.14159265358979323846f;
inline constexpr float kTwoPi = 2.0f * kPi;
inline constexpr float kHalfPi = 0.5f * kPi;
inline constexpr float kInvPi = 1.0f / kPi;
inline constexpr float kMinGgxAlpha = 1e-4f;

// ----------------------------------------------------------------------------
// Compile-time dimensional analysis: Quantity<Length, Time, Angle, Power>
//
// Solid angle (steradian) is tracked as Angle^2 so irradiance, radiance,
// luminance, and BRDF units participate in the same 4-exponent algebra:
//   - Meters:            < 1,  0,  0,  0>  (m)
//   - Seconds:           < 0,  1,  0,  0>  (s)
//   - Radians:           < 0,  0,  1,  0>  (rad)
//   - Steradians:        < 0,  0,  2,  0>  (sr = rad^2)
//   - Watts:             < 0,  0,  0,  1>  (W)
//   - Irradiance:        <-2,  0,  0,  1>  (W / m^2)
//   - Radiance/Luminance:<-2,  0, -2,  1>  (W / (m^2 * sr))
//   - BrdfValue:         < 0,  0, -2,  0>  (1 / sr)
// ----------------------------------------------------------------------------

template <int Length, int Time, int Angle, int Power, typename Scalar = float>
struct Quantity {
    static_assert(std::is_floating_point_v<Scalar>, "Quantity requires a floating-point scalar type.");

    static constexpr int kLengthExp = Length;
    static constexpr int kTimeExp = Time;
    static constexpr int kAngleExp = Angle;
    static constexpr int kPowerExp = Power;
    using ScalarType = Scalar;

    Scalar Value = Scalar(0);

    constexpr Quantity() = default;
    constexpr explicit Quantity(Scalar rawValue) : Value(rawValue) {}

    static constexpr Quantity FromRaw(Scalar rawValue) { return Quantity(rawValue); }
    constexpr Scalar Raw() const { return Value; }

    constexpr Quantity operator+() const { return *this; }
    constexpr Quantity operator-() const { return Quantity(-Value); }

    constexpr Quantity& operator+=(Quantity rhs) {
        Value += rhs.Value;
        return *this;
    }

    constexpr Quantity& operator-=(Quantity rhs) {
        Value -= rhs.Value;
        return *this;
    }

    constexpr Quantity& operator*=(Scalar scale) {
        Value *= scale;
        return *this;
    }

    constexpr Quantity& operator/=(Scalar scale) {
        Value /= scale;
        return *this;
    }

    friend constexpr bool operator==(Quantity a, Quantity b) { return a.Value == b.Value; }
    friend constexpr auto operator<=>(Quantity a, Quantity b) { return a.Value <=> b.Value; }
};

template <int L, int T, int A, int P, typename S>
constexpr Quantity<L, T, A, P, S> operator+(Quantity<L, T, A, P, S> a, Quantity<L, T, A, P, S> b) {
    return Quantity<L, T, A, P, S>(a.Value + b.Value);
}

template <int L, int T, int A, int P, typename S>
constexpr Quantity<L, T, A, P, S> operator-(Quantity<L, T, A, P, S> a, Quantity<L, T, A, P, S> b) {
    return Quantity<L, T, A, P, S>(a.Value - b.Value);
}

template <int L1, int T1, int A1, int P1, int L2, int T2, int A2, int P2, typename S>
constexpr Quantity<L1 + L2, T1 + T2, A1 + A2, P1 + P2, S> operator*(Quantity<L1, T1, A1, P1, S> a,
                                                                      Quantity<L2, T2, A2, P2, S> b) {
    return Quantity<L1 + L2, T1 + T2, A1 + A2, P1 + P2, S>(a.Value * b.Value);
}

template <int L1, int T1, int A1, int P1, int L2, int T2, int A2, int P2, typename S>
constexpr Quantity<L1 - L2, T1 - T2, A1 - A2, P1 - P2, S> operator/(Quantity<L1, T1, A1, P1, S> a,
                                                                      Quantity<L2, T2, A2, P2, S> b) {
    return Quantity<L1 - L2, T1 - T2, A1 - A2, P1 - P2, S>(a.Value / b.Value);
}

template <int L, int T, int A, int P, typename S>
constexpr Quantity<L, T, A, P, S> operator*(Quantity<L, T, A, P, S> q, S scalar) {
    return Quantity<L, T, A, P, S>(q.Value * scalar);
}

template <int L, int T, int A, int P, typename S>
constexpr Quantity<L, T, A, P, S> operator*(S scalar, Quantity<L, T, A, P, S> q) {
    return Quantity<L, T, A, P, S>(scalar * q.Value);
}

template <int L, int T, int A, int P, typename S>
constexpr Quantity<L, T, A, P, S> operator/(Quantity<L, T, A, P, S> q, S scalar) {
    return Quantity<L, T, A, P, S>(q.Value / scalar);
}

template <int L, int T, int A, int P, typename S>
constexpr Quantity<-L, -T, -A, -P, S> operator/(S scalar, Quantity<L, T, A, P, S> q) {
    return Quantity<-L, -T, -A, -P, S>(scalar / q.Value);
}

// Common physical unit aliases
using Dimensionless = Quantity<0, 0, 0, 0>;
using Meters = Quantity<1, 0, 0, 0>;
using Area = Quantity<2, 0, 0, 0>;
using Volume = Quantity<3, 0, 0, 0>;
using InverseLength = Quantity<-1, 0, 0, 0>;
using Seconds = Quantity<0, 1, 0, 0>;
using Frequency = Quantity<0, -1, 0, 0>;
using Speed = Quantity<1, -1, 0, 0>;
using Acceleration = Quantity<1, -2, 0, 0>;
using Radians = Quantity<0, 0, 1, 0>;
using Steradians = Quantity<0, 0, 2, 0>;
using AngularVelocity = Quantity<0, -1, 1, 0>;
using Watts = Quantity<0, 0, 0, 1>;
using Joules = Quantity<0, 1, 0, 1>;
using RadiantIntensity = Quantity<0, 0, -2, 1>;
using Irradiance = Quantity<-2, 0, 0, 1>;
using Radiance = Quantity<-2, 0, -2, 1>;
using Luminance = Radiance;
using BrdfValue = Quantity<0, 0, -2, 0>;

// Dimensional math functions
template <int L, int T, int A, int P, typename S>
requires((L % 2 == 0) && (T % 2 == 0) && (A % 2 == 0) && (P % 2 == 0))
inline Quantity<L / 2, T / 2, A / 2, P / 2, S> Sqrt(Quantity<L, T, A, P, S> q) {
    return Quantity<L / 2, T / 2, A / 2, P / 2, S>(std::sqrt(q.Value));
}

template <int L, int T, int A, int P, typename S>
constexpr Quantity<2 * L, 2 * T, 2 * A, 2 * P, S> Square(Quantity<L, T, A, P, S> q) {
    return q * q;
}

template <int L, int T, int A, int P, typename S>
inline Quantity<L, T, A, P, S> Abs(Quantity<L, T, A, P, S> q) {
    return Quantity<L, T, A, P, S>(std::fabs(q.Value));
}

template <int L, int T, int A, int P, typename S>
constexpr Quantity<L, T, A, P, S> Min(Quantity<L, T, A, P, S> a, Quantity<L, T, A, P, S> b) {
    return Quantity<L, T, A, P, S>(a.Value < b.Value ? a.Value : b.Value);
}

template <int L, int T, int A, int P, typename S>
constexpr Quantity<L, T, A, P, S> Max(Quantity<L, T, A, P, S> a, Quantity<L, T, A, P, S> b) {
    return Quantity<L, T, A, P, S>(a.Value > b.Value ? a.Value : b.Value);
}

template <int L, int T, int A, int P, typename S>
constexpr Quantity<L, T, A, P, S> Clamp(Quantity<L, T, A, P, S> x,
                                         Quantity<L, T, A, P, S> lo,
                                         Quantity<L, T, A, P, S> hi) {
    return Max(lo, Min(x, hi));
}

template <int L, int T, int A, int P, typename S>
constexpr Quantity<L, T, A, P, S> Mix(Quantity<L, T, A, P, S> a,
                                       Quantity<L, T, A, P, S> b,
                                       Dimensionless t) {
    return Quantity<L, T, A, P, S>(a.Value + (b.Value - a.Value) * t.Value);
}

template <typename S>
inline Quantity<0, 0, 0, 0, S> Cos(Quantity<0, 0, 1, 0, S> angle) {
    return Quantity<0, 0, 0, 0, S>(std::cos(angle.Value));
}

template <typename S>
inline Quantity<0, 0, 0, 0, S> Sin(Quantity<0, 0, 1, 0, S> angle) {
    return Quantity<0, 0, 0, 0, S>(std::sin(angle.Value));
}

template <typename S>
inline Quantity<0, 0, 0, 0, S> Tan(Quantity<0, 0, 1, 0, S> angle) {
    return Quantity<0, 0, 0, 0, S>(std::tan(angle.Value));
}

template <typename S>
inline Quantity<0, 0, 1, 0, S> Acos(Quantity<0, 0, 0, 0, S> x) {
    return Quantity<0, 0, 1, 0, S>(std::acos(std::clamp(x.Value, S(-1), S(1))));
}

template <typename S>
inline Quantity<0, 0, 1, 0, S> Asin(Quantity<0, 0, 0, 0, S> x) {
    return Quantity<0, 0, 1, 0, S>(std::asin(std::clamp(x.Value, S(-1), S(1))));
}

template <int L, int T, int A, int P, typename S>
inline Quantity<0, 0, 1, 0, S> Atan2(Quantity<L, T, A, P, S> y, Quantity<L, T, A, P, S> x) {
    return Quantity<0, 0, 1, 0, S>(std::atan2(y.Value, x.Value));
}

template <typename S>
inline Quantity<0, 0, 0, 0, S> Exp(Quantity<0, 0, 0, 0, S> x) {
    return Quantity<0, 0, 0, 0, S>(std::exp(x.Value));
}

template <typename S>
inline Quantity<0, 0, 0, 0, S> Log(Quantity<0, 0, 0, 0, S> x) {
    return Quantity<0, 0, 0, 0, S>(std::log(x.Value));
}

template <typename S>
inline Quantity<0, 0, 0, 0, S> Pow(Quantity<0, 0, 0, 0, S> base, Quantity<0, 0, 0, 0, S> exponent) {
    return Quantity<0, 0, 0, 0, S>(std::pow(base.Value, exponent.Value));
}

namespace Literals {

constexpr Meters operator""_m(long double v) { return Meters(static_cast<float>(v)); }
constexpr Meters operator""_m(unsigned long long v) { return Meters(static_cast<float>(v)); }
constexpr Seconds operator""_s(long double v) { return Seconds(static_cast<float>(v)); }
constexpr Seconds operator""_s(unsigned long long v) { return Seconds(static_cast<float>(v)); }
constexpr Radians operator""_rad(long double v) { return Radians(static_cast<float>(v)); }
constexpr Radians operator""_rad(unsigned long long v) { return Radians(static_cast<float>(v)); }
constexpr Radians operator""_deg(long double v) { return Radians(static_cast<float>(v) * (kPi / 180.0f)); }
constexpr Radians operator""_deg(unsigned long long v) { return Radians(static_cast<float>(v) * (kPi / 180.0f)); }
constexpr Steradians operator""_sr(long double v) { return Steradians(static_cast<float>(v)); }
constexpr Steradians operator""_sr(unsigned long long v) { return Steradians(static_cast<float>(v)); }
constexpr Watts operator""_W(long double v) { return Watts(static_cast<float>(v)); }
constexpr Watts operator""_W(unsigned long long v) { return Watts(static_cast<float>(v)); }
constexpr Luminance operator""_nit(long double v) { return Luminance(static_cast<float>(v)); }
constexpr Luminance operator""_nit(unsigned long long v) { return Luminance(static_cast<float>(v)); }
constexpr Dimensionless operator""_scalar(long double v) { return Dimensionless(static_cast<float>(v)); }
constexpr Dimensionless operator""_scalar(unsigned long long v) { return Dimensionless(static_cast<float>(v)); }

} // namespace Literals

// ----------------------------------------------------------------------------
// GLSL-style vectors with swizzles and engine Mathematics::Vector* interop
// ----------------------------------------------------------------------------

struct Float2 {
    float x = 0.0f;
    float y = 0.0f;

    constexpr Float2() = default;
    constexpr explicit Float2(float s) : x(s), y(s) {}
    constexpr Float2(float x_, float y_) : x(x_), y(y_) {}
    explicit Float2(const Mathematics::Vector2& v) : x(v.x), y(v.y) {}

    Mathematics::Vector2 ToVector2() const { return Mathematics::Vector2(x, y); }

    constexpr float& operator[](std::size_t i) { return i == 0 ? x : y; }
    constexpr const float& operator[](std::size_t i) const { return i == 0 ? x : y; }

    constexpr Float2 xx() const { return Float2(x, x); }
    constexpr Float2 xy() const { return Float2(x, y); }
    constexpr Float2 yx() const { return Float2(y, x); }
    constexpr Float2 yy() const { return Float2(y, y); }
    constexpr Float2 rg() const { return Float2(x, y); }
    constexpr Float2 gr() const { return Float2(y, x); }

    constexpr Float2 operator+() const { return *this; }
    constexpr Float2 operator-() const { return Float2(-x, -y); }
    constexpr Float2& operator+=(const Float2& b) { x += b.x; y += b.y; return *this; }
    constexpr Float2& operator-=(const Float2& b) { x -= b.x; y -= b.y; return *this; }
    constexpr Float2& operator*=(const Float2& b) { x *= b.x; y *= b.y; return *this; }
    constexpr Float2& operator/=(const Float2& b) { x /= b.x; y /= b.y; return *this; }
    constexpr Float2& operator*=(float s) { x *= s; y *= s; return *this; }
    constexpr Float2& operator/=(float s) { x /= s; y /= s; return *this; }

    friend constexpr Float2 operator+(Float2 a, Float2 b) { return Float2(a.x + b.x, a.y + b.y); }
    friend constexpr Float2 operator-(Float2 a, Float2 b) { return Float2(a.x - b.x, a.y - b.y); }
    friend constexpr Float2 operator*(Float2 a, Float2 b) { return Float2(a.x * b.x, a.y * b.y); }
    friend constexpr Float2 operator/(Float2 a, Float2 b) { return Float2(a.x / b.x, a.y / b.y); }
    friend constexpr Float2 operator*(Float2 a, float s) { return Float2(a.x * s, a.y * s); }
    friend constexpr Float2 operator*(float s, Float2 a) { return Float2(s * a.x, s * a.y); }
    friend constexpr Float2 operator/(Float2 a, float s) { return Float2(a.x / s, a.y / s); }
    friend constexpr Float2 operator/(float s, Float2 a) { return Float2(s / a.x, s / a.y); }
    friend constexpr bool operator==(Float2 a, Float2 b) { return a.x == b.x && a.y == b.y; }
};

struct Float3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;

    constexpr Float3() = default;
    constexpr explicit Float3(float s) : x(s), y(s), z(s) {}
    constexpr Float3(float x_, float y_, float z_) : x(x_), y(y_), z(z_) {}
    constexpr Float3(Float2 xy_, float z_) : x(xy_.x), y(xy_.y), z(z_) {}
    constexpr Float3(float x_, Float2 yz_) : x(x_), y(yz_.x), z(yz_.y) {}
    explicit Float3(const Mathematics::Vector3& v) : x(v.x), y(v.y), z(v.z) {}

    Mathematics::Vector3 ToVector3() const { return Mathematics::Vector3(x, y, z); }

    constexpr float& operator[](std::size_t i) { return i == 0 ? x : (i == 1 ? y : z); }
    constexpr const float& operator[](std::size_t i) const { return i == 0 ? x : (i == 1 ? y : z); }

    constexpr Float2 xy() const { return Float2(x, y); }
    constexpr Float2 xz() const { return Float2(x, z); }
    constexpr Float2 yx() const { return Float2(y, x); }
    constexpr Float2 yz() const { return Float2(y, z); }
    constexpr Float2 zx() const { return Float2(z, x); }
    constexpr Float2 zy() const { return Float2(z, y); }
    constexpr Float2 rg() const { return Float2(x, y); }
    constexpr Float2 gb() const { return Float2(y, z); }
    constexpr Float2 rb() const { return Float2(x, z); }

    constexpr Float3 xxx() const { return Float3(x, x, x); }
    constexpr Float3 yyy() const { return Float3(y, y, y); }
    constexpr Float3 zzz() const { return Float3(z, z, z); }
    constexpr Float3 xyz() const { return Float3(x, y, z); }
    constexpr Float3 xzy() const { return Float3(x, z, y); }
    constexpr Float3 yxz() const { return Float3(y, x, z); }
    constexpr Float3 yzx() const { return Float3(y, z, x); }
    constexpr Float3 zxy() const { return Float3(z, x, y); }
    constexpr Float3 zyx() const { return Float3(z, y, x); }
    constexpr Float3 rgb() const { return Float3(x, y, z); }
    constexpr Float3 bgr() const { return Float3(z, y, x); }
    constexpr Float3 rrr() const { return Float3(x, x, x); }
    constexpr Float3 ggg() const { return Float3(y, y, y); }
    constexpr Float3 bbb() const { return Float3(z, z, z); }

    constexpr Float3 operator+() const { return *this; }
    constexpr Float3 operator-() const { return Float3(-x, -y, -z); }
    constexpr Float3& operator+=(const Float3& b) { x += b.x; y += b.y; z += b.z; return *this; }
    constexpr Float3& operator-=(const Float3& b) { x -= b.x; y -= b.y; z -= b.z; return *this; }
    constexpr Float3& operator*=(const Float3& b) { x *= b.x; y *= b.y; z *= b.z; return *this; }
    constexpr Float3& operator/=(const Float3& b) { x /= b.x; y /= b.y; z /= b.z; return *this; }
    constexpr Float3& operator*=(float s) { x *= s; y *= s; z *= s; return *this; }
    constexpr Float3& operator/=(float s) { x /= s; y /= s; z /= s; return *this; }

    friend constexpr Float3 operator+(Float3 a, Float3 b) { return Float3(a.x + b.x, a.y + b.y, a.z + b.z); }
    friend constexpr Float3 operator-(Float3 a, Float3 b) { return Float3(a.x - b.x, a.y - b.y, a.z - b.z); }
    friend constexpr Float3 operator*(Float3 a, Float3 b) { return Float3(a.x * b.x, a.y * b.y, a.z * b.z); }
    friend constexpr Float3 operator/(Float3 a, Float3 b) { return Float3(a.x / b.x, a.y / b.y, a.z / b.z); }
    friend constexpr Float3 operator*(Float3 a, float s) { return Float3(a.x * s, a.y * s, a.z * s); }
    friend constexpr Float3 operator*(float s, Float3 a) { return Float3(s * a.x, s * a.y, s * a.z); }
    friend constexpr Float3 operator/(Float3 a, float s) { return Float3(a.x / s, a.y / s, a.z / s); }
    friend constexpr Float3 operator/(float s, Float3 a) { return Float3(s / a.x, s / a.y, s / a.z); }
    friend constexpr bool operator==(Float3 a, Float3 b) { return a.x == b.x && a.y == b.y && a.z == b.z; }
};

struct Float4 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float w = 0.0f;

    constexpr Float4() = default;
    constexpr explicit Float4(float s) : x(s), y(s), z(s), w(s) {}
    constexpr Float4(float x_, float y_, float z_, float w_) : x(x_), y(y_), z(z_), w(w_) {}
    constexpr Float4(Float3 xyz_, float w_) : x(xyz_.x), y(xyz_.y), z(xyz_.z), w(w_) {}
    constexpr Float4(Float2 xy_, Float2 zw_) : x(xy_.x), y(xy_.y), z(zw_.x), w(zw_.y) {}
    explicit Float4(const Mathematics::Vector4& v) : x(v.x), y(v.y), z(v.z), w(v.w) {}

    Mathematics::Vector4 ToVector4() const { return Mathematics::Vector4(x, y, z, w); }

    constexpr float& operator[](std::size_t i) {
        return i == 0 ? x : (i == 1 ? y : (i == 2 ? z : w));
    }
    constexpr const float& operator[](std::size_t i) const {
        return i == 0 ? x : (i == 1 ? y : (i == 2 ? z : w));
    }

    constexpr Float2 xy() const { return Float2(x, y); }
    constexpr Float2 zw() const { return Float2(z, w); }
    constexpr Float2 xz() const { return Float2(x, z); }
    constexpr Float2 yw() const { return Float2(y, w); }
    constexpr Float3 xyz() const { return Float3(x, y, z); }
    constexpr Float3 rgb() const { return Float3(x, y, z); }
    constexpr Float4 xyzw() const { return *this; }
    constexpr Float4 rgba() const { return *this; }
    constexpr Float4 bgra() const { return Float4(z, y, x, w); }
    constexpr Float4 wzyx() const { return Float4(w, z, y, x); }

    constexpr Float4 operator+() const { return *this; }
    constexpr Float4 operator-() const { return Float4(-x, -y, -z, -w); }
    constexpr Float4& operator+=(const Float4& b) { x += b.x; y += b.y; z += b.z; w += b.w; return *this; }
    constexpr Float4& operator-=(const Float4& b) { x -= b.x; y -= b.y; z -= b.z; w -= b.w; return *this; }
    constexpr Float4& operator*=(const Float4& b) { x *= b.x; y *= b.y; z *= b.z; w *= b.w; return *this; }
    constexpr Float4& operator/=(const Float4& b) { x /= b.x; y /= b.y; z /= b.z; w /= b.w; return *this; }
    constexpr Float4& operator*=(float s) { x *= s; y *= s; z *= s; w *= s; return *this; }
    constexpr Float4& operator/=(float s) { x /= s; y /= s; z /= s; w /= s; return *this; }

    friend constexpr Float4 operator+(Float4 a, Float4 b) { return Float4(a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w); }
    friend constexpr Float4 operator-(Float4 a, Float4 b) { return Float4(a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w); }
    friend constexpr Float4 operator*(Float4 a, Float4 b) { return Float4(a.x * b.x, a.y * b.y, a.z * b.z, a.w * b.w); }
    friend constexpr Float4 operator/(Float4 a, Float4 b) { return Float4(a.x / b.x, a.y / b.y, a.z / b.z, a.w / b.w); }
    friend constexpr Float4 operator*(Float4 a, float s) { return Float4(a.x * s, a.y * s, a.z * s, a.w * s); }
    friend constexpr Float4 operator*(float s, Float4 a) { return Float4(s * a.x, s * a.y, s * a.z, s * a.w); }
    friend constexpr Float4 operator/(Float4 a, float s) { return Float4(a.x / s, a.y / s, a.z / s, a.w / s); }
    friend constexpr Float4 operator/(float s, Float4 a) { return Float4(s / a.x, s / a.y, s / a.z, s / a.w); }
    friend constexpr bool operator==(Float4 a, Float4 b) {
        return a.x == b.x && a.y == b.y && a.z == b.z && a.w == b.w;
    }
};

// ----------------------------------------------------------------------------
// GLSL-style scalar and vector math functions
// ----------------------------------------------------------------------------

constexpr float min(float a, float b) { return a < b ? a : b; }
constexpr float max(float a, float b) { return a > b ? a : b; }
constexpr float clamp(float x, float lo, float hi) { return max(lo, min(x, hi)); }
constexpr float saturate(float x) { return clamp(x, 0.0f, 1.0f); }
constexpr float mix(float a, float b, float t) { return a + (b - a) * t; }
constexpr float step(float edge, float x) { return x < edge ? 0.0f : 1.0f; }
constexpr float sign(float x) { return x > 0.0f ? 1.0f : (x < 0.0f ? -1.0f : 0.0f); }
inline float abs(float x) { return std::fabs(x); }
inline float sqrt(float x) { return std::sqrt(x); }
inline float pow(float x, float y) { return std::pow(x, y); }
inline float fract(float x) { return x - std::floor(x); }

constexpr float smoothstep(float edge0, float edge1, float x) {
    const float t = saturate((x - edge0) / (edge1 - edge0));
    return t * t * (3.0f - 2.0f * t);
}

constexpr Float2 min(Float2 a, Float2 b) { return Float2(min(a.x, b.x), min(a.y, b.y)); }
constexpr Float2 max(Float2 a, Float2 b) { return Float2(max(a.x, b.x), max(a.y, b.y)); }
constexpr Float2 clamp(Float2 v, float lo, float hi) { return Float2(clamp(v.x, lo, hi), clamp(v.y, lo, hi)); }
constexpr Float2 clamp(Float2 v, Float2 lo, Float2 hi) { return Float2(clamp(v.x, lo.x, hi.x), clamp(v.y, lo.y, hi.y)); }
constexpr Float2 saturate(Float2 v) { return Float2(saturate(v.x), saturate(v.y)); }
constexpr Float2 mix(Float2 a, Float2 b, float t) { return Float2(mix(a.x, b.x, t), mix(a.y, b.y, t)); }
constexpr Float2 mix(Float2 a, Float2 b, Float2 t) { return Float2(mix(a.x, b.x, t.x), mix(a.y, b.y, t.y)); }
constexpr Float2 smoothstep(float e0, float e1, Float2 v) {
    return Float2(smoothstep(e0, e1, v.x), smoothstep(e0, e1, v.y));
}
inline Float2 abs(Float2 v) { return Float2(abs(v.x), abs(v.y)); }
inline Float2 sqrt(Float2 v) { return Float2(sqrt(v.x), sqrt(v.y)); }
inline Float2 pow(Float2 v, float e) { return Float2(pow(v.x, e), pow(v.y, e)); }
inline Float2 fract(Float2 v) { return Float2(fract(v.x), fract(v.y)); }

constexpr Float3 min(Float3 a, Float3 b) { return Float3(min(a.x, b.x), min(a.y, b.y), min(a.z, b.z)); }
constexpr Float3 max(Float3 a, Float3 b) { return Float3(max(a.x, b.x), max(a.y, b.y), max(a.z, b.z)); }
constexpr Float3 clamp(Float3 v, float lo, float hi) {
    return Float3(clamp(v.x, lo, hi), clamp(v.y, lo, hi), clamp(v.z, lo, hi));
}
constexpr Float3 clamp(Float3 v, Float3 lo, Float3 hi) {
    return Float3(clamp(v.x, lo.x, hi.x), clamp(v.y, lo.y, hi.y), clamp(v.z, lo.z, hi.z));
}
constexpr Float3 saturate(Float3 v) { return Float3(saturate(v.x), saturate(v.y), saturate(v.z)); }
constexpr Float3 mix(Float3 a, Float3 b, float t) {
    return Float3(mix(a.x, b.x, t), mix(a.y, b.y, t), mix(a.z, b.z, t));
}
constexpr Float3 mix(Float3 a, Float3 b, Float3 t) {
    return Float3(mix(a.x, b.x, t.x), mix(a.y, b.y, t.y), mix(a.z, b.z, t.z));
}
constexpr Float3 smoothstep(float e0, float e1, Float3 v) {
    return Float3(smoothstep(e0, e1, v.x), smoothstep(e0, e1, v.y), smoothstep(e0, e1, v.z));
}
inline Float3 abs(Float3 v) { return Float3(abs(v.x), abs(v.y), abs(v.z)); }
inline Float3 sqrt(Float3 v) { return Float3(sqrt(v.x), sqrt(v.y), sqrt(v.z)); }
inline Float3 pow(Float3 v, float e) { return Float3(pow(v.x, e), pow(v.y, e), pow(v.z, e)); }
inline Float3 fract(Float3 v) { return Float3(fract(v.x), fract(v.y), fract(v.z)); }

constexpr Float4 min(Float4 a, Float4 b) {
    return Float4(min(a.x, b.x), min(a.y, b.y), min(a.z, b.z), min(a.w, b.w));
}
constexpr Float4 max(Float4 a, Float4 b) {
    return Float4(max(a.x, b.x), max(a.y, b.y), max(a.z, b.z), max(a.w, b.w));
}
constexpr Float4 clamp(Float4 v, float lo, float hi) {
    return Float4(clamp(v.x, lo, hi), clamp(v.y, lo, hi), clamp(v.z, lo, hi), clamp(v.w, lo, hi));
}
constexpr Float4 saturate(Float4 v) { return Float4(saturate(v.x), saturate(v.y), saturate(v.z), saturate(v.w)); }
constexpr Float4 mix(Float4 a, Float4 b, float t) {
    return Float4(mix(a.x, b.x, t), mix(a.y, b.y, t), mix(a.z, b.z, t), mix(a.w, b.w, t));
}

constexpr float dot(Float2 a, Float2 b) { return a.x * b.x + a.y * b.y; }
constexpr float dot(Float3 a, Float3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
constexpr float dot(Float4 a, Float4 b) { return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w; }

constexpr Float3 cross(Float3 a, Float3 b) {
    return Float3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
}

constexpr float lengthSquared(Float2 v) { return dot(v, v); }
constexpr float lengthSquared(Float3 v) { return dot(v, v); }
constexpr float lengthSquared(Float4 v) { return dot(v, v); }

inline float length(Float2 v) { return std::sqrt(lengthSquared(v)); }
inline float length(Float3 v) { return std::sqrt(lengthSquared(v)); }
inline float length(Float4 v) { return std::sqrt(lengthSquared(v)); }

inline float distance(Float2 a, Float2 b) { return length(a - b); }
inline float distance(Float3 a, Float3 b) { return length(a - b); }

inline Float2 normalize(Float2 v) { return v / length(v); }
inline Float3 normalize(Float3 v) { return v / length(v); }
inline Float4 normalize(Float4 v) { return v / length(v); }

constexpr Float3 faceforward(Float3 n, Float3 i, Float3 nRef) { return dot(nRef, i) < 0.0f ? n : -n; }

/// GLSL reflect(I, N): expects unit-length N.
constexpr Float3 reflect(Float3 i, Float3 n) { return i - 2.0f * dot(n, i) * n; }

/// GLSL refract(I, N, eta): expects unit-length I and N.
/// Returns zero vector on total internal reflection (k < 0).
inline Float3 refract(Float3 i, Float3 n, float eta) {
    const float nDotI = dot(n, i);
    const float k = 1.0f - eta * eta * (1.0f - nDotI * nDotI);
    if (k < 0.0f) {
        return Float3(0.0f);
    }
    return eta * i - (eta * nDotI + std::sqrt(k)) * n;
}

// ----------------------------------------------------------------------------
// Physically based microfacet BRDF helpers
// ----------------------------------------------------------------------------

/// Schlick Fresnel approximation for scalar base reflectance F0.
inline float fresnelSchlick(float cosTheta, float f0) {
    const float m = 1.0f - saturate(cosTheta);
    const float m2 = m * m;
    const float m5 = m2 * m2 * m;
    return f0 + (1.0f - f0) * m5;
}

/// Schlick Fresnel approximation for RGB base reflectance F0.
inline Float3 fresnelSchlick(float cosTheta, Float3 f0) {
    const float m = 1.0f - saturate(cosTheta);
    const float m2 = m * m;
    const float m5 = m2 * m2 * m;
    return f0 + (Float3(1.0f) - f0) * m5;
}

/// Roughness-attenuated Schlick Fresnel (used in image-based ambient lookup).
inline Float3 fresnelSchlickRoughness(float cosTheta, Float3 f0, float roughness) {
    const float m = 1.0f - saturate(cosTheta);
    const float m2 = m * m;
    const float m5 = m2 * m2 * m;
    const Float3 maxReflect = max(Float3(1.0f - roughness), f0);
    return f0 + (maxReflect - f0) * m5;
}

/// Isotropic GGX / Trowbridge-Reitz normal distribution function D(N.H, roughness).
/// Formulated as (nDotH^2 * alpha^2 + sin^2) in the denominator to avoid cancellation near N.H = 1.
inline float ggxNdf(float nDotH, float roughness) {
    if (nDotH <= 0.0f) {
        return 0.0f;
    }
    const float clampedH = saturate(nDotH);
    const float alpha = max(roughness * roughness, kMinGgxAlpha);
    const float alpha2 = alpha * alpha;
    const float nDotH2 = clampedH * clampedH;
    const float sin2 = max(0.0f, 1.0f - nDotH2);
    const float denom = nDotH2 * alpha2 + sin2;
    return alpha2 / (kPi * denom * denom);
}

/// Dimensionally typed GGX NDF returning inverse steradians (BrdfValue).
inline BrdfValue ggxNdfTyped(Dimensionless nDotH, Dimensionless roughness) {
    return BrdfValue::FromRaw(ggxNdf(nDotH.Raw(), roughness.Raw()));
}

/// Exact Smith GGX masking-shadowing function G1(N.X, roughness).
inline float smithG1(float nDotX, float roughness) {
    if (nDotX <= 0.0f) {
        return 0.0f;
    }
    const float clampedX = saturate(nDotX);
    const float alpha = max(roughness * roughness, kMinGgxAlpha);
    const float alpha2 = alpha * alpha;
    const float nDotX2 = clampedX * clampedX;
    return (2.0f * clampedX) / (clampedX + std::sqrt(alpha2 + (1.0f - alpha2) * nDotX2));
}

/// Separable Smith GGX G2 = G1(N.V) * G1(N.L).
inline float smithG2Separable(float nDotV, float nDotL, float roughness) {
    return smithG1(nDotV, roughness) * smithG1(nDotL, roughness);
}

/// Exact height-correlated Smith GGX G2(N.V, N.L, roughness).
inline float smithG2HeightCorrelated(float nDotV, float nDotL, float roughness) {
    if (nDotV <= 0.0f || nDotL <= 0.0f) {
        return 0.0f;
    }
    const float v = saturate(nDotV);
    const float l = saturate(nDotL);
    const float alpha = max(roughness * roughness, kMinGgxAlpha);
    const float alpha2 = alpha * alpha;
    const float ggxV = l * std::sqrt(alpha2 + (1.0f - alpha2) * v * v);
    const float ggxL = v * std::sqrt(alpha2 + (1.0f - alpha2) * l * l);
    return (2.0f * v * l) / (ggxV + ggxL);
}

/// Single-scattering Cook-Torrance GGX specular BRDF using height-correlated Smith visibility.
inline Float3 cookTorranceSpecular(Float3 n, Float3 v, Float3 l, float roughness, Float3 f0) {
    const float nDotV = dot(n, v);
    const float nDotL = dot(n, l);
    if (nDotV <= 0.0f || nDotL <= 0.0f) {
        return Float3(0.0f);
    }

    const Float3 hSum = v + l;
    if (lengthSquared(hSum) <= 1e-12f) {
        return Float3(0.0f);
    }
    const Float3 h = normalize(hSum);
    const float nDotH = saturate(dot(n, h));
    const float vDotH = saturate(dot(v, h));

    const float alpha = max(roughness * roughness, kMinGgxAlpha);
    const float alpha2 = alpha * alpha;
    const float cv = saturate(nDotV);
    const float cl = saturate(nDotL);
    const float ggxV = cl * std::sqrt(alpha2 + (1.0f - alpha2) * cv * cv);
    const float ggxL = cv * std::sqrt(alpha2 + (1.0f - alpha2) * cl * cl);
    const float visibility = 0.5f / (ggxV + ggxL);

    const float d = ggxNdf(nDotH, roughness);
    const Float3 f = fresnelSchlick(vDotH, f0);
    return f * (d * visibility);
}

/// Energy-conserving Lambertian diffuse BRDF: albedo / pi.
constexpr Float3 lambertianDiffuse(Float3 albedo) { return albedo * kInvPi; }

/// Combined metallic-roughness PBR BRDF (energy-conserving coupled Fresnel diffuse + Cook-Torrance GGX specular).
/// Uses the reciprocal coupled diffuse factor (1 - F(N.V)) * (1 - F(N.L)) / (pi * (1 - F_avg))
/// where F_avg = F0 + (1 - F0) / 21 is the hemispherical cosine-weighted average of Schlick Fresnel,
/// preserving Helmholtz reciprocity and keeping directional albedo <= 1 for all view angles and roughnesses.
inline Float3 evaluatePbrBrdf(Float3 n, Float3 v, Float3 l, Float3 albedo, float roughness, float metallic) {
    const float nDotV = dot(n, v);
    const float nDotL = dot(n, l);
    if (nDotV <= 0.0f || nDotL <= 0.0f) {
        return Float3(0.0f);
    }

    const Float3 hSum = v + l;
    if (lengthSquared(hSum) <= 1e-12f) {
        return Float3(0.0f);
    }

    const float clampedMetallic = saturate(metallic);
    const Float3 f0 = mix(Float3(0.04f), albedo, clampedMetallic);
    const Float3 fAvg = f0 + (Float3(1.0f) - f0) * (1.0f / 21.0f);
    const Float3 tV = Float3(1.0f) - fresnelSchlick(nDotV, f0);
    const Float3 tL = Float3(1.0f) - fresnelSchlick(nDotL, f0);
    const Float3 coupledScale = (tV * tL) / max(Float3(1.0f) - fAvg, Float3(1e-4f));
    const Float3 kDiffuse = coupledScale * (1.0f - clampedMetallic);
    const Float3 diffuse = kDiffuse * lambertianDiffuse(albedo);
    const Float3 specular = cookTorranceSpecular(n, v, l, roughness, f0);
    return diffuse + specular;
}

/// Dimensional-checked rendering equation term:
///   L_out = f_r (1/sr) * L_in (W/(m^2*sr)) * cos(theta) * dOmega (sr) => Radiance (W/(m^2*sr)).
constexpr Radiance evaluateBrdfContribution(BrdfValue brdf,
                                            Radiance incomingRadiance,
                                            Dimensionless nDotL,
                                            Steradians solidAngle) {
    return brdf * incomingRadiance * Max(nDotL, Dimensionless(0.0f)) * solidAngle;
}

} // namespace GameEngine::Rendering::CpuShader
