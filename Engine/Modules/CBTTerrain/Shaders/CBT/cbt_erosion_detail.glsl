// SPDX-License-Identifier: MPL-2.0
//
// Per-pixel analytic erosion micro-detail filter, from the technique
// "Fast and Gorgeous Erosion Filter" by Rune Skovbo Johansen
// (https://blog.runevision.com/2026/03/fast-and-gorgeous-erosion-filter.html),
// lineage Clay John 2018 / Felix Westin 2023 / Johansen 2026.
// Adapted here as a pure-ALU GLSL fragment detail filter over the terrain's
// macro surface normal, producing Nyquist-anti-aliased dendritic branching
// gullies, sharp ridge crests, and gully cavity signals.
// Modifications are listed in ThirdParty/RunevisionErosionFilter/UPSTREAM.md.
//
// MPL v2 covers this file, ErosionFilter.h, and ErosionFilter.cpp and nothing
// else — every modification to the technique stays inside those files.

#ifndef GE_CBT_EROSION_DETAIL_GLSL
#define GE_CBT_EROSION_DETAIL_GLSL

const float kCBTErosionNormalizeGain = 1.75;
const float kCBTErosionLacunarity = 2.0;
const uint kCBTErosionOctaveSeedStride = 131u;
const int kCBTErosionOctaves = 5;
const float kCBTErosionBaseCellMeters = 14.0;
const float kCBTErosionNyquistStart = 0.70;
const float kCBTErosionNyquistEnd = 0.26;

// Pure-FMA cos/sin on cycle count (max error < 0.0012 vs libm cos/sin),
// avoiding SFU transcendentals inside the per-octave cell loop.
vec2 CBT_ErosionFastCosSinCycles(float cycles)
{
    float fc = fract(cycles);
    float fs = fract(cycles - 0.25);
    float cx = 2.0 * abs(2.0 * fc - 1.0) - 1.0;
    float sx = 2.0 * abs(2.0 * fs - 1.0) - 1.0;
    float cx2 = cx * cx;
    float sx2 = sx * sx;
    return vec2(cx * (1.5707963 - cx2 * (0.6459641 - cx2 * 0.0796926)),
                sx * (1.5707963 - sx2 * (0.6459641 - sx2 * 0.0796926)));
}

const float kCBTErosionCellJitter = 0.56;

// Bitwise integer lattice hash (no sin() precision artifacts). Wraps cell
// coordinates as uvec2 before mixing so behavior is uniform across world coords.
uint CBT_ErosionHashU32(ivec2 cell, uint seed)
{
    uvec2 c = uvec2(cell);
    uint h = c.x * 0x27d4eb2du ^ c.y * 0x165667b1u ^ seed * 0x9e3779b9u;
    h ^= h >> 15u;
    h *= 0x85ebca6bu;
    h ^= h >> 13u;
    h *= 0xc2b2ae35u;
    h ^= h >> 16u;
    return h;
}

float CBT_ErosionHash01(uint h)
{
    return float(h & 0xFFFFFFu) * (1.0 / 16777216.0);
}

float CBT_ErosionJitter(uint h)
{
    return CBT_ErosionHash01(h) - 0.5;
}

// Evaluates the gradient-aligned stripe wave blended across the 4 neighboring
// cells with jittered pivots sharing a single wave axis (matching ErosionFilter.cpp)
// so gullies form crisp, straight radial dendritic feather-ribs instead of swirls.
vec2 CBT_ErosionBlendedStripes(vec2 p, vec2 axis, uint seed)
{
    vec2 g = p - 0.5;
    vec2 cellF = floor(g);
    ivec2 baseCell = ivec2(cellF);
    vec2 f = g - cellF;
    vec2 wAxis = f * f * (3.0 - 2.0 * f);

    vec2 acc = vec2(0.0);
    for (int dz = 0; dz <= 1; ++dz)
    {
        float wz = (dz != 0) ? wAxis.y : (1.0 - wAxis.y);
        for (int dx = 0; dx <= 1; ++dx)
        {
            float wx = (dx != 0) ? wAxis.x : (1.0 - wAxis.x);
            ivec2 cell = baseCell + ivec2(dx, dz);
            uint h = CBT_ErosionHashU32(cell, seed);
            vec2 pivot = vec2(cell) + 0.5 +
                         vec2(CBT_ErosionJitter(h),
                              CBT_ErosionJitter(h * 2654435761u)) * kCBTErosionCellJitter;
            float cycles = dot(p - pivot, axis);
            acc += (wx * wz) * CBT_ErosionFastCosSinCycles(cycles);
        }
    }
    return acc;
}

// Upstream partial normalization: scales weak cancellations gently instead of
// amplifying near-zero interference into spikes.
vec2 CBT_ErosionPartialNormalize(vec2 cs)
{
    float magSq = dot(cs, cs);
    if (magSq <= 1e-12)
        return vec2(0.0);
    float invMag = inversesqrt(magSq);
    return cs * min(kCBTErosionNormalizeGain, invMag);
}

// Returns vec4(gradX, gradZ, ridgeProfile, gullyCavity) in world-space slope units.
//   gradX, gradZ : analytic micro-height derivative (dH/dx, dH/dz) to subtract from normalWS.xz
//   ridgeProfile : signed crest/trough signal in [-1, 1] (+ = sharp ridge, - = wide valley)
//   gullyCavity  : wide concave crease occlusion in [0, 1]
// Pure ALU, zero textures/samplers/implicit derivatives (WebGPU/WGSL-safe).
vec4 CBT_EvaluateErosionDetail(vec2 worldXZ, vec3 macroNormalWS, float pixelFootprintWS)
{
    if (pixelFootprintWS >= kCBTErosionBaseCellMeters * kCBTErosionNyquistStart)
        return vec4(0.0);

    vec2 flowG = -macroNormalWS.xz / max(macroNormalWS.y, 0.2);
    float slopeMagSq = dot(flowG, flowG);
    float slopeMag = sqrt(slopeMagSq);
    // Fade out 2D planar-XZ detail on sheer >60 deg cliffs so stripes never stretch vertically.
    float cliffFade = smoothstep(0.22, 0.52, macroNormalWS.y);
    float slopeMask = smoothstep(0.04, 0.20, slopeMag) * cliffFade;
    if (slopeMask <= 0.0001)
        return vec4(0.0);

    vec2 baseDir = flowG * inversesqrt(max(slopeMagSq, 1e-12));
    vec2 flowDir = baseDir;

    float cellMeters = kCBTErosionBaseCellMeters;
    float eSlope = 0.72;
    float ampWeight = 0.62;
    float weightSum = 0.0;
    float combiMask = slopeMask;

    vec2 totalGrad = vec2(0.0);
    float ridgeAcc = 0.0;
    float gullyAcc = 0.0;

    // Asymmetric sharp-ridge / wide concave-valley branching parameters with proportional
    // deflection (~30-36 deg per octave) to prevent 160-deg whip-pinching across crests.
    const float kEdgeRounding = 0.25;
    const float kBranchFeedback = 0.62;

    for (int i = 0; i < kCBTErosionOctaves; ++i)
    {
        float nyquist = smoothstep(cellMeters * kCBTErosionNyquistStart,
                                   cellMeters * kCBTErosionNyquistEnd, pixelFootprintWS);
        if (nyquist <= 0.001)
            break;

        float eFreq = 1.0 / cellMeters;
        vec2 axis = vec2(-flowDir.y, flowDir.x);

        float octMask = combiMask * nyquist;
        vec2 cs = CBT_ErosionPartialNormalize(
            CBT_ErosionBlendedStripes(worldXZ * eFreq, axis, 917u + uint(i) * kCBTErosionOctaveSeedStride));

        // Zero-attenuation sharp-ridge / wide-valley curve: 1.70x crest slope, 0.30x concave floor.
        float ridge = cs.x + 0.35 * (cs.x * cs.x - 0.5);
        float dRidgeDPhase = -(1.0 + 0.70 * cs.x) * cs.y;
        totalGrad += (eSlope * octMask * dRidgeDPhase) * axis;

        ridgeAcc += clamp(ridge, -1.0, 1.0) * ampWeight * octMask;
        float t = clamp(0.5 + 0.5 * cs.x, 0.0, 1.0);
        float u = max(1.0 - t, 0.0);
        float crease = u * mix(1.0, sqrt(u), 0.70);
        gullyAcc += crease * ampWeight * octMask;
        weightSum += ampWeight;

        // Smooth non-pinching downhill feedback turns tributaries cleanly into coarse valleys.
        float straight = cs.y / sqrt(cs.y * cs.y + 0.22);
        float slopeTerm = mix(straight, cs.y, kEdgeRounding);
        flowDir = normalize(flowDir + (kBranchFeedback * octMask * slopeTerm) * axis);

        // Confine finer octaves onto steeper eroded faces via upstream PowInv (kDetailPow = 0.62).
        float invCombi = 1.0 - clamp(combiMask, 0.0, 1.0);
        combiMask = (1.0 - mix(sqrt(invCombi), invCombi, 0.24)) * slopeMask;
        cellMeters *= (1.0 / kCBTErosionLacunarity);
        eSlope *= 0.88;
        ampWeight *= 0.78;
    }

    float gLenSq = dot(totalGrad, totalGrad);
    if (gLenSq > 3.4225)
        totalGrad *= (1.85 * inversesqrt(gLenSq));

    float invW = weightSum > 1e-4 ? (1.0 / weightSum) : 0.0;
    return vec4(totalGrad,
                clamp(ridgeAcc * invW * 1.8, -1.0, 1.0),
                clamp(gullyAcc * invW * 1.6, 0.0, 1.0));
}

#endif // GE_CBT_EROSION_DETAIL_GLSL
