// SPDX-License-Identifier: MPL-2.0
//
// Erosion filter, from the technique "Fast and Gorgeous Erosion Filter" by Rune
// Skovbo Johansen (https://blog.runevision.com/2026/03/fast-and-gorgeous-erosion-filter.html),
// lineage Clay John 2018 / Felix Westin 2023 / Johansen 2026.
// Adapted here as an additive offset over the engine's own fBM basis, with an
// analytic gradient and an authorable edge-rounding knob; the modifications are
// listed in ThirdParty/RunevisionErosionFilter/UPSTREAM.md.
//
// MPL v2 covers this file, ErosionFilter.h, and erosion_filter.glsl and
// nothing else — every modification to the technique stays inside them. The fBM
// basis this filter carves is the engine's own and stays under the engine's
// licence; calling it from here does not extend MPL to it.

#include "TerrainECS/Erosion/ErosionFilter.h"

#include "Mathematics/Interpolation.h"
#include "Mathematics/Transcendental.h"
#include "Noise/FractalNoise.h"
#include "Noise/Gradient/GradientNoise2D.h"
#include "Terrain/Heightfield.h"
#include "Terrain/TerrainNoiseStack.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::TerrainECS::Erosion
{
namespace
{

constexpr float32 kTwoPi = 6.28318530717958647692f;

// Stripe wavelength is one cell, so the pivot jitter is a fraction of a cell.
// At full jitter pivots from adjacent cells can coincide, which collapses the
// blend back to a single-pivot rotation and brings back the distortion the cell
// grid exists to avoid.
constexpr float32 kCellJitter = 0.7f;

// Partial normalisation gain. Every blended magnitude is scaled by this, then
// capped at 1: magnitudes at or above 1/gain reach full amplitude, and smaller
// ones are scaled by the same gain rather than all the way to 1. Normalising
// them fully would amplify waves that nearly cancel into spikes.
constexpr float32 kGullyNormalizeGain = 2.0f;

constexpr float32 kErosionLacunarity = 2.0f;
constexpr float32 kErosionPersistence = 0.5f;

// Base-noise gradient magnitude that reads as "fully steep" for the slope mask,
// in units of the fBM's own amplitude envelope times its frequency.
constexpr float32 kSlopeReference = 2.0f;

// First erosion octave's amplitude as a fraction of the base fBM envelope, so
// ErosionStrength 1 is a strong carve rather than an unusable one.
constexpr float32 kErosionAmplitudeScale = 0.35f;

constexpr float32 kMinStripeMagnitude = 1e-6f;
constexpr float32 kMinGradientLength = 1e-8f;

// Decorrelates each gully octave's cell lattice. Serves the same purpose as the
// base fBM's own octave stride, at a different value: the two lattices are
// independent, so sharing a stride would correlate the gullies with the terrain
// they carve.
constexpr uint32 kOctaveSeedStride = 131u;

// Upstream helper. Starts gently instead of vertically — sqrt's shape without
// sqrt's infinite slope at 0, which is what keeps peaks and valleys from
// showing a hard erosion onset.
float32 EaseOut(float32 t)
{
    const float32 inv = 1.0f - Math::Clamp01(t);
    return 1.0f - inv * inv;
}

// Upstream helper. A power below 1 pulls the result DOWN — (1-t)^p exceeds
// (1-t) there, so 1-(1-t)^p falls below t — which is how a finer octave is
// confined to ground the coarser one already steepened. Power 1 is identity;
// above 1 the mask opens up instead.
float32 PowInv(float32 t, float32 power)
{
    return 1.0f - Math::Pow(1.0f - Math::Clamp01(t), power);
}

// Cell jitter in [-0.5, 0.5] before the kCellJitter scale.
float32 JitterFromHash(uint32 h)
{
    return static_cast<float32>(h & 0xFFFFFFu) * (1.0f / 16777216.0f) - 0.5f;
}

// The stripe wave from the four cells whose jittered pivots bracket the sample,
// blended by the same smoothstep weights the noise lattice uses. Unaligned
// waves of one frequency average to a lower-amplitude wave of that frequency,
// which is what hides the cell seams; the amplitude loss is what
// PartialNormalize then undoes.
//
// All four cells share one wave axis, taken from the gradient at the sample.
// The pivots differ, so what varies between cells is the phase, not the
// direction — that is the point of the cell grid: it keeps the rotation arm
// (sample minus pivot) short, instead of rotating the whole plane about one
// distant origin.
//
// The cells and the pivots are counted from the coordinate's base cell, and
// only the hash reads the base, so the arm keeps its precision far out.
void BlendedStripes(const Noise::NoiseLatticeCoordinate2D& coordinate, float32 axisX, float32 axisZ, uint32 seed,
                    float32& outCos, float32& outSin)
{
    const float32 px = coordinate.OffsetX;
    const float32 pz = coordinate.OffsetZ;
    const float32 gx = px - 0.5f;
    const float32 gz = pz - 0.5f;
    const int32 cx = static_cast<int32>(std::floor(gx));
    const int32 cz = static_cast<int32>(std::floor(gz));
    const float32 fx = gx - static_cast<float32>(cx);
    const float32 fz = gz - static_cast<float32>(cz);
    const float32 wx = fx * fx * (3.0f - 2.0f * fx);
    const float32 wz = fz * fz * (3.0f - 2.0f * fz);

    outCos = 0.0f;
    outSin = 0.0f;
    for (int32 dz = 0; dz <= 1; ++dz)
    {
        for (int32 dx = 0; dx <= 1; ++dx)
        {
            const uint32 h = Noise::LatticeHash(Noise::WrappedLatticeCell(coordinate.BaseCellX, cx + dx),
                                                Noise::WrappedLatticeCell(coordinate.BaseCellZ, cz + dz), seed);
            const float32 pivotX = static_cast<float32>(cx + dx) + 0.5f +
                                   JitterFromHash(h) * kCellJitter;
            const float32 pivotZ = static_cast<float32>(cz + dz) + 0.5f +
                                   JitterFromHash(h * 2654435761u) * kCellJitter;
            const float32 phase = kTwoPi * ((px - pivotX) * axisX + (pz - pivotZ) * axisZ);
            const float32 w = (dx != 0 ? wx : 1.0f - wx) * (dz != 0 ? wz : 1.0f - wz);
            const Math::SinAndCos wave = Math::SinCos(phase);
            outCos += w * wave.Cos;
            outSin += w * wave.Sin;
        }
    }
}

// Upstream's partial normalisation: treat the blended pair as a point that
// should sit on the unit circle and push it back out by a bounded gain rather
// than all the way, so that where the waves nearly cancel the result stays
// small instead of becoming a spike.
void PartialNormalize(float32& waveCos, float32& waveSin)
{
    const float32 mag = std::sqrt(waveCos * waveCos + waveSin * waveSin);
    if (mag <= kMinStripeMagnitude)
        return;
    const float32 target = std::min(mag * kGullyNormalizeGain, 1.0f);
    const float32 scale = target / mag;
    waveCos *= scale;
    waveSin *= scale;
}

ErosionSample ApplyErosionOctaves(float32 baseValue, float32 centeredAltitude,
                                  float32 baseGradX, float32 baseGradZ,
                                  float32 envelope, float32 baseFrequency, uint32 seed,
                                  const Noise::NoiseFramePoint2D& point,
                                  float32 minResolvedCellMeters, const ErosionParams& params)
{
    if (params.Strength <= 0.0f || params.Octaves == 0u || baseFrequency <= 0.0f || envelope <= 0.0f)
        return {baseValue, 0.5f};

    const float32 altitude = std::clamp(centeredAltitude, -1.0f, 1.0f);
    const float32 altitudeFade = 1.0f - Math::Clamp01(params.Fade) * std::abs(altitude);

    const float32 slopeNorm = 1.0f / (envelope * baseFrequency * kSlopeReference);
    const float32 slope = std::sqrt(baseGradX * baseGradX + baseGradZ * baseGradZ) * slopeNorm;
    const float32 slopeMask = EaseOut(slope);

    const float32 detail = params.Detail > 0.0f ? params.Detail : 1.0f;
    const float32 rounding = Math::Clamp01(params.EdgeRounding);

    float32 flowGX = baseGradX;
    float32 flowGZ = baseGradZ;
    float32 combiMask = slopeMask * altitudeFade;
    float32 eFreq = baseFrequency * (params.Frequency > 0.0f ? params.Frequency : 1.0f);
    float32 eAmp = envelope * kErosionAmplitudeScale;
    float32 total = 0.0f;
    float32 ridgeSum = 0.0f;
    float32 ridgeWeightSum = 0.0f;

    const uint32 erosionOctaves = std::min(params.Octaves, Noise::kMaxOctaves);
    for (uint32 i = 0; i < erosionOctaves; ++i)
    {
        if (minResolvedCellMeters > 0.0f && eFreq * minResolvedCellMeters > 1.0f)
            break;

        const float32 len = std::sqrt(flowGX * flowGX + flowGZ * flowGZ);
        float32 axisX = 1.0f;
        float32 axisZ = 0.0f;
        if (len > kMinGradientLength)
        {
            axisX = -flowGZ / len;
            axisZ = flowGX / len;
        }

        float32 waveCos = 0.0f;
        float32 waveSin = 0.0f;
        BlendedStripes(Noise::NoiseLatticeCoordinate2D::FromFramePoint(point, eFreq), axisX, axisZ,
                       seed + i * kOctaveSeedStride, waveCos, waveSin);
        PartialNormalize(waveCos, waveSin);

        const float32 octaveContribution = eAmp * waveCos * combiMask;
        total += octaveContribution;
        ridgeSum += octaveContribution;
        ridgeWeightSum += eAmp;

        // Smooth approximation of sign(waveSin) so flowG never jumps discontinuously
        // across waveSin == 0 and tears subsequent octaves into razor creases.
        const float32 softWidth = 0.12f + 0.38f * rounding;
        const float32 straight = waveSin / std::sqrt(waveSin * waveSin + softWidth * softWidth);
        const float32 slopeTerm = straight * (1.0f - rounding) + waveSin * rounding;
        const float32 gullyGrad = -kTwoPi * eFreq * eAmp * combiMask *
                                  params.GullyWeight * slopeTerm;
        flowGX += gullyGrad * axisX;
        flowGZ += gullyGrad * axisZ;

        combiMask = PowInv(combiMask, detail) * slopeMask * altitudeFade;
        eAmp *= kErosionPersistence;
        eFreq *= kErosionLacunarity;
    }

    const float32 ridge = ridgeWeightSum > 0.0f
        ? std::clamp(0.5f + 0.5f * (ridgeSum / ridgeWeightSum) * std::min(params.Strength, 1.5f), 0.0f, 1.0f)
        : 0.5f;
    return {baseValue + params.Strength * total, ridge};
}

// Mirror of Heightfield.cpp NoiseHash / SmoothNoise with exact analytic derivatives.
float32 BaseNoiseHash(int32 x, int32 z, uint32 seed)
{
    uint32 h = static_cast<uint32>(x) * 374761393u +
               static_cast<uint32>(z) * 668265263u +
               seed * 1274126177u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h = h ^ (h >> 16);
    return static_cast<float32>(h & 0x7FFFFFFFu) / static_cast<float32>(0x7FFFFFFFu);
}

Noise::NoiseSample BaseSmoothNoiseWithDerivatives(const Noise::NoiseLatticeCoordinate2D& coordinate, uint32 seed)
{
    const Noise::NoiseLatticeAxis axisX = Noise::LocateLatticeAxis(coordinate.BaseCellX, coordinate.OffsetX);
    const Noise::NoiseLatticeAxis axisZ = Noise::LocateLatticeAxis(coordinate.BaseCellZ, coordinate.OffsetZ);
    const int32 ix = axisX.Cell;
    const int32 iz = axisZ.Cell;
    const int32 ix1 = Noise::WrappedLatticeCell(ix, 1);
    const int32 iz1 = Noise::WrappedLatticeCell(iz, 1);
    const float32 fx = axisX.Fraction;
    const float32 fz = axisZ.Fraction;

    const float32 sx = fx * fx * (3.0f - 2.0f * fx);
    const float32 sz = fz * fz * (3.0f - 2.0f * fz);
    const float32 dsx = 6.0f * fx * (1.0f - fx);
    const float32 dsz = 6.0f * fz * (1.0f - fz);

    const float32 n00 = BaseNoiseHash(ix, iz, seed);
    const float32 n10 = BaseNoiseHash(ix1, iz, seed);
    const float32 n01 = BaseNoiseHash(ix, iz1, seed);
    const float32 n11 = BaseNoiseHash(ix1, iz1, seed);

    const float32 nx0 = n00 + sx * (n10 - n00);
    const float32 nx1 = n01 + sx * (n11 - n01);
    const float32 dnx0 = dsx * (n10 - n00);
    const float32 dnx1 = dsx * (n11 - n01);

    Noise::NoiseSample out{};
    out.Value = nx0 + sz * (nx1 - nx0);
    out.DValueDX = dnx0 + sz * (dnx1 - dnx0);
    out.DValueDZ = dsz * (nx1 - nx0);
    return out;
}

Noise::NoiseSample SampleWorldSpaceBaseNoiseWithDerivatives(const Terrain::TerrainNoiseStack& stack,
                                                            const Noise::NoiseFramePoint2D& point,
                                                            float32 minResolvedCellMeters,
                                                            float32 maxGradFreq)
{
    constexpr float32 kValueNoiseMean = 0.5f;
    const uint32 largeOctaves = stack.LargeOctaves();
    float32 amp = 1.0f;
    for (uint32 o = 0; o < largeOctaves; ++o)
        amp *= Terrain::TerrainNoiseStack::kLargeOctaveGrowth;

    float32 value = 0.0f;
    float32 gradX = 0.0f;
    float32 gradZ = 0.0f;
    float32 freq = stack.TopFrequency;
    float32 detailTotal = 0.0f;

    for (uint32 o = 0; o < stack.Octaves; ++o)
    {
        if (o == largeOctaves)
            amp = 1.0f;
        if (freq * minResolvedCellMeters > 1.0f)
        {
            value += kValueNoiseMean * amp;
        }
        else
        {
            const Noise::NoiseSample s = BaseSmoothNoiseWithDerivatives(
                Noise::NoiseLatticeCoordinate2D::FromFramePoint(point, freq), stack.TopSeed + o);
            value += s.Value * amp;
            if (maxGradFreq <= 0.0f || freq <= maxGradFreq)
            {
                gradX += s.DValueDX * freq * amp;
                gradZ += s.DValueDZ * freq * amp;
            }
        }
        freq *= 2.0f;
        if (o < largeOctaves)
        {
            amp /= Terrain::TerrainNoiseStack::kLargeOctaveGrowth;
            continue;
        }
        detailTotal += amp;
        amp *= stack.Gain;
    }

    if (detailTotal <= 0.0f)
        return {};
    const float32 scale = stack.Amplitude / detailTotal;
    return {value * scale, gradX * scale, gradZ * scale};
}

} // namespace

ErosionSample ErodedFBMNoise2DWithRidge(const Noise::NoiseFramePoint2D& point, float32 frequency,
                                       float32 amplitude, uint32 octaves, uint32 seed,
                                       float32 lacunarity, float32 persistence,
                                       const ErosionParams& params)
{
    const Noise::NoiseSample base = Noise::FBMNoise2DWithDerivatives(
        point, frequency, amplitude, octaves, seed, lacunarity, persistence);
    if (params.Strength <= 0.0f || params.Octaves == 0u || frequency <= 0.0f)
        return {base.Value, 0.5f};

    float32 envelope = 0.0f;
    float32 amp = amplitude;
    const uint32 count = std::min(octaves, Noise::kMaxOctaves);
    for (uint32 i = 0; i < count; ++i)
    {
        envelope += std::abs(amp);
        amp *= persistence;
    }
    if (envelope <= 0.0f)
        return {base.Value, 0.5f};

    const float32 altitude = std::clamp(base.Value / envelope, -1.0f, 1.0f);
    return ApplyErosionOctaves(base.Value, altitude, base.DValueDX, base.DValueDZ,
                               envelope, frequency, seed, point, 0.0f, params);
}

float32 ErodedFBMNoise2D(const Noise::NoiseFramePoint2D& point, float32 frequency, float32 amplitude,
                         uint32 octaves, uint32 seed, float32 lacunarity, float32 persistence,
                         const ErosionParams& params)
{
    return ErodedFBMNoise2DWithRidge(point, frequency, amplitude, octaves, seed,
                                     lacunarity, persistence, params).Height;
}

ErosionSample ErodedBaseNoise2DWithRidge(const Terrain::TerrainNoiseStack& stack,
                                         Mathematics::Vector2 anchor, Mathematics::Vector2 point,
                                         float32 minResolvedCellMeters, const ErosionParams& params)
{
    const Noise::NoiseFramePoint2D framePoint{anchor, point};
    if (params.Strength <= 0.0f || params.Octaves == 0u || stack.TopFrequency <= 0.0f)
    {
        const Noise::NoiseSample base = SampleWorldSpaceBaseNoiseWithDerivatives(
            stack, framePoint, minResolvedCellMeters, 0.0f);
        return {base.Value, 0.5f};
    }

    const uint32 largeOctaves = stack.LargeOctaves();
    float32 detailFreq = stack.TopFrequency;
    for (uint32 k = 0; k < largeOctaves; ++k)
        detailFreq *= 2.0f;

    const float32 freqRatio = std::max(params.Frequency > 0.0f ? params.Frequency : 1.0f, 1.0f);
    const float32 erosionStartFreq = detailFreq * freqRatio;
    const float32 maxGradFreq = std::max(detailFreq, erosionStartFreq * 0.5f);

    const Noise::NoiseSample base = SampleWorldSpaceBaseNoiseWithDerivatives(
        stack, framePoint, minResolvedCellMeters, maxGradFreq);
    const float32 bandTop = stack.BandTop();
    const float32 halfBand = 0.5f * bandTop;
    if (halfBand <= 0.0f)
        return {base.Value, 0.5f};

    const float32 centeredAltitude = std::clamp((base.Value - halfBand) / halfBand, -1.0f, 1.0f);
    const float32 erosionEnvelope = halfBand / freqRatio;
    ErosionParams scaledParams = params;
    scaledParams.Frequency = 1.0f;

    return ApplyErosionOctaves(base.Value, centeredAltitude, base.DValueDX, base.DValueDZ,
                               erosionEnvelope, erosionStartFreq, stack.TopSeed, framePoint,
                               minResolvedCellMeters, scaledParams);
}

float32 ErodedBaseNoise2D(const Terrain::TerrainNoiseStack& stack, Mathematics::Vector2 anchor,
                          Mathematics::Vector2 point, float32 minResolvedCellMeters,
                          const ErosionParams& params)
{
    return ErodedBaseNoise2DWithRidge(stack, anchor, point, minResolvedCellMeters, params).Height;
}

void FillRegionWithErodedBaseNoise(Terrain::HeightfieldData& field,
                                   const Terrain::TerrainNoiseStack& stack,
                                   float32 anchorX, float32 anchorZ,
                                   float32 worldOriginX, float32 worldOriginZ,
                                   float32 worldSizeX, float32 worldSizeZ,
                                   int32 minX, int32 minZ, int32 maxX, int32 maxZ,
                                   float32 minResolvedCellMeters, const ErosionParams& params)
{
    const uint32 w = field.GetWidth();
    const uint32 h = field.GetHeight();
    if (w < 2u || h < 2u)
        return;

    const uint32 x0 = static_cast<uint32>(std::max(minX, 0));
    const uint32 z0 = static_cast<uint32>(std::max(minZ, 0));
    const uint32 x1 = static_cast<uint32>(std::min(maxX, static_cast<int32>(w) - 1));
    const uint32 z1 = static_cast<uint32>(std::min(maxZ, static_cast<int32>(h) - 1));
    if (x0 > x1 || z0 > z1)
        return;

    const float32 spacingX = worldSizeX / static_cast<float32>(w - 1);
    const float32 spacingZ = worldSizeZ / static_cast<float32>(h - 1);
    const Mathematics::Vector2 anchor{anchorX, anchorZ};
    for (uint32 z = z0; z <= z1; ++z)
    {
        const float32 wz = worldOriginZ + static_cast<float32>(z) * spacingZ;
        for (uint32 x = x0; x <= x1; ++x)
        {
            const float32 wx = worldOriginX + static_cast<float32>(x) * spacingX;
            field.SetSample(x, z, ErodedBaseNoise2D(stack, anchor, {wx, wz}, minResolvedCellMeters, params));
        }
    }
}

} // namespace GameEngine::TerrainECS::Erosion
