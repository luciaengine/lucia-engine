#include "Rendering/Tests/CpuShaderMath.h"

#include <gtest/gtest.h>

#include <cmath>
#include <type_traits>

namespace {

namespace CS = GameEngine::Rendering::CpuShader;
using namespace GameEngine::Rendering::CpuShader::Literals;

using CS::Acceleration;
using CS::Area;
using CS::BrdfValue;
using CS::Dimensionless;
using CS::Float2;
using CS::Float3;
using CS::Float4;
using CS::Frequency;
using CS::InverseLength;
using CS::Irradiance;
using CS::Joules;
using CS::Luminance;
using CS::Meters;
using CS::Radiance;
using CS::RadiantIntensity;
using CS::Radians;
using CS::Seconds;
using CS::Speed;
using CS::Steradians;
using CS::Watts;

// ----------------------------------------------------------------------------
// Compile-time dimensional analysis proofs (positive and negative constraints)
// ----------------------------------------------------------------------------

template <typename A, typename B>
concept CanAdd = requires(A a, B b) { a + b; };

template <typename A, typename B>
concept CanSubtract = requires(A a, B b) { a - b; };

template <typename T>
concept CanCos = requires(T t) { CS::Cos(t); };

template <typename T>
concept CanSqrt = requires(T t) { CS::Sqrt(t); };

template <typename T>
concept CanExp = requires(T t) { CS::Exp(t); };

// Valid unit algebra
static_assert(std::is_same_v<decltype(Meters{} / Seconds{}), Speed>);
static_assert(std::is_same_v<decltype(Speed{} / Seconds{}), Acceleration>);
static_assert(std::is_same_v<decltype(Speed{} * Seconds{}), Meters>);
static_assert(std::is_same_v<decltype(Meters{} * Meters{}), Area>);
static_assert(std::is_same_v<decltype(1.0f / Seconds{}), Frequency>);
static_assert(std::is_same_v<decltype(Watts{} * Seconds{}), Joules>);
static_assert(std::is_same_v<decltype(Watts{} / Area{}), Irradiance>);
static_assert(std::is_same_v<decltype(Watts{} / Steradians{}), RadiantIntensity>);
static_assert(std::is_same_v<decltype(Irradiance{} / Steradians{}), Radiance>);
static_assert(std::is_same_v<decltype(RadiantIntensity{} / Area{}), Radiance>);
static_assert(std::is_same_v<decltype(BrdfValue{} * Radiance{} * Dimensionless{} * Steradians{}), Radiance>);
static_assert(std::is_same_v<decltype(InverseLength{} * Meters{}), Dimensionless>);
static_assert(std::is_same_v<decltype(CS::Sqrt(Area{})), Meters>);
static_assert(std::is_same_v<decltype(CS::Cos(Radians{})), Dimensionless>);
static_assert(std::is_same_v<decltype(CS::Acos(Dimensionless{})), Radians>);
static_assert(std::is_same_v<decltype(CS::Exp(Dimensionless{})), Dimensionless>);
static_assert(std::is_same_v<Luminance, Radiance>);

// Invalid unit combinations MUST be rejected at compile time
static_assert(!CanAdd<Meters, Seconds>);
static_assert(!CanAdd<Meters, Watts>);
static_assert(!CanAdd<Meters, Dimensionless>);
static_assert(!CanAdd<Radiance, Irradiance>);
static_assert(!CanAdd<BrdfValue, Dimensionless>);
static_assert(!CanSubtract<Speed, Acceleration>);
static_assert(!CanSubtract<Luminance, Steradians>);
static_assert(!CanCos<Meters>);
static_assert(!CanCos<Dimensionless>);
static_assert(!CanSqrt<Meters>);
static_assert(!CanSqrt<Seconds>);
static_assert(!CanExp<Meters>);
static_assert(!CanExp<Seconds>);

// Constexpr unit arithmetic check
constexpr Meters kDistance = 12.0_m;
constexpr Seconds kDuration = 3.0_s;
constexpr Speed kVelocity = kDistance / kDuration;
static_assert(kVelocity.Raw() == 4.0f);

// Hemispherical quadrature helper in double accumulation for accurate BRDF integral checks.
template <typename IntegrandFn>
double IntegrateUpperHemisphere(IntegrandFn&& fn, int thetaSteps = 128, int phiSteps = 64) {
    const double dTheta = (0.5 * 3.14159265358979323846) / static_cast<double>(thetaSteps);
    const double dPhi = (2.0 * 3.14159265358979323846) / static_cast<double>(phiSteps);
    double sum = 0.0;
    for (int it = 0; it < thetaSteps; ++it) {
        const double theta = (static_cast<double>(it) + 0.5) * dTheta;
        const double sinT = std::sin(theta);
        const double cosT = std::cos(theta);
        const double solidAngle = sinT * dTheta * dPhi;
        for (int ip = 0; ip < phiSteps; ++ip) {
            const double phi = (static_cast<double>(ip) + 0.5) * dPhi;
            const Float3 dir(static_cast<float>(sinT * std::cos(phi)),
                             static_cast<float>(sinT * std::sin(phi)),
                             static_cast<float>(cosT));
            sum += static_cast<double>(fn(dir, static_cast<float>(cosT))) * solidAngle;
        }
    }
    return sum;
}

Float3 MakeDirectionFromPolar(float theta, float phi) {
    const float sinT = std::sin(theta);
    return CS::normalize(Float3(sinT * std::cos(phi), sinT * std::sin(phi), std::cos(theta)));
}

} // namespace

TEST(CpuShaderUnitTests, DimensionalQuantityArithmeticAndRenderingEquation) {
    const Watts lampPower = 100.0_W;
    const Area surfaceArea = 4.0_m * 5.0_m;
    const Irradiance irradiance = lampPower / surfaceArea;
    EXPECT_FLOAT_EQ(irradiance.Raw(), 5.0f);

    const Radiance incoming = 10.0_nit;
    const BrdfValue lambert = CS::BrdfValue::FromRaw(CS::kInvPi);
    const Dimensionless nDotL = CS::Cos(60.0_deg);
    const Steradians dOmega = 0.5_sr;
    const Radiance outgoing = CS::evaluateBrdfContribution(lambert, incoming, nDotL, dOmega);
    EXPECT_NEAR(outgoing.Raw(), CS::kInvPi * 10.0f * 0.5f * 0.5f, 1e-5f);

    const Meters diagonal = CS::Sqrt(3.0_m * 3.0_m + 4.0_m * 4.0_m);
    EXPECT_FLOAT_EQ(diagonal.Raw(), 5.0f);

    const Dimensionless opticalDepth = InverseLength::FromRaw(0.25f) * 8.0_m;
    EXPECT_FLOAT_EQ(opticalDepth.Raw(), 2.0f);
    EXPECT_NEAR(CS::Exp(-opticalDepth).Raw(), std::exp(-2.0f), 1e-6f);
}

TEST(CpuShaderUnitTests, VectorSwizzlesHelpersAndEngineInterop) {
    const Float3 a(1.0f, 2.0f, 3.0f);
    const Float3 b(4.0f, 5.0f, 6.0f);

    EXPECT_EQ(a.xy(), Float2(1.0f, 2.0f));
    EXPECT_EQ(a.xz(), Float2(1.0f, 3.0f));
    EXPECT_EQ(a.yz(), Float2(2.0f, 3.0f));
    EXPECT_EQ(a.zyx(), Float3(3.0f, 2.0f, 1.0f));
    EXPECT_EQ(a.bgr(), Float3(3.0f, 2.0f, 1.0f));

    const Float4 color(a, 0.75f);
    EXPECT_EQ(color.rgb(), a);
    EXPECT_EQ(color.bgra(), Float4(3.0f, 2.0f, 1.0f, 0.75f));

    // Interop with GameEngine::Mathematics::Vector3
    const GameEngine::Mathematics::Vector3 engineVec = a.ToVector3();
    EXPECT_FLOAT_EQ(engineVec.x, 1.0f);
    EXPECT_FLOAT_EQ(engineVec.y, 2.0f);
    EXPECT_FLOAT_EQ(engineVec.z, 3.0f);
    EXPECT_EQ(Float3(engineVec), a);

    // GLSL scalar helpers
    EXPECT_FLOAT_EQ(CS::saturate(-0.5f), 0.0f);
    EXPECT_FLOAT_EQ(CS::saturate(0.35f), 0.35f);
    EXPECT_FLOAT_EQ(CS::saturate(2.5f), 1.0f);
    EXPECT_FLOAT_EQ(CS::mix(2.0f, 10.0f, 0.25f), 4.0f);
    EXPECT_FLOAT_EQ(CS::smoothstep(0.0f, 1.0f, 0.0f), 0.0f);
    EXPECT_FLOAT_EQ(CS::smoothstep(0.0f, 1.0f, 0.5f), 0.5f);
    EXPECT_FLOAT_EQ(CS::smoothstep(0.0f, 1.0f, 1.0f), 1.0f);
    EXPECT_FLOAT_EQ(CS::clamp(5.0f, 0.0f, 3.0f), 3.0f);
    EXPECT_FLOAT_EQ(CS::dot(a, b), 32.0f);
}

TEST(CpuShaderUnitTests, ReflectPreservesLengthAndMirrorsNormalComponent) {
    const Float3 n(0.0f, 0.0f, 1.0f);

    // Normal incidence bounces straight back.
    const Float3 back = CS::reflect(Float3(0.0f, 0.0f, -1.0f), n);
    EXPECT_NEAR(back.x, 0.0f, 1e-6f);
    EXPECT_NEAR(back.y, 0.0f, 1e-6f);
    EXPECT_NEAR(back.z, 1.0f, 1e-6f);

    // Grazing incidence remains tangent.
    const Float3 tangent = CS::reflect(Float3(1.0f, 0.0f, 0.0f), n);
    EXPECT_NEAR(tangent.x, 1.0f, 1e-6f);
    EXPECT_NEAR(tangent.y, 0.0f, 1e-6f);
    EXPECT_NEAR(tangent.z, 0.0f, 1e-6f);

    // General oblique ray preserves unit length and flips normal component.
    const Float3 incident = CS::normalize(Float3(0.6f, -0.3f, -0.7f));
    const Float3 reflected = CS::reflect(incident, n);
    EXPECT_NEAR(CS::length(reflected), 1.0f, 1e-5f);
    EXPECT_NEAR(CS::dot(reflected, n), -CS::dot(incident, n), 1e-5f);
}

TEST(CpuShaderUnitTests, RefractFollowsSnellsLawAndTotalInternalReflection) {
    const Float3 n(0.0f, 0.0f, 1.0f);

    // Identity index ratio leaves ray unchanged.
    const Float3 incident = CS::normalize(Float3(0.5f, 0.0f, -0.8660254f));
    const Float3 unchanged = CS::refract(incident, n, 1.0f);
    EXPECT_NEAR(unchanged.x, incident.x, 1e-5f);
    EXPECT_NEAR(unchanged.y, incident.y, 1e-5f);
    EXPECT_NEAR(unchanged.z, incident.z, 1e-5f);

    // Air (1.0) -> glass (1.5): verify Snell's law eta1*sin(t1) == eta2*sin(t2).
    constexpr float kEtaAir = 1.0f;
    constexpr float kEtaGlass = 1.5f;
    const float theta1 = 0.7f;
    const Float3 rayAir = CS::normalize(Float3(std::sin(theta1), 0.0f, -std::cos(theta1)));
    const Float3 rayGlass = CS::refract(rayAir, n, kEtaAir / kEtaGlass);
    EXPECT_NEAR(CS::length(rayGlass), 1.0f, 1e-5f);
    const float sinTheta2 = std::sqrt(rayGlass.x * rayGlass.x + rayGlass.y * rayGlass.y);
    EXPECT_NEAR(kEtaAir * std::sin(theta1), kEtaGlass * sinTheta2, 1e-5f);

    // Glass (1.5) -> air (1.0) past critical angle asin(1/1.5) ~= 41.81 deg -> total internal reflection.
    const float criticalAngle = std::asin(kEtaAir / kEtaGlass);
    const float subCritical = criticalAngle - 0.1f;
    const Float3 escaping = CS::refract(
        CS::normalize(Float3(std::sin(subCritical), 0.0f, -std::cos(subCritical))), n, kEtaGlass / kEtaAir);
    EXPECT_NEAR(CS::length(escaping), 1.0f, 1e-5f);

    const float superCritical = criticalAngle + 0.1f;
    const Float3 tir = CS::refract(
        CS::normalize(Float3(std::sin(superCritical), 0.0f, -std::cos(superCritical))), n, kEtaGlass / kEtaAir);
    EXPECT_EQ(tir, Float3(0.0f));
}

TEST(CpuShaderUnitTests, FresnelSchlickMatchesBoundaryAndMonotonicityInvariants) {
    constexpr float kDielectricF0 = 0.04f;
    EXPECT_NEAR(CS::fresnelSchlick(1.0f, kDielectricF0), kDielectricF0, 1e-6f);
    EXPECT_NEAR(CS::fresnelSchlick(0.0f, kDielectricF0), 1.0f, 1e-6f);

    float previous = CS::fresnelSchlick(0.0f, kDielectricF0);
    for (int i = 1; i <= 100; ++i) {
        const float cosTheta = static_cast<float>(i) / 100.0f;
        const float value = CS::fresnelSchlick(cosTheta, kDielectricF0);
        EXPECT_LE(value, previous + 1e-6f);
        EXPECT_GE(value, kDielectricF0 - 1e-6f);
        EXPECT_LE(value, 1.0f + 1e-6f);
        previous = value;
    }

    const Float3 goldF0(1.0f, 0.71f, 0.29f);
    const Float3 fNormal = CS::fresnelSchlick(1.0f, goldF0);
    const Float3 fGrazing = CS::fresnelSchlick(0.0f, goldF0);
    EXPECT_NEAR(fNormal.x, goldF0.x, 1e-6f);
    EXPECT_NEAR(fNormal.y, goldF0.y, 1e-6f);
    EXPECT_NEAR(fNormal.z, goldF0.z, 1e-6f);
    EXPECT_EQ(fGrazing, Float3(1.0f));
}

TEST(CpuShaderUnitTests, GgxNdfIntegratesToUnityAndSmithG1ConservesVisibleNormals) {
    const Float3 n(0.0f, 0.0f, 1.0f);

    // 1) Projected NDF normalization: integral_{Omega+} D(h) * (n.h) dw_h == 1.0
    for (const float roughness : {0.25f, 0.45f, 0.7f, 1.0f}) {
        const double integral = IntegrateUpperHemisphere(
            [roughness](Float3, float cosTheta) {
                return CS::ggxNdf(cosTheta, roughness) * cosTheta;
            },
            256,
            16);
        EXPECT_NEAR(integral, 1.0, 0.015) << "roughness=" << roughness;
    }

    // 2) Smith G1 visible-normal conservation: integral_{Omega+} G1(v) * D(m) * max(0, v.m) dw_m == v.n
    const float viewAngles[] = {0.1f, 0.6f, 1.1f};
    for (const float viewTheta : viewAngles) {
        const Float3 v = MakeDirectionFromPolar(viewTheta, 0.3f);
        const float nDotV = CS::dot(n, v);
        for (const float roughness : {0.35f, 0.65f, 1.0f}) {
            const double visibleProjectedArea = IntegrateUpperHemisphere(
                [&](Float3 m, float nDotM) {
                    const float vDotM = CS::max(0.0f, CS::dot(v, m));
                    return CS::smithG1(nDotV, roughness) * CS::ggxNdf(nDotM, roughness) * vDotM;
                },
                180,
                128);
            EXPECT_NEAR(visibleProjectedArea, static_cast<double>(nDotV), 0.025)
                << "viewTheta=" << viewTheta << " roughness=" << roughness;
        }
    }
}

TEST(CpuShaderUnitTests, BrdfSatisfiesHelmholtzReciprocity) {
    const Float3 n(0.0f, 0.0f, 1.0f);
    const Float3 albedo(0.72f, 0.38f, 0.21f);
    const Float3 f0(0.56f, 0.57f, 0.58f);

    const float thetas[] = {0.15f, 0.55f, 1.05f, 1.38f};
    const float phis[] = {0.0f, 0.8f, 2.1f};

    for (const float roughness : {0.15f, 0.45f, 0.85f}) {
        for (const float tv : thetas) {
            const Float3 v = MakeDirectionFromPolar(tv, 0.0f);
            for (const float tl : thetas) {
                for (const float pl : phis) {
                    const Float3 l = MakeDirectionFromPolar(tl, pl);

                    const Float3 specVL = CS::cookTorranceSpecular(n, v, l, roughness, f0);
                    const Float3 specLV = CS::cookTorranceSpecular(n, l, v, roughness, f0);
                    EXPECT_NEAR(specVL.x, specLV.x, 1e-5f);
                    EXPECT_NEAR(specVL.y, specLV.y, 1e-5f);
                    EXPECT_NEAR(specVL.z, specLV.z, 1e-5f);

                    const Float3 pbrVL = CS::evaluatePbrBrdf(n, v, l, albedo, roughness, 0.3f);
                    const Float3 pbrLV = CS::evaluatePbrBrdf(n, l, v, albedo, roughness, 0.3f);
                    EXPECT_NEAR(pbrVL.x, pbrLV.x, 1e-5f);
                    EXPECT_NEAR(pbrVL.y, pbrLV.y, 1e-5f);
                    EXPECT_NEAR(pbrVL.z, pbrLV.z, 1e-5f);
                }
            }
        }
    }
}

TEST(CpuShaderUnitTests, GgxAndCombinedPbrConserveEnergyUnderWhiteFurnace) {
    const Float3 n(0.0f, 0.0f, 1.0f);
    const Float3 white(1.0f);

    // Pure Lambertian white surface must integrate to exactly 1.0.
    const double lambertAlbedo = IntegrateUpperHemisphere(
        [&](Float3, float cosTheta) {
            return CS::lambertianDiffuse(white).x * cosTheta;
        },
        192,
        16);
    EXPECT_NEAR(lambertAlbedo, 1.0, 1e-3);

    // Single-scattering GGX specular with F0 = 1 must never exceed 1.0 (energy conservation).
    // (Single-scattering loses multi-bounce energy at higher roughness, so value stays in (0, 1].)
    for (const float viewTheta : {0.0f, 0.6f, 1.2f}) {
        const Float3 v = MakeDirectionFromPolar(viewTheta, 0.0f);
        for (const float roughness : {0.35f, 0.6f, 0.85f, 1.0f}) {
            const double directionalAlbedo = IntegrateUpperHemisphere(
                [&](Float3 l, float nDotL) {
                    return CS::cookTorranceSpecular(n, v, l, roughness, white).x * nDotL;
                },
                180,
                180);
            EXPECT_GT(directionalAlbedo, 0.25) << "viewTheta=" << viewTheta << " roughness=" << roughness;
            EXPECT_LE(directionalAlbedo, 1.015) << "viewTheta=" << viewTheta << " roughness=" << roughness;

            // Combined dielectric PBR (white diffuse + Fresnel GGX) must also never create energy.
            const double combinedAlbedo = IntegrateUpperHemisphere(
                [&](Float3 l, float nDotL) {
                    return CS::evaluatePbrBrdf(n, v, l, white, roughness, 0.0f).x * nDotL;
                },
                180,
                180);
            EXPECT_GT(combinedAlbedo, 0.45);
            EXPECT_LE(combinedAlbedo, 1.015);
        }
    }
}

TEST(CpuShaderUnitTests, BelowHorizonDirectionsProduceZeroContribution) {
    const Float3 n(0.0f, 0.0f, 1.0f);
    const Float3 v = CS::normalize(Float3(0.4f, 0.0f, 0.9f));
    const Float3 belowL = CS::normalize(Float3(-0.3f, 0.2f, -0.5f));
    const Float3 belowV = CS::normalize(Float3(0.2f, -0.1f, -0.7f));

    EXPECT_EQ(CS::cookTorranceSpecular(n, v, belowL, 0.4f, Float3(0.8f)), Float3(0.0f));
    EXPECT_EQ(CS::cookTorranceSpecular(n, belowV, v, 0.4f, Float3(0.8f)), Float3(0.0f));
    EXPECT_EQ(CS::evaluatePbrBrdf(n, v, belowL, Float3(0.7f), 0.4f, 0.2f), Float3(0.0f));
    EXPECT_EQ(CS::smithG1(-0.1f, 0.5f), 0.0f);
    EXPECT_EQ(CS::smithG2HeightCorrelated(0.5f, -0.1f, 0.5f), 0.0f);
    EXPECT_EQ(CS::ggxNdf(-0.2f, 0.5f), 0.0f);
}
