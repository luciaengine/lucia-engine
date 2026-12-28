#include "Ocean/OceanWaveSpectrumPresets.h"

#include "Components/Rendering/Ocean.h"

#include <gtest/gtest.h>

#include <cmath>

namespace GameEngine::Ocean
{
namespace
{

TEST(OceanWaveSpectrumPresetsTests, AllModelsStayFiniteAndWithinAuthoringBounds)
{
    const OceanWaveSpectrumModel models[] = {
        OceanWaveSpectrumModel::PiersonMoskowitz,
        OceanWaveSpectrumModel::JONSWAP,
        OceanWaveSpectrumModel::Phillips,
    };
    const float32 winds[] = {2.0f, 8.0f, 20.0f};
    for (OceanWaveSpectrumModel model : models)
    {
        for (float32 wind : winds)
        {
            Components::OceanWaveSpectrum spec{};
            GenerateOceanWaveSpectrum(model, wind, 100000.0f, spec);
            for (uint32 i = 0u; i < kOceanSpectrumOctaves; ++i)
            {
                EXPECT_TRUE(std::isfinite(spec.SpectrumPower[i]));
                EXPECT_GE(spec.SpectrumPower[i], 0.0f);
                EXPECT_LE(spec.SpectrumPower[i], 2.0f);
            }
        }
    }
}

TEST(OceanWaveSpectrumPresetsTests, CalmZeroOrNegativeWindZeroesUnlockedBands)
{
    Components::OceanWaveSpectrum spec{};
    for (uint32 i = 0u; i < kOceanSpectrumOctaves; ++i)
        spec.SpectrumPower[i] = 1.25f;

    GenerateOceanWaveSpectrum(OceanWaveSpectrumModel::PiersonMoskowitz, 0.0f, 50000.0f, spec);
    for (uint32 i = 0u; i < kOceanSpectrumOctaves; ++i)
        EXPECT_FLOAT_EQ(spec.SpectrumPower[i], 0.0f);

    for (uint32 i = 0u; i < kOceanSpectrumOctaves; ++i)
        spec.SpectrumPower[i] = 1.25f;
    GenerateOceanWaveSpectrum(OceanWaveSpectrumModel::JONSWAP, -5.0f, 50000.0f, spec);
    for (uint32 i = 0u; i < kOceanSpectrumOctaves; ++i)
        EXPECT_FLOAT_EQ(spec.SpectrumPower[i], 0.0f);
}

TEST(OceanWaveSpectrumPresetsTests, StrongerWindShiftsEnergyToLongerSwellBands)
{
    Components::OceanWaveSpectrum calm{};
    Components::OceanWaveSpectrum storm{};
    GenerateOceanWaveSpectrum(OceanWaveSpectrumModel::PiersonMoskowitz, 4.0f, 100000.0f, calm);
    GenerateOceanWaveSpectrum(OceanWaveSpectrumModel::PiersonMoskowitz, 20.0f, 100000.0f, storm);

    // At 64 m wavelength (octave 10) and 128 m (octave 11), 20 m/s wind carries far more energy than 4 m/s.
    EXPECT_GT(storm.SpectrumPower[10], calm.SpectrumPower[10]);
    EXPECT_GT(storm.SpectrumPower[11], calm.SpectrumPower[11]);

    Components::OceanWaveSpectrum pCalm{};
    Components::OceanWaveSpectrum pStorm{};
    GenerateOceanWaveSpectrum(OceanWaveSpectrumModel::Phillips, 4.0f, 100000.0f, pCalm);
    GenerateOceanWaveSpectrum(OceanWaveSpectrumModel::Phillips, 20.0f, 100000.0f, pStorm);
    EXPECT_GT(pStorm.SpectrumPower[10], pCalm.SpectrumPower[10]);
}

TEST(OceanWaveSpectrumPresetsTests, JonswapPeakIsSharperThanPiersonMoskowitzAndShiftsWithFetch)
{
    Components::OceanWaveSpectrum pm{};
    Components::OceanWaveSpectrum jShort{};
    Components::OceanWaveSpectrum jLong{};
    GenerateOceanWaveSpectrum(OceanWaveSpectrumModel::PiersonMoskowitz, 12.0f, 50000.0f, pm);
    GenerateOceanWaveSpectrum(OceanWaveSpectrumModel::JONSWAP, 12.0f, 50000.0f, jShort);
    GenerateOceanWaveSpectrum(OceanWaveSpectrumModel::JONSWAP, 12.0f, 400000.0f, jLong);

    float32 maxPM = 0.0f;
    float32 maxJShort = 0.0f;
    uint32 peakOctaveShort = 0u;
    uint32 peakOctaveLong = 0u;
    float32 maxJLong = 0.0f;
    for (uint32 i = 0u; i < kOceanSpectrumOctaves; ++i)
    {
        maxPM = std::max(maxPM, pm.SpectrumPower[i]);
        if (jShort.SpectrumPower[i] > maxJShort)
        {
            maxJShort = jShort.SpectrumPower[i];
            peakOctaveShort = i;
        }
        if (jLong.SpectrumPower[i] > maxJLong)
        {
            maxJLong = jLong.SpectrumPower[i];
            peakOctaveLong = i;
        }
    }

    EXPECT_GT(maxJShort, maxPM) << "JONSWAP peak enhancement should exceed Pierson-Moskowitz";
    EXPECT_GE(peakOctaveLong, peakOctaveShort) << "longer fetch should shift JONSWAP peak to longer wavelengths";
    // At longer swell bands (e.g. peakOctaveLong), longer fetch delivers higher energy.
    EXPECT_GT(jLong.SpectrumPower[11], jShort.SpectrumPower[11]);
}

TEST(OceanWaveSpectrumPresetsTests, LockedOctavesArePreserved)
{
    Components::OceanWaveSpectrum spec{};
    bool locked[kOceanSpectrumOctaves]{};
    locked[3] = true;
    locked[9] = true;
    spec.SpectrumPower[3] = 1.77f;
    spec.SpectrumPower[9] = 0.42f;

    GenerateOceanWaveSpectrum(OceanWaveSpectrumModel::JONSWAP, 14.0f, 100000.0f, spec, locked);
    EXPECT_FLOAT_EQ(spec.SpectrumPower[3], 1.77f);
    EXPECT_FLOAT_EQ(spec.SpectrumPower[9], 0.42f);
}

} // namespace
} // namespace GameEngine::Ocean
