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

// fBM with the erosion filter applied, mirroring TerrainECS::Erosion::ErodedFBMNoise2D.
float GE_ErodedFBMNoise2D(float anchorX, float anchorZ, float x, float z,
                          float frequency, float amplitude, uint octaves, uint seed,
                          float lacunarity, float persistence, GEErosionParams params)
{
    GENoiseSample base = GE_FBMNoise2DWithDerivatives(
        anchorX, anchorZ, x, z, frequency, amplitude, octaves, seed, lacunarity, persistence);
    if (params.Strength <= 0.0f || params.Octaves == 0u || frequency <= 0.0f)
        return base.Value;

    float envelope = 0.0f;
    float amp = amplitude;
    uint count = min(octaves, GE_NOISE_MAX_OCTAVES);
    for (uint i = 0u; i < count; ++i)
    {
        envelope += abs(amp);
        amp *= persistence;
    }
    if (envelope <= 0.0f)
        return base.Value;

    float altitude = clamp(base.Value / envelope, -1.0f, 1.0f);
    float altitudeFade = 1.0f - clamp(params.Fade, 0.0f, 1.0f) * abs(altitude);

    float slopeNorm = 1.0f / (envelope * frequency * GE_EROSION_SLOPE_REFERENCE);
    float slope = sqrt(base.DValueDX * base.DValueDX + base.DValueDZ * base.DValueDZ) * slopeNorm;
    float slopeMask = GE_ErosionEaseOut(slope);

    float detail = params.Detail > 0.0f ? params.Detail : 1.0f;
    float rounding = clamp(params.EdgeRounding, 0.0f, 1.0f);

    float flowGX = base.DValueDX;
    float flowGZ = base.DValueDZ;
    float combiMask = slopeMask * altitudeFade;
    float eFreq = frequency * (params.Frequency > 0.0f ? params.Frequency : 1.0f);
    float eAmp = envelope * GE_EROSION_AMPLITUDE_SCALE;
    float total = 0.0f;

    uint erosionOctaves = min(params.Octaves, GE_NOISE_MAX_OCTAVES);
    for (uint i = 0u; i < erosionOctaves; ++i)
    {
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

        total += eAmp * wave.Cos * combiMask;

        float straight = wave.Sin < 0.0f ? -1.0f : 1.0f;
        float slopeTerm = straight * (1.0f - rounding) + wave.Sin * rounding;
        float gullyGrad = -GE_EROSION_TWO_PI * eFreq * eAmp * combiMask *
                          params.GullyWeight * slopeTerm;
        flowGX += gullyGrad * axisX;
        flowGZ += gullyGrad * axisZ;

        combiMask = GE_ErosionPowInv(combiMask, detail) * slopeMask * altitudeFade;
        eAmp *= GE_EROSION_PERSISTENCE;
        eFreq *= GE_EROSION_LACUNARITY;
    }

    return base.Value + params.Strength * total;
}
// GE_EROSION_FILTER_END

#endif
