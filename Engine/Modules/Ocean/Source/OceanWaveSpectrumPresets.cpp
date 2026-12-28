#include "Ocean/OceanWaveSpectrumPresets.h"

#include "Components/Rendering/Ocean.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Ocean
{

namespace
{
constexpr float64 kGravityMetersPerSecondSquared = 9.81;
constexpr float64 kTwoPi = 6.28318530717958647692;
constexpr float64 kBaseWavelengthMeters = 0.0625;
constexpr float64 kPiersonMoskowitzAlpha = 0.0081;
constexpr float64 kJonswapGamma = 3.3;
constexpr float64 kMinFetchMeters = 100.0;
constexpr float32 kMinSpectrumPower = 0.0f;
constexpr float32 kMaxSpectrumPower = 2.0f;

float32 ClampPower(float64 value)
{
    if (!std::isfinite(value))
        return kMinSpectrumPower;
    return std::clamp(static_cast<float32>(value), kMinSpectrumPower, kMaxSpectrumPower);
}
} // namespace

float32 OceanSpectrumOctaveWavelength(uint32 octave)
{
    if (octave >= kOceanSpectrumOctaves)
        return static_cast<float32>(kBaseWavelengthMeters);
    return static_cast<float32>(kBaseWavelengthMeters * static_cast<float64>(1u << octave));
}

void GenerateOceanWaveSpectrum(OceanWaveSpectrumModel model,
                               float32 windSpeedMetersPerSecond,
                               float32 fetchMeters,
                               Components::OceanWaveSpectrum& spectrum,
                               const bool* lockedOctaves)
{
    const bool validWind = std::isfinite(windSpeedMetersPerSecond) && windSpeedMetersPerSecond > 0.0f;
    if (!validWind)
    {
        for (uint32 i = 0u; i < kOceanSpectrumOctaves; ++i)
        {
            if (lockedOctaves && lockedOctaves[i])
                continue;
            spectrum.SpectrumPower[i] = 0.0f;
        }
        return;
    }

    const float64 gravityScale =
        std::isfinite(spectrum.GravityScale) ? std::max(static_cast<float64>(spectrum.GravityScale), 0.01) : 1.0;
    const float64 gravity = kGravityMetersPerSecondSquared * gravityScale;
    const float64 windSpeed = static_cast<float64>(windSpeedMetersPerSecond);
    const float64 fetch =
        std::isfinite(fetchMeters) ? std::max(static_cast<float64>(fetchMeters), kMinFetchMeters) : 100000.0;

    // Precompute JONSWAP fetch-dependent parameters (Hasselmann 1973, gamma = 3.3).
    const float64 dimFetch = std::max(gravity * fetch / (windSpeed * windSpeed), 1.0);
    const float64 alphaJ = 0.076 * std::pow(dimFetch, -0.22);
    const float64 omegaP = 22.0 * std::cbrt((gravity * gravity) / (windSpeed * fetch));

    // Phillips largest wave parameter L = U^2 / g and capillary cutoff l = 0.001 * L.
    const float64 phillipsL = (windSpeed * windSpeed) / gravity;
    const float64 phillipsSmallL = 0.001 * phillipsL;

    for (uint32 i = 0u; i < kOceanSpectrumOctaves; ++i)
    {
        if (lockedOctaves && lockedOctaves[i])
            continue;

        const float64 wavelength = static_cast<float64>(OceanSpectrumOctaveWavelength(i));
        const float64 k = kTwoPi / wavelength;
        const float64 omega = std::sqrt(gravity * k);

        float64 ratio = 0.0;
        switch (model)
        {
        case OceanWaveSpectrumModel::PiersonMoskowitz:
        {
            const float64 q = gravity / (omega * windSpeed);
            const float64 q2 = q * q;
            ratio = std::exp(-0.74 * q2 * q2);
            break;
        }
        case OceanWaveSpectrumModel::JONSWAP:
        {
            const float64 sigma = (omega <= omegaP) ? 0.07 : 0.09;
            const float64 delta = (omega - omegaP) / (sigma * omegaP);
            const float64 peakExp = std::exp(-0.5 * delta * delta);
            const float64 gammaFactor = std::pow(kJonswapGamma, peakExp);
            const float64 p = omegaP / omega;
            const float64 p2 = p * p;
            ratio = (alphaJ / kPiersonMoskowitzAlpha) * std::exp(-1.25 * p2 * p2) * gammaFactor;
            break;
        }
        case OceanWaveSpectrumModel::Phillips:
        {
            const float64 kL = k * phillipsL;
            const float64 kl = k * phillipsSmallL;
            ratio = 1.15 * std::exp(-1.0 / (kL * kL)) * std::exp(-(kl * kl));
            break;
        }
        }

        spectrum.SpectrumPower[i] = ClampPower(ratio);
    }
}

} // namespace GameEngine::Ocean
