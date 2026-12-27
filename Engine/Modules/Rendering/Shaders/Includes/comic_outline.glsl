#ifndef GE_COMIC_OUTLINE_GLSL
#define GE_COMIC_OUTLINE_GLSL

// Shared world-anchored hand-inked outline math.
// The block between GE_SHARED_COMIC_OUTLINE_BEGIN and GE_SHARED_COMIC_OUTLINE_END
// is lifted verbatim into C++ by ExtractShaderBlock.cmake and exercised through GlslShim.h:
// keep every expression component-wise with f-suffixed float literals and no swizzles.

// GE_SHARED_COMIC_OUTLINE_BEGIN

uint GE_ComicMixU32(uint key)
{
    uint state = key * 747796405u + 2891336453u;
    uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

float GE_ComicHash3(vec3 cell)
{
    uint ix = uint(mod(floor(cell.x), 1024.0f));
    uint iy = uint(mod(floor(cell.y), 1024.0f));
    uint iz = uint(mod(floor(cell.z), 1024.0f));
    uint h = GE_ComicMixU32(ix ^ GE_ComicMixU32(iy ^ GE_ComicMixU32(iz + 0x9E3779B9u)));
    return float(h >> 8u) / 16777216.0f;
}

float GE_ComicNoise3D(vec3 p)
{
    float ix = floor(p.x);
    float iy = floor(p.y);
    float iz = floor(p.z);

    float fx = p.x - ix;
    float fy = p.y - iy;
    float fz = p.z - iz;

    float ux = fx * fx * (3.0f - 2.0f * fx);
    float uy = fy * fy * (3.0f - 2.0f * fy);
    float uz = fz * fz * (3.0f - 2.0f * fz);

    float n000 = GE_ComicHash3(vec3(ix, iy, iz));
    float n100 = GE_ComicHash3(vec3(ix + 1.0f, iy, iz));
    float n010 = GE_ComicHash3(vec3(ix, iy + 1.0f, iz));
    float n110 = GE_ComicHash3(vec3(ix + 1.0f, iy + 1.0f, iz));
    float n001 = GE_ComicHash3(vec3(ix, iy, iz + 1.0f));
    float n101 = GE_ComicHash3(vec3(ix + 1.0f, iy, iz + 1.0f));
    float n011 = GE_ComicHash3(vec3(ix, iy + 1.0f, iz + 1.0f));
    float n111 = GE_ComicHash3(vec3(ix + 1.0f, iy + 1.0f, iz + 1.0f));

    float nx00 = mix(n000, n100, ux);
    float nx10 = mix(n010, n110, ux);
    float nx01 = mix(n001, n101, ux);
    float nx11 = mix(n011, n111, ux);
    float nxy0 = mix(nx00, nx10, uy);
    float nxy1 = mix(nx01, nx11, uy);
    return mix(nxy0, nxy1, uz);
}

float GE_ComicWrapCoord(float relVal, float originVal, float scale)
{
    float period = 1024.0f;
    float r = mod(relVal * scale, period);
    float o = fract(originVal * (scale / period)) * period;
    return mod(r + o, period);
}

// Floating-origin-safe modular world coordinate so static 3D points keep identical noise across
// camera motion and sector rebases.
vec3 GE_ComicWorldCoord(vec3 posRel, vec3 sectorOrigin, float scale)
{
    return vec3(
        GE_ComicWrapCoord(posRel.x, sectorOrigin.x, scale),
        GE_ComicWrapCoord(posRel.y, sectorOrigin.y, scale),
        GE_ComicWrapCoord(posRel.z, sectorOrigin.z, scale));
}

// Distance-adaptive 3D world-space noise that blends octaves down as pixelWorldSize grows,
// preventing shimmering without drifting in screen space.
float GE_ComicOctaveNoise3D(vec3 posRel, vec3 sectorOrigin, float baseScale, float pixelWorldSize)
{
    float safeScale = max(baseScale, 0.01f);
    float freqPerPixel = max(safeScale * max(pixelWorldSize, 0.0f), 0.0001f);
    float lod = clamp(log2(freqPerPixel / 0.18f), 0.0f, 6.0f);
    float lodFloor = floor(lod);
    float lodFrac = lod - lodFloor;

    float scaleA = safeScale / exp2(lodFloor);
    float scaleB = scaleA * 0.5f;
    float nA = GE_ComicNoise3D(GE_ComicWorldCoord(posRel, sectorOrigin, scaleA));
    float nB = GE_ComicNoise3D(GE_ComicWorldCoord(posRel, sectorOrigin, scaleB));
    return mix(nA, nB, lodFrac);
}

// Variable stroke width responding to silhouette emphasis, world-anchored nib pressure,
// shadow-side thickening, and gentle distance tapering toward fine hairlines.
float GE_ComicStrokeWidth(float minWidth,
                          float maxWidth,
                          float widthVariation,
                          float silhouetteWeight,
                          float silhouettePriority,
                          float shadowWeight,
                          float sceneLuma,
                          float nibPressure,
                          float distanceFade,
                          float distanceThinning)
{
    float lo = max(min(minWidth, maxWidth), 0.25f);
    float hi = max(max(minWidth, maxWidth), lo);
    float sil = clamp(silhouetteWeight, 0.0f, 1.0f);
    float prio = clamp(silhouettePriority, 0.0f, 1.0f);
    float baseT = sil * (0.35f + 0.65f * prio);

    float pressureOffset = (clamp(nibPressure, 0.0f, 1.0f) - 0.5f) * clamp(widthVariation, 0.0f, 1.0f) * 1.35f;
    float shadowOffset = clamp(shadowWeight, 0.0f, 1.0f) * (1.0f - clamp(sceneLuma, 0.0f, 1.0f)) * 0.6f;
    float weightT = clamp(baseT + pressureOffset + shadowOffset, 0.0f, 1.0f);
    float width = mix(lo, hi, weightT);
    float distTaper = mix(1.0f, 0.25f + 0.75f * clamp(distanceFade, 0.0f, 1.0f), clamp(distanceThinning, 0.0f, 1.0f));
    return clamp(mix(lo, width, distTaper), lo, hi);
}

// Opacity multiplier for distant outlines; returns 1.0 when distance fade is disabled.
float GE_ComicDistanceOpacity(float linearDist,
                              float fadeStart,
                              float fadeEnd,
                              int fadeEnabled,
                              float minOpacity)
{
    if (fadeEnabled == 0)
        return 1.0f;
    float startDist = max(fadeStart, 0.0f);
    float endDist = max(fadeEnd, startDist + 0.001f);
    float t = 1.0f - smoothstep(startDist, endDist, linearDist);
    return mix(clamp(minOpacity, 0.0f, 1.0f), 1.0f, t);
}

// Blends crisp 4-tap edge response with isotropic 3x3 Scharr magnitude for smoother curves.
float GE_ComicScharrSmooth(float rawEdge, float scharrEdge, float lineSmoothing)
{
    return mix(clamp(rawEdge, 0.0f, 1.0f), max(clamp(rawEdge, 0.0f, 1.0f), clamp(scharrEdge, 0.0f, 1.0f)),
               clamp(lineSmoothing, 0.0f, 1.0f));
}

// Perceptual display lightness for hatching/shadow thresholds in either LDR or pre-exposed HDR.
float GE_ComicDisplayLightness(float luma, float toDisplay, int hdrInput)
{
    float d = max(luma, 0.0f);
    if (hdrInput != 0)
    {
        d = d * max(toDisplay, 1.0e-6f);
        d = d / (1.0f + d);
    }
    return pow(clamp(d, 0.0f, 1.0f), 0.454545f);
}

// True when a pixel's render layer mask intersects the effect's allowed mask.
bool GE_ComicLayerAllowed(uint pixelLayerMask, uint allowedMask)
{
    return (pixelLayerMask & allowedMask) != 0u;
}

// Slot encoding (2 bits per slot, up to 8 slots): 0 = Empty, 1 = Stroke, 2 = Dot, 3 = Gap.
uint GE_ComicPatternCode(int patternMode, int customCode)
{
    if (patternMode == 1)
        return 13u;   // S, G
    if (patternMode == 2)
        return 237u;  // S, G, D, G
    if (patternMode == 3)
        return 183u;  // G, S, G, D
    if (patternMode == 4)
        return 3821u; // S, G, D, G, D, G
    if (patternMode == 5)
    {
        uint code = uint(max(customCode, 0));
        return (code & 0xFFFFu) != 0u ? (code & 0xFFFFu) : 237u;
    }
    return 0u;
}

// Low-frequency world-anchored coordinate warp so organic gap spacing becomes non-uniform
// without introducing screen-space drift or floating-origin shifts.
vec3 GE_ComicWarpPosition(vec3 posRel,
                          vec3 sectorOrigin,
                          float baseScale,
                          float spacingRandomness,
                          float pixelWorldSize)
{
    float randAmt = clamp(spacingRandomness, 0.0f, 1.0f);
    if (randAmt <= 0.001f)
        return posRel;

    float safeScale = max(baseScale, 0.01f);
    float warpScale = max(safeScale * 0.37f, 0.01f);
    float wx = GE_ComicOctaveNoise3D(posRel + vec3(5.7f, 1.3f, 9.1f), sectorOrigin, warpScale, pixelWorldSize) - 0.5f;
    float wy = GE_ComicOctaveNoise3D(posRel + vec3(14.2f, 8.6f, 2.9f), sectorOrigin, warpScale, pixelWorldSize) - 0.5f;
    float wz = GE_ComicOctaveNoise3D(posRel + vec3(3.1f, 17.4f, 12.8f), sectorOrigin, warpScale, pixelWorldSize) - 0.5f;
    float amp = (1.75f * randAmt) / safeScale;
    return posRel + vec3(wx * amp, wy * amp, wz * amp);
}

// Smooth hash constant along cycle index k and smoothly interpolated across orthogonal coordinates
// so jittered pattern boundaries stay stable in 3D world space and wrap cleanly modulo 1024.
float GE_ComicBoundaryJitter(float k, float orthoA, float orthoB)
{
    float ia = floor(orthoA);
    float ib = floor(orthoB);
    float fa = orthoA - ia;
    float fb = orthoB - ib;
    float ua = fa * fa * (3.0f - 2.0f * fa);
    float ub = fb * fb * (3.0f - 2.0f * fb);

    float h00 = GE_ComicHash3(vec3(k, ia, ib));
    float h10 = GE_ComicHash3(vec3(k, ia + 1.0f, ib));
    float h01 = GE_ComicHash3(vec3(k, ia, ib + 1.0f));
    float h11 = GE_ComicHash3(vec3(k, ia + 1.0f, ib + 1.0f));
    return mix(mix(h00, h10, ua), mix(h01, h11, ua), ub);
}

// World-anchored organic breakup mask with configurable non-uniform gap spacing and width variation.
// Protects major outer silhouettes proportionally to silhouettePriority while keeping interior ink broken.
float GE_ComicGapMask(float gapAmount,
                      float gapSoftness,
                      float gapSpacingRandomness,
                      float gapWidthRandomness,
                      float silhouetteWeight,
                      float silhouettePriority,
                      float dashNoise,
                      float toothNoise,
                      float clusterNoise,
                      float widthNoise)
{
    float clampedGap = clamp(gapAmount, 0.0f, 1.0f);
    if (clampedGap <= 0.001f)
        return 1.0f;

    float strokeField = clamp(dashNoise, 0.0f, 1.0f) * 0.72f + clamp(toothNoise, 0.0f, 1.0f) * 0.28f;
    float silProtect = clamp(silhouetteWeight, 0.0f, 1.0f) * clamp(silhouettePriority, 0.0f, 1.0f);
    float effectiveGap = clampedGap * mix(1.0f, 0.35f, silProtect);
    float spacingRand = clamp(gapSpacingRandomness, 0.0f, 1.0f);
    float widthRand = clamp(gapWidthRandomness, 0.0f, 1.0f);
    float clusterBias = (clamp(clusterNoise, 0.0f, 1.0f) - 0.5f) * spacingRand * 0.55f;
    float widthScale = 1.0f + (clamp(widthNoise, 0.0f, 1.0f) - 0.5f) * widthRand * 1.45f;
    float threshold = clamp(effectiveGap * 0.85f * widthScale + clusterBias * effectiveGap, 0.01f, 0.98f);
    float soft = max(gapSoftness, 0.02f) * 0.35f;
    return smoothstep(threshold - soft, threshold + soft, strokeField);
}

// World-anchored rhythmic stroke/dot/gap sequence evaluator with jittered cycle spacing
// and per-slot randomized gap/stroke widths.
float GE_ComicPatternGapMask(vec3 posRel,
                             vec3 sectorOrigin,
                             vec3 absEdgeDir,
                             float gapScale,
                             float pixelWorldSize,
                             float gapAmount,
                             float gapSoftness,
                             float gapSpacingRandomness,
                             float gapWidthRandomness,
                             float silhouetteWeight,
                             float silhouettePriority,
                             int patternMode,
                             int customPatternCode)
{
    float clampedGap = clamp(gapAmount, 0.0f, 1.0f);
    if (clampedGap <= 0.001f)
        return 1.0f;

    uint code = GE_ComicPatternCode(patternMode, customPatternCode);
    if (code == 0u)
        return 1.0f;

    float safeScale = max(gapScale, 0.01f);
    float silProtect = clamp(silhouetteWeight, 0.0f, 1.0f) * clamp(silhouettePriority, 0.0f, 1.0f);
    float effectiveGap = clampedGap * mix(1.0f, 0.45f, silProtect);
    float spacingRand = clamp(gapSpacingRandomness, 0.0f, 1.0f);
    float widthRand = clamp(gapWidthRandomness, 0.0f, 1.0f);

    float freqPerPixel = safeScale * max(pixelWorldSize, 0.0f);
    float aaFade = 1.0f - smoothstep(0.20f, 0.55f, freqPerPixel);
    if (aaFade <= 0.001f)
        return 1.0f;

    vec3 wPos = GE_ComicWorldCoord(posRel, sectorOrigin, safeScale * 0.55f);
    float primaryCoord = wPos.z;
    float orthoA = wPos.x;
    float orthoB = wPos.y;
    if (absEdgeDir.x >= absEdgeDir.y && absEdgeDir.x >= absEdgeDir.z)
    {
        primaryCoord = wPos.x;
        orthoA = wPos.y;
        orthoB = wPos.z;
    }
    else if (absEdgeDir.y >= absEdgeDir.z)
    {
        primaryCoord = wPos.y;
        orthoA = wPos.x;
        orthoB = wPos.z;
    }

    float phaseShift = (GE_ComicNoise3D(vec3(orthoA * 0.31f, orthoB * 0.31f, 3.7f)) - 0.5f) * 3.0f;
    float u = primaryCoord + phaseShift;
    float k0 = floor(u);
    float jitterA = orthoA * 0.37f;
    float jitterB = orthoB * 0.37f;

    float bPrev = (k0 - 1.0f) + (GE_ComicBoundaryJitter(k0 - 1.0f, jitterA, jitterB) - 0.5f) * 0.84f * spacingRand;
    float b0 = k0 + (GE_ComicBoundaryJitter(k0, jitterA, jitterB) - 0.5f) * 0.84f * spacingRand;
    float b1 = (k0 + 1.0f) + (GE_ComicBoundaryJitter(k0 + 1.0f, jitterA, jitterB) - 0.5f) * 0.84f * spacingRand;
    float b2 = (k0 + 2.0f) + (GE_ComicBoundaryJitter(k0 + 2.0f, jitterA, jitterB) - 0.5f) * 0.84f * spacingRand;

    float cycleId = k0;
    float cStart = b0;
    float cEnd = b1;
    if (u < b0)
    {
        cycleId = k0 - 1.0f;
        cStart = bPrev;
        cEnd = b0;
    }
    else if (u >= b1)
    {
        cycleId = k0 + 1.0f;
        cStart = b1;
        cEnd = b2;
    }

    float t = clamp((u - cStart) / max(cEnd - cStart, 0.05f), 0.0f, 0.9999f);

    int slotTypes[8];
    float slotWeights[8];
    int slotCount = 0;
    float totalW = 0.0f;
    for (int s = 0; s < 8; ++s)
    {
        int tok = int((code >> uint(s * 2)) & 3u);
        if (tok == 0)
            continue;
        float rSlot = GE_ComicBoundaryJitter(cycleId * 7.0f + float(s), orthoA * 0.41f + float(s) * 2.3f, orthoB * 0.41f);
        float w = 0.5f;
        if (tok == 1)
            w = max(1.2f - 0.65f * effectiveGap, 0.25f) * mix(1.0f, 0.5f + 1.0f * rSlot, spacingRand);
        else if (tok == 2)
            w = 0.26f * mix(1.0f, 0.7f + 0.6f * rSlot, widthRand * 0.5f);
        else
            w = (0.18f + 1.45f * effectiveGap) * mix(1.0f, 0.2f + 1.85f * rSlot, widthRand);

        slotTypes[slotCount] = tok;
        slotWeights[slotCount] = w;
        totalW += w;
        ++slotCount;
    }

    if (slotCount == 0 || totalW <= 1e-5f)
        return 1.0f;

    float pos = t * totalW;
    float accum = 0.0f;
    int hitIdx = slotCount - 1;
    float hitStart = 0.0f;
    float hitW = slotWeights[slotCount - 1];
    for (int i = 0; i < 8; ++i)
    {
        if (i >= slotCount)
            break;
        float nextAccum = accum + slotWeights[i];
        if (pos < nextAccum || i == slotCount - 1)
        {
            hitIdx = i;
            hitStart = accum;
            hitW = slotWeights[i];
            break;
        }
        accum = nextAccum;
    }

    int prevIdx = (hitIdx + slotCount - 1) % slotCount;
    int nextIdx = (hitIdx + 1) % slotCount;
    bool isGap = (slotTypes[hitIdx] == 3);
    bool prevIsGap = (slotTypes[prevIdx] == 3);
    bool nextIsGap = (slotTypes[nextIdx] == 3);

    float softPx = max(gapSoftness, 0.02f) * min(hitW * 0.45f, 0.14f * totalW);
    float distLeft = pos - hitStart;
    float distRight = (hitStart + hitW) - pos;

    float rawMask = isGap ? 0.0f : 1.0f;
    if (!isGap)
    {
        if (prevIsGap)
            rawMask = min(rawMask, smoothstep(0.0f, max(softPx, 1e-4f), distLeft));
        if (nextIsGap)
            rawMask = min(rawMask, smoothstep(0.0f, max(softPx, 1e-4f), distRight));
    }
    else
    {
        if (!prevIsGap)
            rawMask = max(rawMask, 1.0f - smoothstep(0.0f, max(softPx, 1e-4f), distLeft));
        if (!nextIsGap)
            rawMask = max(rawMask, 1.0f - smoothstep(0.0f, max(softPx, 1e-4f), distRight));
    }

    return mix(1.0f, rawMask, aaFade);
}

// Stroke coverage supporting razor-thin sub-pixel hairlines (< 1 px) and smooth wider strokes (>= 1 px)
// with world-anchored edge irregularity.
float GE_ComicThinEdgeCoverage(float edgeStrength,
                               float localWidth,
                               float minEdgeDistPx,
                               float irregularity,
                               float wobbleNoise)
{
    float strength = clamp(edgeStrength, 0.0f, 1.0f);
    float w = max(localWidth, 0.0f);
    float wobble = (clamp(wobbleNoise, 0.0f, 1.0f) - 0.5f) * clamp(irregularity, 0.0f, 1.0f) * 0.75f * max(w, 0.5f);
    float perturbedDist = max(minEdgeDistPx + wobble, 0.0f);
    if (w < 1.0f)
    {
        return strength * w * smoothstep(0.95f, 0.0f, perturbedDist);
    }
    float halfW = 0.5f * w;
    float innerEdge = max(halfW - 0.35f, 0.0f);
    return strength * smoothstep(halfW + 0.38f, innerEdge, perturbedDist);
}

// Scales depth silhouette tolerance upward at shallow grazing angles to prevent terrain banding
// while preserving crisp perpendicular silhouettes.
float GE_ComicGrazingDepthScale(float ndotv)
{
    float grazing = 1.0f - clamp(ndotv, 0.0f, 1.0f);
    return 1.0f + 3.5f * grazing * grazing * sqrt(grazing);
}

// Foreground-only single-sided object-ID silhouette edge.
// Draws on the closer object, or on the higher-ID side at coplanar contact seams (mesh on terrain).
float GE_ComicObjectIdEdge(uint centerId,
                           uint neighborId,
                           float centerLinearZ,
                           float neighborLinearZ,
                           float sensitivity)
{
    float s = clamp(sensitivity, 0.0f, 1.0f);
    if (s <= 0.001f || centerId == neighborId)
        return 0.0f;
    if (neighborLinearZ > centerLinearZ * 1.001f)
        return s;
    float contactTol = centerLinearZ * 0.002f + 0.005f;
    if (abs(neighborLinearZ - centerLinearZ) <= contactTol && centerId > neighborId)
        return s;
    return 0.0f;
}

// Concavity-aware normal crease response: attenuates gentle smooth-mesh convexity while preserving
// sharp convex rims and concave valleys or ruts.
float GE_ComicCreaseEdge(float normalDelta, float concavity, float normalSensitivity)
{
    float convexAtten = concavity < -0.02f ? 0.72f : 1.0f;
    float concaveBoost = concavity > 0.05f ? 1.15f : 1.0f;
    return smoothstep(0.14f, 0.48f, normalDelta * normalSensitivity * convexAtten * concaveBoost);
}

// Shadow-invariant opponent chromaticity edge on display-referred linear RGB.
// Cast shadows scale RGB nearly uniformly and stay suppressed, while material boundaries fire.
float GE_ComicChromaEdge(vec3 colorA, vec3 colorB, float colorSensitivity)
{
    float sens = max(colorSensitivity, 0.0f);
    if (sens <= 0.001f)
        return 0.0f;

    float lumA = 0.2126f * max(colorA.x, 0.0f) + 0.7152f * max(colorA.y, 0.0f) + 0.0722f * max(colorA.z, 0.0f);
    float lumB = 0.2126f * max(colorB.x, 0.0f) + 0.7152f * max(colorB.y, 0.0f) + 0.0722f * max(colorB.z, 0.0f);
    float denomA = lumA + 0.12f;
    float denomB = lumB + 0.12f;

    float rgA = (max(colorA.x, 0.0f) - max(colorA.y, 0.0f)) / denomA;
    float ybA = (0.5f * (max(colorA.x, 0.0f) + max(colorA.y, 0.0f)) - max(colorA.z, 0.0f)) / denomA;
    float rgB = (max(colorB.x, 0.0f) - max(colorB.y, 0.0f)) / denomB;
    float ybB = (0.5f * (max(colorB.x, 0.0f) + max(colorB.y, 0.0f)) - max(colorB.z, 0.0f)) / denomB;

    float drg = rgA - rgB;
    float dyb = ybA - ybB;
    float chromaDist = sqrt(drg * drg + dyb * dyb);
    float litGuard = smoothstep(0.01f, 0.06f, max(lumA, lumB));
    return smoothstep(0.18f, 0.55f, chromaDist * sens) * litGuard;
}

// Blends base ink toward a darkened surface-harmonized hue and shifts distant ink toward an
// atmospheric tint color as distance fade approaches zero.
vec3 GE_ComicResolveInkColor(vec3 baseInkDisplay,
                             vec3 surfaceDisplay,
                             float surfaceTint,
                             vec3 distanceColorDisplay,
                             float distanceColorBlend,
                             float distFade)
{
    float sx = clamp(surfaceDisplay.x, 0.0f, 1.0f);
    float sy = clamp(surfaceDisplay.y, 0.0f, 1.0f);
    float sz = clamp(surfaceDisplay.z, 0.0f, 1.0f);
    vec3 surfaceInk = vec3(pow(sx, 1.35f) * 0.12f,
                           pow(sy, 1.35f) * 0.12f,
                           pow(sz, 1.35f) * 0.12f);
    vec3 ink = mix(baseInkDisplay, surfaceInk, clamp(surfaceTint, 0.0f, 1.0f));
    float farFactor = 1.0f - clamp(distFade, 0.0f, 1.0f);
    return mix(ink, distanceColorDisplay, clamp(distanceColorBlend, 0.0f, 1.0f) * farFactor);
}

// Suppresses hatching on flat upward-facing ground while keeping cliffs and curved undersides active.
float GE_ComicHatchSlopeMask(float worldNormalY, float flatSuppress)
{
    float s = clamp(flatSuppress, 0.0f, 1.0f);
    if (s <= 0.001f)
        return 1.0f;
    float cutoff = 1.0f - s * 0.55f;
    return 1.0f - smoothstep(cutoff - 0.15f, cutoff + 0.05f, worldNormalY);
}

float GE_ComicDistanceFade(float linearDist, float fadeStart, float fadeEnd)
{
    float startDist = max(fadeStart, 0.0f);
    float endDist = max(fadeEnd, startDist + 0.001f);
    return 1.0f - smoothstep(startDist, endDist, linearDist);
}

// Dry-nib graphite grain bite along outlines, strongest on sunlit rims so contours read
// like hand-drawn pencil rather than uniform vector ink.
float GE_ComicPencilTooth(vec3 posRel,
                          vec3 sectorOrigin,
                          float baseScale,
                          float pixelWorldSize,
                          float pencilGrain,
                          float sceneLuma,
                          float silhouetteWeight)
{
    float grainAmt = clamp(pencilGrain, 0.0f, 1.0f);
    if (grainAmt <= 0.001f)
        return 1.0f;

    float tooth = GE_ComicOctaveNoise3D(posRel + vec3(4.3f, 9.7f, 15.1f), sectorOrigin,
                                         max(baseScale * 4.5f, 0.1f), pixelWorldSize);
    float micro = GE_ComicOctaveNoise3D(posRel + vec3(21.1f, 6.9f, 13.7f), sectorOrigin,
                                         max(baseScale * 10.5f, 0.25f), pixelWorldSize);
    float paper = tooth * 0.65f + micro * 0.35f;
    float litBias = 0.55f + 0.45f * clamp(sceneLuma, 0.0f, 1.0f);
    float silDamp = mix(1.0f, 0.72f, clamp(silhouetteWeight, 0.0f, 1.0f));
    float strength = grainAmt * litBias * silDamp;
    float bite = smoothstep(0.10f, 0.62f, paper);
    return mix(1.0f, bite, strength * 0.78f);
}

// Single triplanar plane of directional contour hatching with organic wobble, per-stroke
// segmentation, feathered terminator stippling, and secondary cross-hatching in core shadows.
float GE_ComicHatchPlane(float uCoord,
                         float vCoord,
                         float planeSeed,
                         float angleRad,
                         float shadowT,
                         float crossT,
                         float hatchBreakup,
                         float pencilGrain,
                         float aaFilter)
{
    float ca = cos(angleRad);
    float sa = sin(angleRad);
    float ru = uCoord * ca - vCoord * sa;
    float rv = uCoord * sa + vCoord * ca;

    float wobble = (GE_ComicNoise3D(vec3(ru * 0.22f, rv * 0.18f, planeSeed)) - 0.5f) * 0.34f;
    float vWarped = rv + wobble;
    float d1 = abs(fract(vWarped) - 0.5f) * 2.0f;
    float w1 = mix(0.085f, 0.20f, shadowT);
    float aa = clamp(aaFilter, 0.025f, 0.35f);
    float line1 = 1.0f - smoothstep(max(w1 - aa, 0.01f), w1 + aa, d1);

    float rowId = floor(vWarped);
    float segN = GE_ComicNoise3D(vec3(ru * 0.52f, rowId * 1.17f, planeSeed + 3.1f));
    float stippleFine = GE_ComicNoise3D(vec3(ru * 7.2f, rv * 7.2f, planeSeed + 7.9f));
    float stippleMicro = GE_ComicNoise3D(vec3(ru * 14.5f, rv * 14.5f, planeSeed + 19.3f));
    float nibField = segN * 0.78f + stippleFine * 0.22f;

    float breakup = clamp(hatchBreakup, 0.0f, 1.0f);
    float breakupT = clamp((1.0f - shadowT) * (0.58f + 0.32f * breakup) + breakup * 0.16f, 0.0f, 0.94f);
    float dashMask1 = smoothstep(breakupT - 0.06f, breakupT + 0.08f, nibField);

    // Fine pen-point stippling strictly feathered along the shadow terminator edge.
    float speckNoise = stippleFine * 0.45f + stippleMicro * 0.55f;
    float speckField = smoothstep(0.82f - 0.06f * shadowT, 0.91f - 0.05f * shadowT, speckNoise);
    float speckBand = smoothstep(0.06f, 0.20f, shadowT) * (1.0f - smoothstep(0.32f, 0.54f, shadowT));
    float specks = speckField * speckBand * (0.35f + 0.65f * breakup);
    float primary = max(line1 * dashMask1 * smoothstep(0.14f, 0.38f, shadowT), specks * 0.75f);

    float secondary = 0.0f;
    if (crossT > 0.01f)
    {
        float ang2 = angleRad + 1.18f;
        float c2 = cos(ang2);
        float s2 = sin(ang2);
        float ru2 = uCoord * c2 - vCoord * s2;
        float rv2 = uCoord * s2 + vCoord * c2;
        float wobble2 = (GE_ComicNoise3D(vec3(ru2 * 0.25f, rv2 * 0.20f, planeSeed + 11.4f)) - 0.5f) * 0.30f;
        float vWarped2 = rv2 + wobble2;
        float d2 = abs(fract(vWarped2) - 0.5f) * 2.0f;
        float w2 = mix(0.080f, 0.18f, crossT);
        float line2 = 1.0f - smoothstep(max(w2 - aa, 0.01f), w2 + aa, d2);
        float rowId2 = floor(vWarped2);
        float segN2 = GE_ComicNoise3D(vec3(ru2 * 0.56f, rowId2 * 1.23f, planeSeed + 17.2f));
        float stippleFine2 = GE_ComicNoise3D(vec3(ru2 * 7.6f, rv2 * 7.6f, planeSeed + 23.6f));
        float breakupT2 = clamp((1.0f - crossT) * (0.56f + 0.34f * breakup) + breakup * 0.18f, 0.0f, 0.94f);
        float dashMask2 = smoothstep(breakupT2 - 0.06f, breakupT2 + 0.08f, segN2 * 0.76f + stippleFine2 * 0.24f);
        secondary = line2 * dashMask2 * smoothstep(0.06f, 0.32f, crossT);
    }

    float grain = mix(1.0f, smoothstep(0.14f, 0.58f, stippleFine), clamp(pencilGrain, 0.0f, 1.0f) * 0.45f);
    return clamp(max(primary, secondary) * grain, 0.0f, 1.0f);
}

// World-anchored triplanar contour hatching that adapts octave density to view distance
// so strokes stay locked to 3D geometry without camera swim or moire shimmering.
float GE_ComicTriplanarHatch(vec3 posRel,
                             vec3 sectorOrigin,
                             vec3 worldNormal,
                             float pixelWorldSize,
                             float sceneLuma,
                             float hatchDensity,
                             float shadowThreshold,
                             float crossThreshold,
                             float hatchAngleDeg,
                             float hatchBreakup,
                             float pencilGrain,
                             float flatSuppress)
{
    float slopeMask = GE_ComicHatchSlopeMask(worldNormal.y, flatSuppress);
    if (slopeMask <= 0.001f)
        return 0.0f;

    float safeShadow = clamp(shadowThreshold, 0.05f, 0.95f);
    float luma = clamp(sceneLuma, 0.0f, 1.0f);
    float shadowT = clamp((safeShadow - luma) / max(safeShadow, 0.05f), 0.0f, 1.0f);
    if (shadowT <= 0.001f)
        return 0.0f;

    float safeCross = clamp(min(crossThreshold, safeShadow - 0.04f), 0.0f, 0.85f);
    float crossT = safeCross > 0.01f ? clamp((safeCross - luma) / safeCross, 0.0f, 1.0f) : 0.0f;

    float safeDensity = max(hatchDensity, 1.0f);
    float freqPerPixel = max(safeDensity * max(pixelWorldSize, 0.0f), 0.0001f);
    float lod = clamp(log2(freqPerPixel / 0.14f), 0.0f, 6.0f);
    float lodFloor = floor(lod);
    float lodFrac = lod - lodFloor;
    float scaleA = safeDensity / exp2(lodFloor);
    float scaleB = scaleA * 0.5f;
    float aaA = clamp(scaleA * max(pixelWorldSize, 0.0f) * 1.4f, 0.025f, 0.35f);
    float aaB = clamp(scaleB * max(pixelWorldSize, 0.0f) * 1.4f, 0.025f, 0.35f);

    float ax = abs(worldNormal.x);
    float ay = abs(worldNormal.y);
    float az = abs(worldNormal.z);
    float wx = ax * ax * ax * ax;
    float wy = ay * ay * ay * ay;
    float wz = az * az * az * az;
    float wSum = wx + wy + wz;
    if (wSum <= 1e-6f)
    {
        wx = 0.0f;
        wy = 1.0f;
        wz = 0.0f;
        wSum = 1.0f;
    }
    wx = wx / wSum;
    wy = wy / wSum;
    wz = wz / wSum;

    float angleRad = hatchAngleDeg * 0.0174532925f;
    vec3 pA = GE_ComicWorldCoord(posRel, sectorOrigin, scaleA);
    vec3 pB = GE_ComicWorldCoord(posRel, sectorOrigin, scaleB);

    float hA = 0.0f;
    float hB = 0.0f;
    if (wx > 0.02f)
    {
        hA += wx * GE_ComicHatchPlane(pA.z, pA.y, 1.7f, angleRad, shadowT, crossT, hatchBreakup, pencilGrain, aaA);
        hB += wx * GE_ComicHatchPlane(pB.z, pB.y, 1.7f, angleRad, shadowT, crossT, hatchBreakup, pencilGrain, aaB);
    }
    if (wy > 0.02f)
    {
        hA += wy * GE_ComicHatchPlane(pA.x, pA.z, 5.3f, angleRad + 0.35f, shadowT, crossT, hatchBreakup, pencilGrain, aaA);
        hB += wy * GE_ComicHatchPlane(pB.x, pB.z, 5.3f, angleRad + 0.35f, shadowT, crossT, hatchBreakup, pencilGrain, aaB);
    }
    if (wz > 0.02f)
    {
        hA += wz * GE_ComicHatchPlane(pA.x, pA.y, 9.1f, angleRad, shadowT, crossT, hatchBreakup, pencilGrain, aaA);
        hB += wz * GE_ComicHatchPlane(pB.x, pB.y, 9.1f, angleRad, shadowT, crossT, hatchBreakup, pencilGrain, aaB);
    }
    return clamp(mix(hA, hB, lodFrac) * slopeMask, 0.0f, 1.0f);
}

// Subtle fine paper fiber tooth overlay mimicking illustrated print stock.
// Non-HDR preserves [0, 1] clamping; HDR applies delta in pre-exposed units without crushing highlights.
vec3 GE_ComicPaperGrain(vec3 rgb, float pxX, float pxY, float paperGrain)
{
    float amt = clamp(paperGrain, 0.0f, 1.0f);
    if (amt <= 0.001f)
        return rgb;

    float fine = GE_ComicNoise3D(vec3(pxX * 0.58f, pxY * 0.58f, 2.3f));
    float broad = GE_ComicNoise3D(vec3(pxX * 0.18f, pxY * 0.18f, 6.7f));
    float tooth = (fine * 0.68f + broad * 0.32f) - 0.5f;
    float delta = tooth * 0.068f * amt;
    return vec3(clamp(rgb.x + delta * 1.05f, 0.0f, 1.0f),
                clamp(rgb.y + delta, 0.0f, 1.0f),
                clamp(rgb.z + delta * 0.90f, 0.0f, 1.0f));
}

vec3 GE_ComicPaperGrainHDR(vec3 rgb, float pxX, float pxY, float paperGrain, float fromDisplay)
{
    float amt = clamp(paperGrain, 0.0f, 1.0f);
    if (amt <= 0.001f)
        return rgb;

    float fine = GE_ComicNoise3D(vec3(pxX * 0.58f, pxY * 0.58f, 2.3f));
    float broad = GE_ComicNoise3D(vec3(pxX * 0.18f, pxY * 0.18f, 6.7f));
    float tooth = (fine * 0.68f + broad * 0.32f) - 0.5f;
    float delta = tooth * 0.068f * amt * max(fromDisplay, 1.0e-6f);
    return vec3(max(rgb.x + delta * 1.05f, 0.0f),
                max(rgb.y + delta, 0.0f),
                max(rgb.z + delta * 0.90f, 0.0f));
}

vec3 GE_ComicInkBlend(vec3 sceneRgb, vec3 inkRgb, float inkAlpha, int blendMode)
{
    float a = clamp(inkAlpha, 0.0f, 1.0f);
    if (blendMode == 1)
    {
        return mix(sceneRgb, sceneRgb * inkRgb, a);
    }
    return mix(sceneRgb, inkRgb, a);
}

// GE_SHARED_COMIC_OUTLINE_END

#endif // GE_COMIC_OUTLINE_GLSL
