#pragma once

#include "Ocean/OceanTypes.h"
#include "Types/Types.h"

namespace GameEngine::Components
{
struct OceanWaveSpectrum;
} // namespace GameEngine::Components

namespace GameEngine::Ocean
{

enum class OceanWaveSpectrumModel : uint32
{
    PiersonMoskowitz = 0u,
    JONSWAP = 1u,
    Phillips = 2u,
};

// Returns the nominal wavelength (meters) for octave i in [0, kOceanSpectrumOctaves): 0.0625 * 2^i.
float32 OceanSpectrumOctaveWavelength(uint32 octave);

// Populates spectrum.SpectrumPower[0..13] in [0.0f, 2.0f] for the requested oceanographic model,
// wind speed (m/s), and fetch (meters, used by JONSWAP). Any octave with lockedOctaves[i] == true
// is left untouched. Gravity defaults to 9.81 * max(spectrum.GravityScale, 0.01f).
void GenerateOceanWaveSpectrum(OceanWaveSpectrumModel model,
                               float32 windSpeedMetersPerSecond,
                               float32 fetchMeters,
                               Components::OceanWaveSpectrum& spectrum,
                               const bool* lockedOctaves = nullptr);

} // namespace GameEngine::Ocean
