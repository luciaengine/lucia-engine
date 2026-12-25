// Clean-room spatially stable, screen-density-locked distant grass surface shader.
// Extends meadow detail seamlessly from GrassRange to the horizon using world-anchored,
// integer-hashed value noise whose octave scale clamps to a minimum screen-pixel feature size
// so distant slopes stay crisp without camera-rotation swimming or sub-pixel shimmer.
//
// Pure ALU: zero extra texture samplers or storage buffers, so both Full and Compat profiles
// evaluate the exact same meadow color, normal perturbation, wind wave, and backlit sheen.
//
// The shared math block carries `f` suffixes on float literals and uses component-wise access
// (no swizzles) so ExtractShaderBlock.cmake lifts it verbatim into CBTTerrainTests (GlslShim.h).
#ifndef GE_TERRAIN_DISTANT_GRASS_GLSL
#define GE_TERRAIN_DISTANT_GRASS_GLSL

#include "Includes/integer_hash.glsl"

// GE_SHARED_DISTANT_GRASS_BEGIN
// Strict minimum feature size in screen pixels to prevent sub-pixel crawling/shimmering.
const float kDistantGrassMinPixels = 1.75f;
// Finest world-space tuft grain cell (meters) at the near edge of the distant band.
const float kDistantGrassBaseCellMeters = 0.14f;
// Mild view-aligned stretch so grazing hillsides read as fine sweeping grass strokes.
const float kDistantGrassAlongViewScale = 0.38f;

struct DistantGrassField
{
    float BladeTip;   // [0..1] fine root-to-tip tuft signal
    float Clump;      // [0..1] macro patch/clump variation
    vec2 GradXZ;      // world-space horizontal slope gradient of BladeTip
    float DetailFade; // [0..1] normal-perturbation strength roll-off at extreme horizons
};

float DistantGrassHashCell(ivec2 cell, uint seed)
{
    uint h = GE_HashU32(uint(cell.x) ^ (seed * 0x85EBCA6Bu));
    return GE_HashUnit(h ^ (uint(cell.y) * 0x9E3779B9u));
}

// Quintic C2 value noise + analytic partial derivatives: (value, dValue/dx, dValue/dy).
// Integer-hashed on integer lattice coords so precision never degrades far from origin.
vec3 DistantGrassValueNoiseGrad(vec2 p, uint seed)
{
    vec2 iF = floor(p);
    ivec2 cell = ivec2(iF);
    vec2 f = p - iF;

    float ux = f.x * f.x * f.x * (f.x * (f.x * 6.0f - 15.0f) + 10.0f);
    float uy = f.y * f.y * f.y * (f.y * (f.y * 6.0f - 15.0f) + 10.0f);
    float dux = 30.0f * f.x * f.x * (f.x * (f.x - 2.0f) + 1.0f);
    float duy = 30.0f * f.y * f.y * (f.y * (f.y - 2.0f) + 1.0f);

    float a = DistantGrassHashCell(cell, seed);
    float b = DistantGrassHashCell(cell + ivec2(1, 0), seed);
    float c = DistantGrassHashCell(cell + ivec2(0, 1), seed);
    float d = DistantGrassHashCell(cell + ivec2(1, 1), seed);

    float k0 = a;
    float k1 = b - a;
    float k2 = c - a;
    float k3 = a - b - c + d;

    float val = k0 + k1 * ux + k2 * uy + k3 * ux * uy;
    float dvdx = (k1 + k3 * uy) * dux;
    float dvdy = (k2 + k3 * ux) * duy;
    return vec3(val, dvdx, dvdy);
}

struct DistantGrassOctave
{
    float Scale0;
    float BaseCell;
    float OctBlend;
    float ClampedScale;
};

// Computes the clamped screen-density-locked octave base scale (always >= kDistantGrassMinPixels
// per cell at `pixelFootprintWS` meters per pixel, never finer than `baseCell`).
DistantGrassOctave DistantGrassSelectOctave(float pixelFootprintWS, float bladeWidth)
{
    float baseCell = max(kDistantGrassBaseCellMeters, bladeWidth * 5.0f);
    float clampedScale = max(baseCell, max(pixelFootprintWS, 1e-4f) * kDistantGrassMinPixels);
    float oct = max(log2(clampedScale / baseCell), 0.0f);
    DistantGrassOctave result;
    result.Scale0 = baseCell * exp2(floor(oct));
    result.BaseCell = baseCell;
    result.OctBlend = smoothstep(0.0f, 1.0f, fract(oct));
    result.ClampedScale = clampedScale;
    return result;
}

// Evaluates world-anchored, screen-density-locked meadow grain and macro clumps at `worldXZ`.
DistantGrassField DistantGrassSampleField(vec2 worldXZ, vec2 viewHorizDir, float pixelFootprintWS, float bladeWidth)
{
    DistantGrassOctave octave = DistantGrassSelectOctave(pixelFootprintWS, bladeWidth);
    float baseCell = octave.BaseCell;
    float octBlend = octave.OctBlend;
    float scale0 = octave.Scale0;
    float scale1 = scale0 * 2.0f;

    float vhLen = length(viewHorizDir);
    vec2 viewFwd = (vhLen > 1e-4f) ? (viewHorizDir / vhLen) : vec2(0.0f, 1.0f);
    vec2 viewRight = vec2(-viewFwd.y, viewFwd.x);

    // Project onto view-aligned axes with mild stretch along the sightline so grazing
    // slopes read as sweeping fine blades instead of uniform blobs.
    float projX = dot(worldXZ, viewRight);
    float projY = dot(worldXZ, viewFwd) * kDistantGrassAlongViewScale;

    // Rotate the secondary fine octave by ~37 deg so grid axes never reinforce across octaves.
    const float kCos37 = 0.7986355f;
    const float kSin37 = 0.6018150f;
    vec2 rotP = vec2(projX * kCos37 - projY * kSin37, projX * kSin37 + projY * kCos37);

    float inv0 = 1.0f / scale0;
    float inv1 = 1.0f / scale1;

    // Subtle seed-matched domain warp breaks up any residual axis-aligned grain while remaining
    // exact C0/C1 continuous across power-of-2 octave boundaries.
    float warpInv0 = inv0 * 0.35f;
    float warpInv1 = inv1 * 0.35f;
    vec3 wx0 = DistantGrassValueNoiseGrad(vec2(projX * warpInv0 + 3.1f, projY * warpInv0 - 8.4f), 73u);
    vec3 wx1 = DistantGrassValueNoiseGrad(vec2(projX * warpInv1 + 3.1f, projY * warpInv1 - 8.4f), 73u);
    vec3 wy0 = DistantGrassValueNoiseGrad(vec2(projX * warpInv0 - 12.7f, projY * warpInv0 + 5.9f), 83u);
    vec3 wy1 = DistantGrassValueNoiseGrad(vec2(projX * warpInv1 - 12.7f, projY * warpInv1 + 5.9f), 83u);
    float warpX = (mix(wx0.x, wx1.x, octBlend) - 0.5f) * 0.35f;
    float warpY = (mix(wy0.x, wy1.x, octBlend) - 0.5f) * 0.35f;

    // Both octaves MUST share the same seed per layer so crossing scale0 -> 2*scale0
    // is exact C0/C1 continuous with zero ring pop at power-of-2 distance boundaries.
    vec3 n0 = DistantGrassValueNoiseGrad(vec2(projX * inv0 + warpX, projY * inv0 + warpY), 11u);
    vec3 n1 = DistantGrassValueNoiseGrad(vec2(projX * inv1 + warpX, projY * inv1 + warpY), 11u);
    float primary = mix(n0.x, n1.x, octBlend);
    vec2 gradLocal = mix(vec2(n0.y * inv0, n0.z * inv0 * kDistantGrassAlongViewScale),
                         vec2(n1.y * inv1, n1.z * inv1 * kDistantGrassAlongViewScale), octBlend);

    vec3 r0 = DistantGrassValueNoiseGrad(vec2(rotP.x * inv0 + 19.3f + warpY, rotP.y * inv0 - 7.1f + warpX), 29u);
    vec3 r1 = DistantGrassValueNoiseGrad(vec2(rotP.x * inv1 + 19.3f + warpY, rotP.y * inv1 - 7.1f + warpX), 29u);
    float ridge = mix(r0.x, r1.x, octBlend);

    // Rotate secondary gradient back to view-aligned frame.
    vec2 rGrad0 = vec2(r0.y * inv0, r0.z * inv0);
    vec2 rGrad1 = vec2(r1.y * inv1, r1.z * inv1);
    vec2 rGradRot = mix(rGrad0, rGrad1, octBlend);
    vec2 rGradLocal = vec2(rGradRot.x * kCos37 + rGradRot.y * kSin37,
                           (-rGradRot.x * kSin37 + rGradRot.y * kCos37) * kDistantGrassAlongViewScale);

    // Subtle macro meadow variation at fixed world frequencies so rolling hillsides never break
    // into coarse low-frequency spots as pixelFootprintWS grows toward the horizon.
    vec3 m0 = DistantGrassValueNoiseGrad(vec2(worldXZ.x * 0.028f + 4.7f, worldXZ.y * 0.028f - 11.9f), 53u);
    vec3 m1 = DistantGrassValueNoiseGrad(vec2(worldXZ.x * 0.009f - 9.3f, worldXZ.y * 0.009f + 6.4f), 61u);
    float clump = clamp(m0.x * 0.55f + m1.x * 0.45f, 0.0f, 1.0f);

    float continuousRatio = octave.ClampedScale / baseCell;
    float macroFade = 1.0f - smoothstep(1.25f, 5.5f, continuousRatio);

    float rawBlade = primary * 0.62f + ridge * 0.38f;
    float crispTip = smoothstep(0.14f, 0.88f, rawBlade);
    // Prefilter energy conservation: as a pixel integrates more blades with distance, shrink
    // high-contrast tuft variance smoothly toward the canopy mean so far hills read as velvety
    // grass rather than enlarged polka dots.
    float bladeContrast = mix(0.20f, 1.0f, macroFade);
    float bladeTip = clamp(mix(0.66f, crispTip, bladeContrast) * mix(0.92f, 1.08f, clump), 0.0f, 1.0f);

    vec2 combinedLocalGrad = gradLocal * 0.62f + rGradLocal * 0.38f;
    // Transform local gradient back to world XZ.
    vec2 gradXZ = vec2(viewRight.x * combinedLocalGrad.x + viewFwd.x * combinedLocalGrad.y,
                       viewRight.y * combinedLocalGrad.x + viewFwd.y * combinedLocalGrad.y);

    float detailFade = macroFade;

    DistantGrassField field;
    field.BladeTip = bladeTip;
    field.Clump = clump;
    field.GradXZ = gradXZ;
    field.DetailFade = detailFade;
    return field;
}

// Seamless transition weight from real 3D grass / mid-range lawn impostor to horizon distant grass.
// Jitters the band organically by macro clump noise and stays 1.0 all the way to the horizon.
float DistantGrassHandoffWeight(float distanceToCamera, float grassRange, float bladeHeight, float clumpHash)
{
    if (grassRange <= 0.0f)
        return 0.0f;
    float h = clamp(bladeHeight, 0.1f, 2.0f);
    float startBase = max(grassRange * 0.36f, min(max(10.0f, 14.0f * h), grassRange * 0.62f));
    float endBase = max(grassRange * 0.82f, startBase + 6.0f);
    float jitter = (clamp(clumpHash, 0.0f, 1.0f) - 0.5f) * (grassRange * 0.16f);
    float s = max(startBase + jitter, 0.0f);
    float e = max(endBase + jitter, s + 1.0f);
    return smoothstep(s, e, distanceToCamera);
}

// Smooth wind gust wave matching grass_wind.glsl direction/speed/seed conventions.
// Returns neutral 0.5 when windStrength <= 0 so static scenes never shimmer.
float DistantGrassWindGust(vec2 worldXZ, float windDirRad, float gustSpeed, float gustScale,
                           float windStrength, float windSeed, float timeSeconds)
{
    if (windStrength <= 0.0f)
        return 0.5f;
    float scale = max(gustScale, 0.0001f);
    vec2 dir = vec2(cos(windDirRad), sin(windDirRad));
    vec2 flow = dir * (timeSeconds * gustSpeed);
    vec2 seedOff = vec2(windSeed * 31.7f, windSeed * -17.3f);
    vec2 p0 = (worldXZ * scale) - flow + seedOff;
    vec2 p1 = vec2(p0.x * 2.13f - p0.y * 0.71f + 13.7f, p0.x * 0.71f + p0.y * 2.13f - 5.3f);
    float broad = DistantGrassValueNoiseGrad(p0, 97u).x;
    float detail = DistantGrassValueNoiseGrad(p1, 101u).x;
    return clamp(broad * 0.72f + detail * 0.28f, 0.0f, 1.0f);
}

// Shadow-safe forward-scattering factor for sunlit grass tips looking toward a low sun.
float DistantGrassBacklightFactor(vec3 viewDirWS, vec3 sunDirWS, float translucency)
{
    float t = clamp(translucency, 0.0f, 1.0f);
    if (t <= 0.0f)
        return 0.0f;
    float sunAbove = smoothstep(-0.04f, 0.20f, sunDirWS.y);
    float forwardAlign = pow(clamp(dot(-viewDirWS, sunDirWS), 0.0f, 1.0f), 2.5f);
    float lowSunBoost = mix(0.45f, 1.0f, 1.0f - smoothstep(0.05f, 0.65f, sunDirWS.y));
    return t * sunAbove * forwardAlign * lowSunBoost;
}
// GE_SHARED_DISTANT_GRASS_END

// Shared helper for decoding packed sRGB 0xAARRGGBB terrain grass colors to linear RGB.
vec3 GrassDecodeSrgbColor(uint argb)
{
    vec3 srgb = vec3(float((argb >> 16u) & 0xFFu),
                     float((argb >> 8u) & 0xFFu),
                     float(argb & 0xFFu)) * (1.0 / 255.0);
    return SRGBToLinear(srgb);
}

#endif // GE_TERRAIN_DISTANT_GRASS_GLSL
