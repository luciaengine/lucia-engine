// SPDX-License-Identifier: MPL-2.0
//
// Erosion filter, from the technique "Fast and Gorgeous Erosion Filter" by Rune
// Skovbo Johansen (https://blog.runevision.com/2026/03/fast-and-gorgeous-erosion-filter.html),
// lineage Clay John 2018 / Felix Westin 2023 / Johansen 2026.
// Adapted here as an additive offset over the engine's own fBM basis, with an
// analytic gradient and an authorable edge-rounding knob; the modifications are
// listed in ThirdParty/RunevisionErosionFilter/UPSTREAM.md.
//
// MPL v2 covers ErosionFilter.h, ErosionFilter.cpp, and this file and nothing
// else — every modification to the technique stays inside them. Including this
// file does not place the including shader under MPL. The fBM basis this filter
// carves is the engine's own (terrain_surface_rules.glsl / Engine/Modules/Noise)
// and stays under the engine's licence; calling it from here does not extend
// MPL to it.

#ifndef GE_TERRAIN_EROSION_FILTER_DECLARED
#define GE_TERRAIN_EROSION_FILTER_DECLARED

// GE_EROSION_FILTER_BEGIN
// GPU twin of TerrainECS::Erosion::ErosionParams.
struct GEErosionParams
{
    float Strength;
    uint  Octaves;
    float Frequency;
    float Detail;
    float GullyWeight;
    float EdgeRounding;
    float Fade;
};

struct GEErosionWave
{
    float Cos;
    float Sin;
};

struct GEErosionSample
{
    float Height;
    float Ridge;
};

const float GE_EROSION_TWO_PI = 6.28318530717958647692f;
const float GE_EROSION_CELL_JITTER = 0.7f;
const float GE_EROSION_GULLY_NORMALIZE_GAIN = 2.0f;
const float GE_EROSION_LACUNARITY = 2.0f;
const float GE_EROSION_PERSISTENCE = 0.5f;
const float GE_EROSION_SLOPE_REFERENCE = 2.0f;
const float GE_EROSION_AMPLITUDE_SCALE = 0.35f;
const float GE_EROSION_MIN_STRIPE_MAGNITUDE = 1e-6f;
const float GE_EROSION_MIN_GRADIENT_LENGTH = 1e-8f;
const uint  GE_EROSION_OCTAVE_SEED_STRIDE = 131u;
const uint  GE_BASE_DETAIL_OCTAVES = 5u;
const float GE_BASE_LARGE_OCTAVE_GROWTH = 1.41421356f;

float GE_ErosionEaseOut(float t)
{
    float inv = 1.0f - clamp(t, 0.0f, 1.0f);
    return 1.0f - inv * inv;
}

float GE_ErosionPowInv(float t, float power)
{
    float inv = 1.0f - clamp(t, 0.0f, 1.0f);
    if (inv <= 0.0f)
        return 1.0f;
    return 1.0f - pow(inv, power);
}

float GE_ErosionJitterFromHash(uint h)
{
    return float(h & 0xFFFFFFu) * (1.0f / 16777216.0f) - 0.5f;
}

GEErosionWave GE_ErosionBlendedStripes(GENoiseLatticeCoordinate coordinate,
                                       float axisX, float axisZ, uint seed)
{
    float px = coordinate.OffsetX;
    float pz = coordinate.OffsetZ;
    float gx = px - 0.5f;
    float gz = pz - 0.5f;
    int cx = int(floor(gx));
    int cz = int(floor(gz));
    float fx = gx - float(cx);
    float fz = gz - float(cz);
    float wx = fx * fx * (3.0f - 2.0f * fx);
    float wz = fz * fz * (3.0f - 2.0f * fz);

    GEErosionWave outWave;
    outWave.Cos = 0.0f;
    outWave.Sin = 0.0f;
    for (int dz = 0; dz <= 1; ++dz)
    {
        for (int dx = 0; dx <= 1; ++dx)
        {
            int cellX = int(uint(coordinate.BaseCellX) + uint(cx + dx));
            int cellZ = int(uint(coordinate.BaseCellZ) + uint(cz + dz));
            uint h = GE_GradHash(cellX, cellZ, seed);
            float pivotX = float(cx + dx) + 0.5f + GE_ErosionJitterFromHash(h) * GE_EROSION_CELL_JITTER;
            float pivotZ = float(cz + dz) + 0.5f +
                           GE_ErosionJitterFromHash(h * 2654435761u) * GE_EROSION_CELL_JITTER;
            float phase = GE_EROSION_TWO_PI * ((px - pivotX) * axisX + (pz - pivotZ) * axisZ);
            float w = (dx != 0 ? wx : 1.0f - wx) * (dz != 0 ? wz : 1.0f - wz);
            outWave.Cos += w * cos(phase);
            outWave.Sin += w * sin(phase);
        }
    }
    return outWave;
}

GEErosionWave GE_ErosionPartialNormalize(GEErosionWave wave)
{
    float mag = sqrt(wave.Cos * wave.Cos + wave.Sin * wave.Sin);
    if (mag <= GE_EROSION_MIN_STRIPE_MAGNITUDE)
        return wave;
    float target = min(mag * GE_EROSION_GULLY_NORMALIZE_GAIN, 1.0f);
    float scale = target / mag;
    wave.Cos *= scale;
    wave.Sin *= scale;
    return wave;
}

GEErosionSample GE_ApplyErosionOctaves(float baseValue, float centeredAltitude,
                                       float baseGradX, float baseGradZ,
                                       float envelope, float baseFrequency, uint seed,
                                       float anchorX, float anchorZ, float x, float z,
                                       float minResolvedCellMeters, GEErosionParams params)
{
    GEErosionSample result;
    result.Height = baseValue;
    result.Ridge = 0.5f;
    if (params.Strength <= 0.0f || params.Octaves == 0u || baseFrequency <= 0.0f || envelope <= 0.0f)
        return result;

    float altitude = clamp(centeredAltitude, -1.0f, 1.0f);
    float altitudeFade = 1.0f - clamp(params.Fade, 0.0f, 1.0f) * abs(altitude);

    float slopeNorm = 1.0f / (envelope * baseFrequency * GE_EROSION_SLOPE_REFERENCE);
    float slope = sqrt(baseGradX * baseGradX + baseGradZ * baseGradZ) * slopeNorm;
    float slopeMask = GE_ErosionEaseOut(slope);

    float detail = params.Detail > 0.0f ? params.Detail : 1.0f;
    float rounding = clamp(params.EdgeRounding, 0.0f, 1.0f);

    float flowGX = baseGradX;
    float flowGZ = baseGradZ;
    float combiMask = slopeMask * altitudeFade;
    float eFreq = baseFrequency * (params.Frequency > 0.0f ? params.Frequency : 1.0f);
    float eAmp = envelope * GE_EROSION_AMPLITUDE_SCALE;
    float total = 0.0f;
    float ridgeSum = 0.0f;
    float ridgeWeightSum = 0.0f;

    uint erosionOctaves = min(params.Octaves, GE_NOISE_MAX_OCTAVES);
    for (uint i = 0u; i < erosionOctaves; ++i)
    {
        if (minResolvedCellMeters > 0.0f && eFreq * minResolvedCellMeters > 1.0f)
            break;

        float len = sqrt(flowGX * flowGX + flowGZ * flowGZ);
        float axisX = 1.0f;
        float axisZ = 0.0f;
        if (len > GE_EROSION_MIN_GRADIENT_LENGTH)
        {
            axisX = -flowGZ / len;
            axisZ = flowGX / len;
        }

        GEErosionWave wave = GE_ErosionBlendedStripes(
            GE_NoiseLatticeCoordinate(anchorX, anchorZ, x, z, eFreq), axisX, axisZ,
            seed + i * GE_EROSION_OCTAVE_SEED_STRIDE);
        wave = GE_ErosionPartialNormalize(wave);

        float octaveContribution = eAmp * wave.Cos * combiMask;
        total += octaveContribution;
        ridgeSum += octaveContribution;
        ridgeWeightSum += eAmp;

        float softWidth = 0.12f + 0.38f * rounding;
        float straight = wave.Sin / sqrt(wave.Sin * wave.Sin + softWidth * softWidth);
        float slopeTerm = straight * (1.0f - rounding) + wave.Sin * rounding;
        float gullyGrad = -GE_EROSION_TWO_PI * eFreq * eAmp * combiMask *
                          params.GullyWeight * slopeTerm;
        flowGX += gullyGrad * axisX;
        flowGZ += gullyGrad * axisZ;

        combiMask = GE_ErosionPowInv(combiMask, detail) * slopeMask * altitudeFade;
        eAmp *= GE_EROSION_PERSISTENCE;
        eFreq *= GE_EROSION_LACUNARITY;
    }

    result.Height = baseValue + params.Strength * total;
    result.Ridge = ridgeWeightSum > 0.0f
        ? clamp(0.5f + 0.5f * (ridgeSum / ridgeWeightSum) * min(params.Strength, 1.5f), 0.0f, 1.0f)
        : 0.5f;
    return result;
}

GEErosionSample GE_ErodedFBMNoise2DWithRidge(float anchorX, float anchorZ, float x, float z,
                                             float frequency, float amplitude, uint octaves, uint seed,
                                             float lacunarity, float persistence, GEErosionParams params)
{
    GENoiseSample base = GE_FBMNoise2DWithDerivatives(
        anchorX, anchorZ, x, z, frequency, amplitude, octaves, seed, lacunarity, persistence);
    GEErosionSample fallback;
    fallback.Height = base.Value;
    fallback.Ridge = 0.5f;
    if (params.Strength <= 0.0f || params.Octaves == 0u || frequency <= 0.0f)
        return fallback;

    float envelope = 0.0f;
    float amp = amplitude;
    uint count = min(octaves, GE_NOISE_MAX_OCTAVES);
    for (uint i = 0u; i < count; ++i)
    {
        envelope += abs(amp);
        amp *= persistence;
    }
    if (envelope <= 0.0f)
        return fallback;

    float altitude = clamp(base.Value / envelope, -1.0f, 1.0f);
    return GE_ApplyErosionOctaves(base.Value, altitude, base.DValueDX, base.DValueDZ,
                                  envelope, frequency, seed, anchorX, anchorZ, x, z, 0.0f, params);
}

// fBM with the erosion filter applied, mirroring TerrainECS::Erosion::ErodedFBMNoise2D.
float GE_ErodedFBMNoise2D(float anchorX, float anchorZ, float x, float z,
                          float frequency, float amplitude, uint octaves, uint seed,
                          float lacunarity, float persistence, GEErosionParams params)
{
    return GE_ErodedFBMNoise2DWithRidge(anchorX, anchorZ, x, z, frequency, amplitude,
                                         octaves, seed, lacunarity, persistence, params).Height;
}

// Mirror of Heightfield.cpp NoiseHash / SmoothNoise with exact analytic derivatives.
float GE_ErosionBaseNoiseHash(int x, int z, uint seed)
{
    uint h = uint(x) * 374761393u + uint(z) * 668265263u + seed * 1274126177u;
    h = (h ^ (h >> 13u)) * 1274126177u;
    h = h ^ (h >> 16u);
    return float(h & 0x7FFFFFFFu) / float(0x7FFFFFFF);
}

GENoiseSample GE_ErosionBaseSmoothNoiseWithDerivatives(GENoiseLatticeCoordinate c, uint seed)
{
    GENoiseLatticeAxis axisX = GE_LocateLatticeAxis(c.BaseCellX, c.OffsetX);
    GENoiseLatticeAxis axisZ = GE_LocateLatticeAxis(c.BaseCellZ, c.OffsetZ);
    int ix = axisX.Cell;
    int iz = axisZ.Cell;
    int ix1 = int(uint(ix) + 1u);
    int iz1 = int(uint(iz) + 1u);
    float fx = axisX.Fraction;
    float fz = axisZ.Fraction;

    float sx = fx * fx * (3.0f - 2.0f * fx);
    float sz = fz * fz * (3.0f - 2.0f * fz);
    float dsx = 6.0f * fx * (1.0f - fx);
    float dsz = 6.0f * fz * (1.0f - fz);

    float n00 = GE_ErosionBaseNoiseHash(ix,  iz,  seed);
    float n10 = GE_ErosionBaseNoiseHash(ix1, iz,  seed);
    float n01 = GE_ErosionBaseNoiseHash(ix,  iz1, seed);
    float n11 = GE_ErosionBaseNoiseHash(ix1, iz1, seed);

    float nx0 = n00 + sx * (n10 - n00);
    float nx1 = n01 + sx * (n11 - n01);
    float dnx0 = dsx * (n10 - n00);
    float dnx1 = dsx * (n11 - n01);

    GENoiseSample outSample;
    outSample.Value = nx0 + sz * (nx1 - nx0);
    outSample.DValueDX = dnx0 + sz * (dnx1 - dnx0);
    outSample.DValueDZ = dsz * (nx1 - nx0);
    return outSample;
}

GENoiseSample GE_BaseFillWithDerivatives(float anchorX, float anchorZ, float wx, float wz,
                                         float freq0, float gain, uint octaves, uint seed,
                                         float amplitude, float minResolvedCellMeters,
                                         float maxGradFreq)
{
    uint largeOctaves = octaves > GE_BASE_DETAIL_OCTAVES ? octaves - GE_BASE_DETAIL_OCTAVES : 0u;
    float amp = 1.0f;
    for (uint o = 0u; o < largeOctaves; ++o)
        amp *= GE_BASE_LARGE_OCTAVE_GROWTH;

    float value = 0.0f;
    float gradX = 0.0f;
    float gradZ = 0.0f;
    float freq = freq0;
    float detailTotal = 0.0f;

    for (uint o = 0u; o < octaves; ++o)
    {
        if (o == largeOctaves)
            amp = 1.0f;
        if (freq * minResolvedCellMeters > 1.0f)
        {
            value += 0.5f * amp;
        }
        else
        {
            GENoiseSample s = GE_ErosionBaseSmoothNoiseWithDerivatives(
                GE_NoiseLatticeCoordinate(anchorX, anchorZ, wx, wz, freq), seed + o);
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
            amp /= GE_BASE_LARGE_OCTAVE_GROWTH;
            continue;
        }
        detailTotal += amp;
        amp *= gain;
    }

    GENoiseSample outSample;
    if (detailTotal <= 0.0f)
    {
        outSample.Value = 0.0f;
        outSample.DValueDX = 0.0f;
        outSample.DValueDZ = 0.0f;
        return outSample;
    }
    float scale = amplitude / detailTotal;
    outSample.Value = value * scale;
    outSample.DValueDX = gradX * scale;
    outSample.DValueDZ = gradZ * scale;
    return outSample;
}

GEErosionSample GE_ErodedBaseNoise2DWithRidge(float anchorX, float anchorZ, float wx, float wz,
                                              float freq0, float gain, uint octaves, uint seed,
                                              float amplitude, float minResolvedCellMeters,
                                              GEErosionParams params)
{
    GEErosionSample fallback;
    fallback.Ridge = 0.5f;
    if (params.Strength <= 0.0f || params.Octaves == 0u || freq0 <= 0.0f)
    {
        GENoiseSample base = GE_BaseFillWithDerivatives(
            anchorX, anchorZ, wx, wz, freq0, gain, octaves, seed, amplitude, minResolvedCellMeters, 0.0f);
        fallback.Height = base.Value;
        return fallback;
    }

    uint largeOctaves = octaves > GE_BASE_DETAIL_OCTAVES ? octaves - GE_BASE_DETAIL_OCTAVES : 0u;
    float detailFreq = freq0;
    for (uint k = 0u; k < largeOctaves; ++k)
        detailFreq *= 2.0f;

    float freqRatio = max(params.Frequency > 0.0f ? params.Frequency : 1.0f, 1.0f);
    float erosionStartFreq = detailFreq * freqRatio;
    float maxGradFreq = max(detailFreq, erosionStartFreq * 0.5f);

    GENoiseSample base = GE_BaseFillWithDerivatives(
        anchorX, anchorZ, wx, wz, freq0, gain, octaves, seed, amplitude, minResolvedCellMeters, maxGradFreq);
    fallback.Height = base.Value;

    float dAmp = 1.0f;
    float detailTotal = 0.0f;
    for (uint j = largeOctaves; j < octaves; ++j)
    {
        detailTotal += dAmp;
        dAmp *= gain;
    }
    float lAmp = 1.0f;
    float largeTotal = 0.0f;
    for (uint k = 0u; k < largeOctaves; ++k)
    {
        lAmp *= GE_BASE_LARGE_OCTAVE_GROWTH;
        largeTotal += lAmp;
    }
    if (detailTotal <= 0.0f)
        return fallback;
    float bandTop = (detailTotal + largeTotal) / detailTotal * amplitude;
    float halfBand = 0.5f * bandTop;
    if (halfBand <= 0.0f)
        return fallback;

    float centeredAltitude = clamp((base.Value - halfBand) / halfBand, -1.0f, 1.0f);
    float erosionEnvelope = halfBand / freqRatio;
    GEErosionParams scaledParams = params;
    scaledParams.Frequency = 1.0f;

    return GE_ApplyErosionOctaves(base.Value, centeredAltitude, base.DValueDX, base.DValueDZ,
                                  erosionEnvelope, erosionStartFreq, seed, anchorX, anchorZ, wx, wz,
                                  minResolvedCellMeters, scaledParams);
}

float GE_ErodedBaseNoise2D(float anchorX, float anchorZ, float wx, float wz,
                           float freq0, float gain, uint octaves, uint seed,
                           float amplitude, float minResolvedCellMeters,
                           GEErosionParams params)
{
    return GE_ErodedBaseNoise2DWithRidge(anchorX, anchorZ, wx, wz, freq0, gain, octaves,
                                         seed, amplitude, minResolvedCellMeters, params).Height;
}
// GE_EROSION_FILTER_END

#endif
