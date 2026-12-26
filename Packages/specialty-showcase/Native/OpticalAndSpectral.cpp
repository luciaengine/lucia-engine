#include "OpticalAndSpectral.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace GameEngine::SpecialtyShowcase
{
namespace
{

constexpr float kPi = std::numbers::pi_v<float>;
constexpr float kTwoPi = 2.0f * kPi;

float ClampFinite(float value, float low, float high, float fallback)
{
    if (!std::isfinite(value))
        return fallback;
    return std::clamp(value, low, high);
}

ColorLinear ClampColorNonNegative(const ColorLinear& color)
{
    return ColorLinear(
        std::isfinite(color.r) ? std::max(0.0f, color.r) : 0.0f,
        std::isfinite(color.g) ? std::max(0.0f, color.g) : 0.0f,
        std::isfinite(color.b) ? std::max(0.0f, color.b) : 0.0f,
        ClampFinite(color.a, 0.0f, 1.0f, 1.0f));
}

std::uint32_t Hash3D(int x, int y, int z, std::uint32_t seed)
{
    std::uint32_t h = seed;
    h ^= static_cast<std::uint32_t>(x) * 374761393u;
    h ^= static_cast<std::uint32_t>(y) * 668265263u;
    h ^= static_cast<std::uint32_t>(z) * 2147483647u;
    h = (h ^ (h >> 13u)) * 1274126177u;
    return h ^ (h >> 16u);
}

float HashToUnit01(std::uint32_t h)
{
    return static_cast<float>(h & 0x00FFFFFFu) / static_cast<float>(0x01000000u);
}

float ValueNoise3D(const Mathematics::Vector3& p, std::uint32_t seed)
{
    const int ix = static_cast<int>(std::floor(p.x));
    const int iy = static_cast<int>(std::floor(p.y));
    const int iz = static_cast<int>(std::floor(p.z));
    const float fx = p.x - static_cast<float>(ix);
    const float fy = p.y - static_cast<float>(iy);
    const float fz = p.z - static_cast<float>(iz);

    const float ux = fx * fx * (3.0f - 2.0f * fx);
    const float uy = fy * fy * (3.0f - 2.0f * fy);
    const float uz = fz * fz * (3.0f - 2.0f * fz);

    auto sample = [seed](int x, int y, int z) {
        return HashToUnit01(Hash3D(x, y, z, seed));
    };

    const float n000 = sample(ix, iy, iz);
    const float n100 = sample(ix + 1, iy, iz);
    const float n010 = sample(ix, iy + 1, iz);
    const float n110 = sample(ix + 1, iy + 1, iz);
    const float n001 = sample(ix, iy, iz + 1);
    const float n101 = sample(ix + 1, iy, iz + 1);
    const float n011 = sample(ix, iy + 1, iz + 1);
    const float n111 = sample(ix + 1, iy + 1, iz + 1);

    const float nx00 = n000 + (n100 - n000) * ux;
    const float nx10 = n010 + (n110 - n010) * ux;
    const float nx01 = n001 + (n101 - n001) * ux;
    const float nx11 = n011 + (n111 - n011) * ux;
    const float nxy0 = nx00 + (nx10 - nx00) * uy;
    const float nxy1 = nx01 + (nx11 - nx01) * uy;
    return nxy0 + (nxy1 - nxy0) * uz;
}

float FractalNoise3D(const Mathematics::Vector3& p, std::uint32_t seed, int octaves)
{
    float sum = 0.0f;
    float amp = 0.5f;
    float freq = 1.0f;
    float norm = 0.0f;
    const int count = std::clamp(octaves, 1, 8);
    for (int i = 0; i < count; ++i)
    {
        sum += amp * ValueNoise3D(p * freq, seed + static_cast<std::uint32_t>(i) * 97u);
        norm += amp;
        freq *= 2.03f;
        amp *= 0.5f;
    }
    return norm > 0.0f ? sum / norm : 0.0f;
}

float HenyeyGreenstein(float cosTheta, float g)
{
    const float gClamped = ClampFinite(g, -0.95f, 0.95f, 0.0f);
    const float g2 = gClamped * gClamped;
    const float denom = std::max(1e-4f, 1.0f + g2 - 2.0f * gClamped * cosTheta);
    return (1.0f - g2) / (4.0f * kPi * denom * std::sqrt(denom));
}

float CircleOverlapArea(float r1, float r2, float d)
{
    if (d >= r1 + r2)
        return 0.0f;
    if (d <= std::fabs(r1 - r2))
    {
        const float rMin = std::min(r1, r2);
        return kPi * rMin * rMin;
    }
    const float r1Sq = r1 * r1;
    const float r2Sq = r2 * r2;
    const float dSq = d * d;
    const float cos1 = std::clamp((dSq + r1Sq - r2Sq) / (2.0f * d * r1), -1.0f, 1.0f);
    const float cos2 = std::clamp((dSq + r2Sq - r1Sq) / (2.0f * d * r2), -1.0f, 1.0f);
    const float part1 = r1Sq * std::acos(cos1);
    const float part2 = r2Sq * std::acos(cos2);
    const float radical = std::max(0.0f, (-d + r1 + r2) * (d + r1 - r2) * (d - r1 + r2) * (d + r1 + r2));
    return part1 + part2 - 0.5f * std::sqrt(radical);
}

Mathematics::Vector3 RefractVector(const Mathematics::Vector3& incident,
                                   const Mathematics::Vector3& normal,
                                   float eta,
                                   bool& totalInternalReflection)
{
    const Mathematics::Vector3 i = incident.NormalizeOr(Mathematics::Vector3(0.0f, -1.0f, 0.0f));
    Mathematics::Vector3 n = normal.NormalizeOr(Mathematics::Vector3(0.0f, 1.0f, 0.0f));
    float cosI = -Mathematics::Vector3::Dot(n, i);
    float ratio = eta;
    if (cosI < 0.0f)
    {
        cosI = -cosI;
        n = n * -1.0f;
        ratio = 1.0f / std::max(eta, 1e-4f);
    }
    const float sinT2 = ratio * ratio * (1.0f - cosI * cosI);
    if (sinT2 > 1.0f)
    {
        totalInternalReflection = true;
        return (i + n * (2.0f * cosI)).NormalizeOrZero();
    }
    totalInternalReflection = false;
    const float cosT = std::sqrt(std::max(0.0f, 1.0f - sinT2));
    return (i * ratio + n * (ratio * cosI - cosT)).NormalizeOrZero();
}

float Bayer4x4(int x, int y)
{
    static constexpr float kMatrix[16] = {
        0.0f,  8.0f,  2.0f, 10.0f,
       12.0f,  4.0f, 14.0f,  6.0f,
        3.0f, 11.0f,  1.0f,  9.0f,
       15.0f,  7.0f, 13.0f,  5.0f
    };
    const int mx = ((x % 4) + 4) % 4;
    const int my = ((y % 4) + 4) % 4;
    return (kMatrix[my * 4 + mx] + 0.5f) / 16.0f - 0.5f;
}

} // namespace

ColorLinear EvaluateBlackbodyLinearRgb(float temperatureKelvin)
{
    const float temp = ClampFinite(temperatureKelvin, 1000.0f, 40000.0f, 5500.0f);
    constexpr float kH = 6.62607015e-34f;
    constexpr float kC = 2.99792458e8f;
    constexpr float kKb = 1.380649e-23f;

    Mathematics::Vector3 xyz(0.0f, 0.0f, 0.0f);
    constexpr int kSamples = 17;
    float maxPower = 1e-30f;
    float spectrum[kSamples]{};
    float wavelengths[kSamples]{};

    for (int i = 0; i < kSamples; ++i)
    {
        const float lambdaNm = 380.0f + 25.0f * static_cast<float>(i);
        wavelengths[i] = lambdaNm;
        const float lambdaM = lambdaNm * 1e-9f;
        const float exponent = std::min(80.0f, (kH * kC) / (lambdaM * kKb * temp));
        const float power = 1.0f / (std::pow(lambdaM, 5.0f) * std::max(1e-12f, std::exp(exponent) - 1.0f));
        spectrum[i] = power;
        maxPower = std::max(maxPower, power);
    }

    for (int i = 0; i < kSamples; ++i)
    {
        const Mathematics::Vector3 cmf = EvaluateCie1931Xyz(wavelengths[i]);
        const float normalized = spectrum[i] / maxPower;
        xyz = xyz + cmf * (normalized * (25.0f / 106.8f));
    }

    const ColorLinear linear = CieXyzToLinearSrgb(xyz);
    return ClampColorNonNegative(linear);
}

BlackHoleLensingResult EvaluateBlackHoleLensing(const BlackHoleLensingParams& params)
{
    BlackHoleLensingResult result;
    const float rs = ClampFinite(params.SchwarzschildRadius, 0.1f, 100.0f, 1.0f);
    const float b = ClampFinite(params.ImpactParameter, 0.1f * rs, 50.0f * rs, 3.2f * rs);
    const float rIn = std::max(1.5f * rs, ClampFinite(params.DiskInnerRadius, 1.5f * rs, 100.0f * rs, 3.0f * rs));
    const float rOut = std::max(rIn + 0.5f * rs, ClampFinite(params.DiskOuterRadius, rIn, 200.0f * rs, 12.0f * rs));
    const float beta = ClampFinite(params.ObserverBetaDotDir, -0.85f, 0.85f, 0.0f);
    const int steps = std::clamp(params.IntegrationSteps, 32, 2048);

    // RK4 integration of the Schwarzschild null geodesic equation:
    // d^2 u / dphi^2 + u = 1.5 * rs * u^2, where u = 1 / r.
    const float rStart = std::max(40.0f * rs, rOut * 3.0f);
    float phi = 0.0f;
    float u = 1.0f / rStart;
    float du = std::sqrt(std::max(0.0f, 1.0f / (b * b) - u * u * (1.0f - rs * u)));
    const float dPhi = 2.5f * kPi / static_cast<float>(steps);

    auto rhs = [rs](float stateU) {
        return 1.5f * rs * stateU * stateU - stateU;
    };

    float maxU = u;
    float prevPhi = 0.0f;
    for (int i = 0; i < steps; ++i)
    {
        const float k1u = du;
        const float k1v = rhs(u);
        const float k2u = du + 0.5f * dPhi * k1v;
        const float k2v = rhs(u + 0.5f * dPhi * k1u);
        const float k3u = du + 0.5f * dPhi * k2v;
        const float k3v = rhs(u + 0.5f * dPhi * k2u);
        const float k4u = du + dPhi * k3v;
        const float k4v = rhs(u + dPhi * k3u);

        const float nextU = u + (dPhi / 6.0f) * (k1u + 2.0f * k2u + 2.0f * k3u + k4u);
        const float nextDu = du + (dPhi / 6.0f) * (k1v + 2.0f * k2v + 2.0f * k3v + k4v);
        prevPhi = phi;
        phi += dPhi;
        u = nextU;
        du = nextDu;

        if (!std::isfinite(u) || u >= 1.0f / rs)
        {
            result.Captured = true;
            result.ClosestApproachRadius = rs;
            result.DeflectionRadians = kPi;
            break;
        }
        maxU = std::max(maxU, u);

        const float r = u > 1e-6f ? 1.0f / u : rStart;
        if (!result.HitDisk && prevPhi < 0.5f * kPi && phi >= 0.5f * kPi && r >= rIn && r <= rOut)
        {
            result.HitDisk = true;
            result.DiskHitRadius = r;
        }

        if (du < 0.0f && u <= 1.0f / rStart)
        {
            result.DeflectionRadians = std::max(0.0f, phi - kPi);
            break;
        }
    }

    if (!result.Captured)
    {
        result.ClosestApproachRadius = maxU > 1e-6f ? 1.0f / maxU : rStart;
        if (result.DeflectionRadians <= 0.0f)
            result.DeflectionRadians = std::max(0.0f, phi - kPi);
    }

    const float gamma = 1.0f / std::sqrt(std::max(1e-4f, 1.0f - beta * beta));
    result.DopplerFactor = 1.0f / (gamma * (1.0f - beta));

    if (result.HitDisk || (!result.Captured && result.ClosestApproachRadius <= rOut))
    {
        const float sampleR = result.HitDisk ? result.DiskHitRadius : std::clamp(result.ClosestApproachRadius, rIn, rOut);
        const float innerRatio = std::sqrt(std::clamp(rIn / sampleR, 0.0f, 1.0f));
        const float profile = std::pow(rIn / sampleR, 0.75f) * std::pow(std::max(0.02f, 1.0f - innerRatio), 0.25f);
        result.DiskTemperatureKelvin = params.InnerDiskTemperatureKelvin * profile * result.DopplerFactor;
        const float beaming = std::pow(std::clamp(result.DopplerFactor, 0.2f, 3.0f), 3.0f);
        const ColorLinear bb = EvaluateBlackbodyLinearRgb(result.DiskTemperatureKelvin);
        result.DiskColor = ColorLinear(bb.r * beaming, bb.g * beaming, bb.b * beaming, 1.0f);
    }

    return result;
}

NebulaSkyResult EvaluateNebulaSky(const NebulaSkyParams& params)
{
    NebulaSkyResult result;
    const Mathematics::Vector3 dir = params.RayDirection.NormalizeOr(Mathematics::Vector3(0.0f, 0.0f, 1.0f));
    const int steps = std::clamp(params.VolumeSteps, 4, 64);
    const float densityScale = ClampFinite(params.DensityScale, 0.0f, 10.0f, 1.4f);
    const float starDensity = ClampFinite(params.StarDensity, 0.0f, 1.0f, 0.85f);

    float transmittance = 1.0f;
    float accumDensity = 0.0f;
    ColorLinear accumRadiance(0.0f, 0.0f, 0.0f, 1.0f);

    const float stepSize = 2.6f / static_cast<float>(steps);
    for (int i = 0; i < steps; ++i)
    {
        const float t = 0.4f + (static_cast<float>(i) + 0.5f) * stepSize;
        const Mathematics::Vector3 p = dir * t;
        const float warp = FractalNoise3D(p + Mathematics::Vector3(1.7f, 9.2f, 4.3f), params.Seed + 17u, 3);
        const Mathematics::Vector3 warped = p + Mathematics::Vector3(warp, -warp, warp * 0.5f) * 0.65f;
        const float n = FractalNoise3D(warped * 1.45f, params.Seed, params.Octaves);
        const float density = std::max(0.0f, n - 0.36f) * densityScale;
        if (density <= 1e-5f)
            continue;

        const float warm = std::clamp(n * 1.5f - 0.25f, 0.0f, 1.0f);
        const ColorLinear emission(
            0.16f + 0.72f * warm,
            0.22f + 0.28f * (1.0f - warm),
            0.55f + 0.40f * (1.0f - warm),
            1.0f);

        const float alpha = 1.0f - std::exp(-density * stepSize * 1.4f);
        accumRadiance.r += transmittance * emission.r * alpha;
        accumRadiance.g += transmittance * emission.g * alpha;
        accumRadiance.b += transmittance * emission.b * alpha;
        accumDensity += density * stepSize;
        transmittance *= (1.0f - alpha);
    }

    // Hashed cell starfield on unit direction sphere.
    const Mathematics::Vector3 cellCoord = dir * 128.0f;
    const int cx = static_cast<int>(std::floor(cellCoord.x));
    const int cy = static_cast<int>(std::floor(cellCoord.y));
    const int cz = static_cast<int>(std::floor(cellCoord.z));
    const float starRoll = HashToUnit01(Hash3D(cx, cy, cz, params.Seed ^ 0xA5A5A5A5u));
    if (starRoll > 1.0f - 0.12f * starDensity)
    {
        const float mag = std::pow((starRoll - (1.0f - 0.12f * starDensity)) / std::max(1e-4f, 0.12f * starDensity), 2.0f);
        const float starTemp = 3800.0f + 7200.0f * HashToUnit01(Hash3D(cx + 3, cy - 5, cz + 7, params.Seed));
        const ColorLinear starCol = EvaluateBlackbodyLinearRgb(starTemp);
        const float intensity = (0.35f + 1.8f * mag) * transmittance;
        result.StarContribution = intensity;
        accumRadiance.r += starCol.r * intensity;
        accumRadiance.g += starCol.g * intensity;
        accumRadiance.b += starCol.b * intensity;
    }

    result.Radiance = ClampColorNonNegative(accumRadiance);
    result.IntegratedDensity = accumDensity;
    result.Transmittance = ClampFinite(transmittance, 0.0f, 1.0f, 1.0f);
    return result;
}

GemstoneShadingResult EvaluateGemstoneShading(const GemstoneShadingParams& params)
{
    GemstoneShadingResult result;
    const float a = ClampFinite(params.BaseIor, 1.05f, 3.5f, 1.62f);
    const float b = ClampFinite(params.DispersionB, 0.0f, 0.25f, 0.018f);
    const float filmD = ClampFinite(params.FilmThicknessNm, 0.0f, 2500.0f, 420.0f);
    const float nFilm = ClampFinite(params.FilmIor, 1.0f, 3.0f, 1.38f);

    constexpr float kLambdaUm[3] = {0.650f, 0.550f, 0.450f};
    result.IorRed = a + b / (kLambdaUm[0] * kLambdaUm[0]);
    result.IorGreen = a + b / (kLambdaUm[1] * kLambdaUm[1]);
    result.IorBlue = a + b / (kLambdaUm[2] * kLambdaUm[2]);

    bool tirR = false;
    bool tirG = false;
    bool tirB = false;
    result.RefractedRed = RefractVector(params.IncidentDirection, params.SurfaceNormal, 1.0f / result.IorRed, tirR);
    result.RefractedGreen = RefractVector(params.IncidentDirection, params.SurfaceNormal, 1.0f / result.IorGreen, tirG);
    result.RefractedBlue = RefractVector(params.IncidentDirection, params.SurfaceNormal, 1.0f / result.IorBlue, tirB);
    result.TotalInternalReflection = tirR || tirG || tirB;

    const float dotRB = std::clamp(Mathematics::Vector3::Dot(result.RefractedRed, result.RefractedBlue), -1.0f, 1.0f);
    result.DispersionSpreadDegrees = std::acos(dotRB) * (180.0f / kPi);

    // Airy thin-film reflectance for R, G, B wavelengths.
    const Mathematics::Vector3 i = params.IncidentDirection.NormalizeOr(Mathematics::Vector3(0.0f, -1.0f, 0.0f));
    const Mathematics::Vector3 n = params.SurfaceNormal.NormalizeOr(Mathematics::Vector3(0.0f, 1.0f, 0.0f));
    const float cosTheta0 = std::clamp(std::fabs(Mathematics::Vector3::Dot(i, n)), 0.0f, 1.0f);
    const float sinTheta1 = std::sqrt(std::max(0.0f, 1.0f - cosTheta0 * cosTheta0)) / nFilm;
    const float cosTheta1 = std::sqrt(std::max(0.0f, 1.0f - sinTheta1 * sinTheta1));

    const float nSub[3] = {result.IorRed, result.IorGreen, result.IorBlue};
    float refl[3]{};
    for (int c = 0; c < 3; ++c)
    {
        const float r01 = (1.0f - nFilm) / (1.0f + nFilm);
        const float r12 = (nFilm - nSub[c]) / (nFilm + nSub[c]);
        const float r01Sq = r01 * r01;
        const float r12Sq = r12 * r12;
        const float lambdaNm = kLambdaUm[c] * 1000.0f;
        const float delta = (4.0f * kPi * nFilm * filmD * cosTheta1) / lambdaNm;
        const float cosDelta = std::cos(delta);
        const float num = r01Sq + r12Sq + 2.0f * r01 * r12 * cosDelta;
        const float den = std::max(1e-5f, 1.0f + r01Sq * r12Sq + 2.0f * r01 * r12 * cosDelta);
        refl[c] = std::clamp(num / den, 0.0f, 1.0f);
    }

    result.ThinFilmReflectance = ColorLinear(refl[0], refl[1], refl[2], 1.0f);
    return result;
}

FeatherShadingResult EvaluateFeatherShading(const FeatherShadingParams& params)
{
    FeatherShadingResult result;
    const float u = ClampFinite(params.U, 0.0f, 1.0f, 0.5f);
    const float v = ClampFinite(params.V, 0.0f, 1.0f, 0.5f);
    const Mathematics::Vector3 l = params.LightDir.NormalizeOr(Mathematics::Vector3(0.0f, 1.0f, 0.0f));
    const Mathematics::Vector3 view = params.ViewDir.NormalizeOr(Mathematics::Vector3(0.0f, 0.0f, 1.0f));
    const Mathematics::Vector3 h = (l + view).NormalizeOr(Mathematics::Vector3(0.0f, 1.0f, 0.0f));

    const float distFromRachis = std::fabs(u - 0.5f) * 2.0f; // 0 at shaft, 1 at edge
    const float rachisHalfWidth = 0.08f * (1.0f - 0.65f * v);
    result.RachisMask = distFromRachis <= rachisHalfWidth ? 1.0f : 0.0f;

    // Tapered feather silhouette envelope and periodic barb/barbule gap alpha profile.
    const float envelopeWidth = std::sin(std::clamp(v, 0.0f, 1.0f) * kPi);
    const float barbCoord = (v + distFromRachis * 0.35f) * ClampFinite(params.BarbFrequency, 4.0f, 128.0f, 28.0f);
    const float barbWave = 0.5f + 0.5f * std::cos(barbCoord * kTwoPi);
    const float barbuleMask = std::clamp((barbWave - 0.15f) / 0.35f, 0.0f, 1.0f);
    const float vaneAlpha = distFromRachis <= envelopeWidth ? (0.35f + 0.65f * barbuleMask) : 0.0f;
    result.Alpha = result.RachisMask > 0.5f ? 1.0f : vaneAlpha;

    // Tangent direction runs along angled barbs away from the rachis.
    const float side = u >= 0.5f ? 1.0f : -1.0f;
    const Mathematics::Vector3 tangent = (result.RachisMask > 0.5f)
        ? Mathematics::Vector3(0.0f, 1.0f, 0.0f)
        : Mathematics::Vector3(side * 0.65f, 0.76f, 0.0f).NormalizeOr(Mathematics::Vector3(0.0f, 1.0f, 0.0f));

    const float tDotH = std::clamp(Mathematics::Vector3::Dot(tangent, h), -1.0f, 1.0f);
    const float sinTH = std::sqrt(std::max(0.0f, 1.0f - tDotH * tDotH));
    const float rough1 = ClampFinite(params.RoughnessPrimary, 0.05f, 1.0f, 0.22f);
    const float rough2 = ClampFinite(params.RoughnessSecondary, 0.08f, 1.0f, 0.42f);

    result.PrimaryGlint = std::pow(sinTH, 2.0f / (rough1 * rough1));
    const float shift = std::clamp(tDotH + 0.14f, -1.0f, 1.0f);
    const float sinShifted = std::sqrt(std::max(0.0f, 1.0f - shift * shift));
    result.SecondaryGlint = std::pow(sinShifted, 2.0f / (rough2 * rough2));

    const float nDotV = std::clamp(std::fabs(view.z), 0.0f, 1.0f);
    const float irid = ClampFinite(params.IridescenceStrength, 0.0f, 1.0f, 0.6f);
    const ColorLinear baseCol(
        0.10f + 0.18f * std::cos(kTwoPi * (0.00f + nDotV * 0.65f)) * irid + 0.25f * result.RachisMask,
        0.16f + 0.26f * std::cos(kTwoPi * (0.33f + nDotV * 0.65f)) * irid + 0.23f * result.RachisMask,
        0.22f + 0.34f * std::cos(kTwoPi * (0.67f + nDotV * 0.65f)) * irid + 0.20f * result.RachisMask,
        result.Alpha);

    result.Radiance = ColorLinear(
        std::max(0.0f, baseCol.r + 0.45f * result.PrimaryGlint + 0.20f * result.SecondaryGlint),
        std::max(0.0f, baseCol.g + 0.50f * result.PrimaryGlint + 0.28f * result.SecondaryGlint),
        std::max(0.0f, baseCol.b + 0.55f * result.PrimaryGlint + 0.35f * result.SecondaryGlint),
        result.Alpha);
    return result;
}

SphereSoftShadowResult EvaluateSphereSoftShadow(const SphereSoftShadowParams& params)
{
    SphereSoftShadowResult result;
    const Mathematics::Vector3 toLight = params.LightCenter - params.ShadingPoint;
    const Mathematics::Vector3 toOccluder = params.OccluderCenter - params.ShadingPoint;
    const float distLight = toLight.Length();
    const float distOcc = toOccluder.Length();

    if (distLight <= 1e-5f)
    {
        result.Visibility = 1.0f;
        return result;
    }

    const float rLight = std::max(0.0f, params.LightRadius);
    const float rOcc = std::max(0.0f, params.OccluderRadius);
    const float sinLight = std::clamp(rLight / distLight, 0.0f, 1.0f);
    const float thetaLight = std::asin(sinLight);
    const float cosLight = std::sqrt(std::max(0.0f, 1.0f - sinLight * sinLight));
    result.LightSolidAngle = kTwoPi * (1.0f - cosLight);

    if (distOcc <= 1e-5f || rOcc <= 0.0f)
    {
        result.Visibility = 1.0f;
        return result;
    }

    // Occluder behind the light cannot cast a shadow toward the shading point.
    if (distOcc >= distLight + rLight)
    {
        result.Visibility = 1.0f;
        return result;
    }

    const float sinOcc = std::clamp(rOcc / distOcc, 0.0f, 1.0f);
    const float thetaOcc = std::asin(sinOcc);
    const float cosOcc = std::sqrt(std::max(0.0f, 1.0f - sinOcc * sinOcc));
    result.OccluderSolidAngle = kTwoPi * (1.0f - cosOcc);

    const float cosSep = std::clamp(Mathematics::Vector3::Dot(toLight / distLight, toOccluder / distOcc), -1.0f, 1.0f);
    const float thetaSep = std::acos(cosSep);

    if (thetaSep >= thetaLight + thetaOcc)
    {
        result.OverlapSolidAngle = 0.0f;
        result.OccludedFraction = 0.0f;
        result.Visibility = 1.0f;
        return result;
    }

    if (thetaOcc >= thetaLight + thetaSep)
    {
        result.OverlapSolidAngle = result.LightSolidAngle;
        result.OccludedFraction = 1.0f;
        result.Visibility = 0.0f;
        return result;
    }

    const float approxOverlap = CircleOverlapArea(thetaLight, thetaOcc, thetaSep);
    const float lightCapArea = kPi * thetaLight * thetaLight;
    const float fraction = lightCapArea > 1e-7f ? std::clamp(approxOverlap / lightCapArea, 0.0f, 1.0f) : 0.0f;
    result.OccludedFraction = fraction;
    result.OverlapSolidAngle = fraction * result.LightSolidAngle;
    result.Visibility = 1.0f - fraction;
    return result;
}

Mathematics::Vector3 EvaluateCie1931Xyz(float wavelengthNm)
{
    const float wl = wavelengthNm;
    const float t1 = (wl - 442.0f) * (wl < 442.0f ? 0.0624f : 0.0374f);
    const float t2 = (wl - 599.8f) * (wl < 599.8f ? 0.0264f : 0.0323f);
    const float t3 = (wl - 501.1f) * (wl < 501.1f ? 0.0490f : 0.0382f);
    const float x = 0.362f * std::exp(-0.5f * t1 * t1)
                  + 1.056f * std::exp(-0.5f * t2 * t2)
                  - 0.065f * std::exp(-0.5f * t3 * t3);

    const float u1 = (wl - 568.8f) * (wl < 568.8f ? 0.0213f : 0.0247f);
    const float u2 = (wl - 530.9f) * (wl < 530.9f ? 0.0613f : 0.0322f);
    const float y = 0.821f * std::exp(-0.5f * u1 * u1)
                  + 0.286f * std::exp(-0.5f * u2 * u2);

    const float v1 = (wl - 437.0f) * (wl < 437.0f ? 0.0845f : 0.0278f);
    const float v2 = (wl - 459.0f) * (wl < 459.0f ? 0.0385f : 0.0725f);
    const float z = 1.217f * std::exp(-0.5f * v1 * v1)
                  + 0.681f * std::exp(-0.5f * v2 * v2);

    return Mathematics::Vector3(std::max(0.0f, x), std::max(0.0f, y), std::max(0.0f, z));
}

ColorLinear CieXyzToLinearSrgb(const Mathematics::Vector3& xyz)
{
    const float r =  3.2406f * xyz.x - 1.5372f * xyz.y - 0.4986f * xyz.z;
    const float g = -0.9689f * xyz.x + 1.8758f * xyz.y + 0.0415f * xyz.z;
    const float b =  0.0557f * xyz.x - 0.2040f * xyz.y + 1.0570f * xyz.z;
    return ColorLinear(r, g, b, 1.0f);
}

SpectralTransportResult EvaluateSpectralTransport(const SpectralTransportParams& params)
{
    SpectralTransportResult result;
    const float hero = ClampFinite(params.HeroWavelengthNm, 380.0f, 780.0f, 530.0f);
    const float dist = ClampFinite(params.PathDistance, 0.0f, 1000.0f, 4.0f);
    const float scatterScale = ClampFinite(params.ScatteringScale, 0.0f, 10.0f, 0.18f);
    const float absorbScale = ClampFinite(params.AbsorptionScale, 0.0f, 10.0f, 0.06f);
    const float phase = HenyeyGreenstein(ClampFinite(params.CosTheta, -1.0f, 1.0f, 0.7f), params.AsymmetryG);

    constexpr float kMinWl = 380.0f;
    constexpr float kSpanWl = 400.0f; // 380..780 nm
    Mathematics::Vector3 xyz(0.0f, 0.0f, 0.0f);
    float sumT = 0.0f;

    for (int i = 0; i < 4; ++i)
    {
        const float wl = kMinWl + std::fmod((hero - kMinWl) + static_cast<float>(i) * (kSpanWl * 0.25f), kSpanWl);
        result.WavelengthsNm[i] = wl;
        const float ratio = 550.0f / wl;
        const float sigmaS = scatterScale * std::pow(ratio, 4.0f);
        const float sigmaA = absorbScale * (0.6f + 0.4f * (wl - kMinWl) / kSpanWl);
        const float transmittance = std::exp(-(sigmaS + sigmaA) * dist);
        result.Transmittances[i] = transmittance;
        sumT += transmittance;

        const float spectralRadiance = transmittance + (1.0f - transmittance) * phase * 0.5f;
        xyz = xyz + EvaluateCie1931Xyz(wl) * (spectralRadiance * 0.25f);
    }

    result.CieXyz = xyz;
    result.LinearRgb = ClampColorNonNegative(CieXyzToLinearSrgb(xyz));
    result.MeanTransmittance = sumT * 0.25f;
    return result;
}

SpectralSkyResult EvaluateSpectralSky(const SpectralSkyParams& params)
{
    SpectralSkyResult result;
    const Mathematics::Vector3 view = params.ViewDirection.NormalizeOr(Mathematics::Vector3(0.0f, 0.6f, 0.8f));
    const Mathematics::Vector3 sun = params.SunDirection.NormalizeOr(Mathematics::Vector3(0.0f, 0.4f, 0.9165f));
    const float cosTheta = std::clamp(Mathematics::Vector3::Dot(view, sun), -1.0f, 1.0f);
    const float elevation = std::max(0.04f, view.y);
    const float opticalDepth = 1.0f / (elevation + 0.15f * std::pow(std::max(0.01f, elevation * 90.0f + 3.885f), -1.253f));

    const float rayleighPhase = (3.0f / (16.0f * kPi)) * (1.0f + cosTheta * cosTheta);
    const float miePhase = HenyeyGreenstein(cosTheta, params.MieG);
    const int samples = std::clamp(params.WavelengthSamples, 5, 65);
    const float dLambda = 400.0f / static_cast<float>(samples);

    Mathematics::Vector3 xyz(0.0f, 0.0f, 0.0f);
    for (int i = 0; i < samples; ++i)
    {
        const float wl = 380.0f + (static_cast<float>(i) + 0.5f) * dLambda;
        const float ratio = 550.0f / wl;
        const float tauR = 0.12f * params.RayleighStrength * std::pow(ratio, 4.0f) * opticalDepth;
        const float tauM = 0.05f * params.MieStrength * std::pow(ratio, 1.3f) * opticalDepth;
        const float inScatter = (tauR * rayleighPhase + tauM * miePhase) * std::exp(-0.35f * (tauR + tauM));
        xyz = xyz + EvaluateCie1931Xyz(wl) * (inScatter * dLambda * 0.06f);
    }

    result.CieXyz = xyz;
    const float xyzSum = xyz.x + xyz.y + xyz.z;
    if (xyzSum > 1e-6f)
    {
        result.ChromaticityX = xyz.x / xyzSum;
        result.ChromaticityY = xyz.y / xyzSum;
    }
    result.RelativeLuminance = std::max(0.0f, xyz.y);
    result.LinearRgb = ClampColorNonNegative(CieXyzToLinearSrgb(xyz));
    return result;
}

CausticPhotonResult EvaluateCausticPhotonMap(const CausticPhotonParams& params)
{
    CausticPhotonResult result;
    const int gridRes = std::clamp(params.GridResolution, 8, 128);
    const int photonSide = std::clamp(params.PhotonGridSide, 4, 128);
    const float ior = ClampFinite(params.RefractiveIndex, 1.01f, 2.5f, 1.333f);
    const float depth = ClampFinite(params.WaterDepth, 0.1f, 10.0f, 1.8f);
    const float amp = ClampFinite(params.WaveAmplitude, 0.0f, 0.6f, 0.18f);
    const float freq = ClampFinite(params.WaveFrequency, 0.5f, 10.0f, 2.0f);

    result.GridResolution = gridRes;
    result.Irradiance.assign(static_cast<std::size_t>(gridRes * gridRes), 0.0f);

    const Mathematics::Vector3 sunRay(0.0f, -1.0f, 0.0f);
    const float photonFlux = static_cast<float>(gridRes * gridRes) / static_cast<float>(photonSide * photonSide);

    for (int py = 0; py < photonSide; ++py)
    {
        for (int px = 0; px < photonSide; ++px)
        {
            const float u = (static_cast<float>(px) + 0.5f) / static_cast<float>(photonSide);
            const float v = (static_cast<float>(py) + 0.5f) / static_cast<float>(photonSide);
            const float angleU = u * kTwoPi * freq + params.PhaseRadians;
            const float angleV = v * kTwoPi * freq - params.PhaseRadians * 0.6f;

            const float dhdu = amp * freq * kTwoPi * std::cos(angleU) * std::cos(angleV);
            const float dhdv = -amp * freq * kTwoPi * std::sin(angleU) * std::sin(angleV);
            const Mathematics::Vector3 normal = Mathematics::Vector3(-dhdu * 0.12f, 1.0f, -dhdv * 0.12f)
                                                    .NormalizeOr(Mathematics::Vector3(0.0f, 1.0f, 0.0f));
            bool tir = false;
            const Mathematics::Vector3 refr = RefractVector(sunRay, normal, 1.0f / ior, tir);
            const float t = depth / std::max(0.15f, -refr.y);

            float hitU = u + refr.x * t * 0.12f;
            float hitV = v + refr.z * t * 0.12f;
            hitU = hitU - std::floor(hitU);
            hitV = hitV - std::floor(hitV);

            const float gx = hitU * static_cast<float>(gridRes) - 0.5f;
            const float gy = hitV * static_cast<float>(gridRes) - 0.5f;
            const int x0 = static_cast<int>(std::floor(gx));
            const int y0 = static_cast<int>(std::floor(gy));
            const float fx = gx - static_cast<float>(x0);
            const float fy = gy - static_cast<float>(y0);

            auto splat = [&](int ix, int iy, float weight) {
                const int wx = ((ix % gridRes) + gridRes) % gridRes;
                const int wy = ((iy % gridRes) + gridRes) % gridRes;
                result.Irradiance[static_cast<std::size_t>(wy * gridRes + wx)] += photonFlux * weight;
            };

            splat(x0, y0, (1.0f - fx) * (1.0f - fy));
            splat(x0 + 1, y0, fx * (1.0f - fy));
            splat(x0, y0 + 1, (1.0f - fx) * fy);
            splat(x0 + 1, y0 + 1, fx * fy);
            ++result.DepositedPhotons;
        }
    }

    float sum = 0.0f;
    float minVal = 1e30f;
    float maxVal = 0.0f;
    for (float e : result.Irradiance)
    {
        sum += e;
        minVal = std::min(minVal, e);
        maxVal = std::max(maxVal, e);
    }

    result.TotalEnergy = sum;
    result.MeanIrradiance = sum / static_cast<float>(result.Irradiance.size());
    result.PeakIrradiance = maxVal;
    result.ContrastRatio = minVal > 1e-4f ? (maxVal / minVal) : maxVal;
    return result;
}

PaletteRampResult EvaluatePaletteRampLighting(const PaletteRampParams& params)
{
    PaletteRampResult result;
    const Mathematics::Vector3 n = params.Normal.NormalizeOr(Mathematics::Vector3(0.0f, 1.0f, 0.0f));
    const Mathematics::Vector3 l = params.LightDir.NormalizeOr(Mathematics::Vector3(0.0f, 1.0f, 0.0f));
    const float nDotL = std::clamp(Mathematics::Vector3::Dot(n, l), 0.0f, 1.0f);
    const float shadow = ClampFinite(params.ShadowAttenuation, 0.0f, 1.0f, 1.0f);
    result.RawTone = std::clamp(nDotL * shadow, 0.0f, 1.0f);

    const float dither = Bayer4x4(params.PixelX, params.PixelY) * ClampFinite(params.DitherStrength, 0.0f, 1.0f, 0.15f);
    result.DitheredTone = std::clamp(result.RawTone + dither, 0.0f, 1.0f);

    static const std::vector<ColorLinear> kDefaultPalette = {
        ColorLinear(0.04f, 0.05f, 0.11f, 1.0f),
        ColorLinear(0.14f, 0.17f, 0.30f, 1.0f),
        ColorLinear(0.32f, 0.42f, 0.62f, 1.0f),
        ColorLinear(0.68f, 0.74f, 0.80f, 1.0f),
        ColorLinear(0.96f, 0.90f, 0.76f, 1.0f)
    };
    const std::vector<ColorLinear>& palette = params.RampPalette.empty() ? kDefaultPalette : params.RampPalette;
    const int lastIndex = static_cast<int>(palette.size()) - 1;
    const int band = std::clamp(static_cast<int>(std::floor(result.DitheredTone * static_cast<float>(palette.size()))), 0, lastIndex);
    result.SelectedBand = band;
    result.Color = ClampColorNonNegative(palette[static_cast<std::size_t>(band)]);
    return result;
}

RoomDaylightResult EvaluateRoomDaylight(const RoomDaylightParams& params)
{
    RoomDaylightResult result;
    const float w = ClampFinite(params.WindowWidth, 0.1f, 50.0f, 2.2f);
    const float h = ClampFinite(params.WindowHeight, 0.1f, 20.0f, 1.6f);
    const float dist = ClampFinite(params.PointDistanceFromWall, 0.1f, 50.0f, 2.4f);
    const float sillRel = params.WindowSillHeight - params.PointWorkplaneHeight;
    const int sx = std::clamp(params.SamplesX, 4, 64);
    const int sy = std::clamp(params.SamplesY, 4, 64);

    const float dx = w / static_cast<float>(sx);
    const float dy = h / static_cast<float>(sy);
    const float patchArea = dx * dy;

    float solidAngle = 0.0f;
    float weightedSky = 0.0f;
    for (int iy = 0; iy < sy; ++iy)
    {
        const float y = sillRel + (static_cast<float>(iy) + 0.5f) * dy;
        for (int ix = 0; ix < sx; ++ix)
        {
            const float x = (-0.5f * w + (static_cast<float>(ix) + 0.5f) * dx) - params.PointLateralOffset;
            const Mathematics::Vector3 toPatch(x, y, dist);
            const float rSq = std::max(1e-4f, toPatch.LengthSquared());
            const float r = std::sqrt(rSq);
            const Mathematics::Vector3 dir = toPatch / r;
            const float cosIncidenceOnWindow = std::max(0.0f, dir.z);
            const float sinElevation = std::max(0.0f, dir.y);
            const float dOmega = patchArea * cosIncidenceOnWindow / rSq;
            solidAngle += dOmega;
            // CIE overcast sky luminance weighting relative to horizontal illuminance.
            const float cieLuminanceRatio = (1.0f + 2.0f * sinElevation) / 3.0f;
            weightedSky += dOmega * sinElevation * cieLuminanceRatio;
        }
    }

    result.SkySolidAngleSr = solidAngle;
    result.SkyFactorPercent = std::clamp((solidAngle / kTwoPi) * 100.0f, 0.0f, 100.0f);
    const float dfRatio = std::clamp((weightedSky / (kPi * (7.0f / 9.0f))), 0.0f, 1.0f);
    result.DaylightFactorPercent = dfRatio * 100.0f;
    result.InteriorIrradianceLux = dfRatio * std::max(0.0f, params.OutdoorSkyIrradianceLux);
    return result;
}

} // namespace GameEngine::SpecialtyShowcase
