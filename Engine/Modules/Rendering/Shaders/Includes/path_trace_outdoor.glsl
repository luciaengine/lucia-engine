// Outdoor world intersection helpers for native hardware path tracing:
// - CBT heightfield terrain raymarch + binary refinement + bindless height/normal/color sampling
// - Displaced ocean intersection and normals from the same world-space height field
// Requires PathTraceParams outdoor uniforms (uTerrainBoundsXZ, uTerrainHeightRange,
// uTerrainTextures, uWaterPlane, uWaterScatter, uWaterWaveParams) and bindless_textures.glsl.
#ifndef GE_PATH_TRACE_OUTDOOR_GLSL
#define GE_PATH_TRACE_OUTDOOR_GLSL

vec4 PtSampleOutdoorBindless(uint texIdx, vec2 uv)
{
#ifdef GE_NO_BINDLESS_TEXTURES
    return vec4(0.0);
#else
    if (uExtraCounts.y == 0u || texIdx == 0u)
        return vec4(0.0);
    return textureLod(GE_BTEX(texIdx, 0u), clamp(uv, vec2(0.0), vec2(1.0)), 0.0);
#endif
}

float PtSampleTerrainWorldY(vec2 xz)
{
    vec2 sizeXZ = max(uTerrainBoundsXZ.zw, vec2(1e-3));
    vec2 uv = (xz - uTerrainBoundsXZ.xy) / sizeXZ;
    float h = 0.0;
    if (uTerrainTextures.x != 0u && uExtraCounts.y != 0u)
        h = PtSampleOutdoorBindless(uTerrainTextures.x, uv).r;
    if ((uTerrainTextures.w & 2u) != 0u)
        return uTerrainHeightRange.x + h * uTerrainHeightRange.y;
    return uTerrainHeightRange.x + h;
}

vec3 PtSampleTerrainNormal(vec2 xz)
{
    vec2 sizeXZ = max(uTerrainBoundsXZ.zw, vec2(1e-3));
    vec2 uv = (xz - uTerrainBoundsXZ.xy) / sizeXZ;
    if ((uTerrainTextures.w & 4u) != 0u && uTerrainTextures.y != 0u && uExtraCounts.y != 0u)
    {
        vec2 enc = PtSampleOutdoorBindless(uTerrainTextures.y, uv).rg;
        vec2 nxz = enc * 2.0 - 1.0;
        float ny = sqrt(max(1.0 - dot(nxz, nxz), 1e-4));
        return normalize(vec3(nxz.x, ny, nxz.y));
    }
    vec2 epsXZ = max(sizeXZ * 0.002, vec2(0.25));
    float hL = PtSampleTerrainWorldY(xz - vec2(epsXZ.x, 0.0));
    float hR = PtSampleTerrainWorldY(xz + vec2(epsXZ.x, 0.0));
    float hD = PtSampleTerrainWorldY(xz - vec2(0.0, epsXZ.y));
    float hU = PtSampleTerrainWorldY(xz + vec2(0.0, epsXZ.y));
    return normalize(vec3((hL - hR) / (2.0 * epsXZ.x), 1.0, (hD - hU) / (2.0 * epsXZ.y)));
}

vec3 PtSampleTerrainAlbedo(vec2 xz, vec3 n, float worldY)
{
    vec2 sizeXZ = max(uTerrainBoundsXZ.zw, vec2(1e-3));
    vec2 uv = (xz - uTerrainBoundsXZ.xy) / sizeXZ;
    if ((uTerrainTextures.w & 8u) != 0u && uTerrainTextures.z != 0u && uExtraCounts.y != 0u)
        return clamp(PtSampleOutdoorBindless(uTerrainTextures.z, uv).rgb, vec3(0.02), vec3(0.95));
    float slope = clamp(1.0 - n.y, 0.0, 1.0);
    float rockMask = smoothstep(0.18, 0.42, slope);
    float hNorm = clamp((worldY - uTerrainHeightRange.z) /
                        max(uTerrainHeightRange.w - uTerrainHeightRange.z, 1.0), 0.0, 1.0);
    vec3 grassCol = mix(vec3(0.11, 0.24, 0.07), vec3(0.18, 0.30, 0.10), hNorm);
    vec3 rockCol = vec3(0.26, 0.25, 0.23);
    return mix(grassCol, rockCol, rockMask);
}

bool PtIntersectTerrainHeightfield(vec3 ro, vec3 rd, float tMin, float tMax,
                                   out float outT, out vec3 outN, out vec3 outAlbedo)
{
    outT = tMax;
    outN = vec3(0.0, 1.0, 0.0);
    outAlbedo = vec3(0.2);
    if ((uTerrainTextures.w & 1u) == 0u)
        return false;

    vec3 boxMin = vec3(uTerrainBoundsXZ.x, min(uTerrainHeightRange.z, uTerrainHeightRange.w) - 0.5, uTerrainBoundsXZ.y);
    vec3 boxMax = vec3(uTerrainBoundsXZ.x + uTerrainBoundsXZ.z,
                       max(uTerrainHeightRange.z, uTerrainHeightRange.w) + 0.5,
                       uTerrainBoundsXZ.y + uTerrainBoundsXZ.w);
    vec3 safeInv = 1.0 / mix(rd, vec3(1e-6), lessThan(abs(rd), vec3(1e-6)));
    vec3 t0 = (boxMin - ro) * safeInv;
    vec3 t1 = (boxMax - ro) * safeInv;
    vec3 tSmall = min(t0, t1);
    vec3 tBig = max(t0, t1);
    float tEnter = max(max(tSmall.x, tSmall.y), max(tSmall.z, tMin));
    float tExit = min(min(tBig.x, tBig.y), min(tBig.z, tMax));
    if (tExit <= tEnter)
        return false;

    const int kSteps = 32;
    float dt = (tExit - tEnter) / float(kSteps);
    float prevT = tEnter;
    vec3 prevP = ro + rd * prevT;
    float prevH = PtSampleTerrainWorldY(prevP.xz);
    if (prevP.y <= prevH)
    {
        outT = prevT;
        outN = PtSampleTerrainNormal(prevP.xz);
        outAlbedo = PtSampleTerrainAlbedo(prevP.xz, outN, prevH);
        return true;
    }

    for (int i = 1; i <= kSteps; ++i)
    {
        float curT = tEnter + dt * float(i);
        vec3 curP = ro + rd * curT;
        float curH = PtSampleTerrainWorldY(curP.xz);
        if (curP.y <= curH)
        {
            float lo = prevT;
            float hi = curT;
            for (int b = 0; b < 6; ++b)
            {
                float mid = 0.5 * (lo + hi);
                vec3 midP = ro + rd * mid;
                float midH = PtSampleTerrainWorldY(midP.xz);
                if (midP.y <= midH)
                    hi = mid;
                else
                    lo = mid;
            }
            outT = 0.5 * (lo + hi);
            vec3 hitP = ro + rd * outT;
            outN = PtSampleTerrainNormal(hitP.xz);
            outAlbedo = PtSampleTerrainAlbedo(hitP.xz, outN, PtSampleTerrainWorldY(hitP.xz));
            return true;
        }
        prevT = curT;
    }
    return false;
}

layout(set = 0, binding = 37) uniform sampler2DArray uPtDisplacement;
layout(set = 0, binding = 38) uniform sampler2DArray uPtCombined;

// Zero-energy slices keep their place in the spectrum but need no texture read.
vec3 OceanSampleFFTBand(vec2 p, uint cascade)
{
    if (cascade >= uWaveCounts.y)
        return vec3(0.0);
    float period = 0.5 * float(1u << cascade);
    return textureLod(uPtDisplacement, vec3(p / period, float(cascade)), 0.0).xyz;
}

#include "Ocean/ocean_geometry_waves.glsl"

bool PtUsesDirectFFT()
{
    return uWaveCounts.y != 0u && uWaveCounts.z == 0u;
}

// Regular bands end at 2^i / 8 meters. The physical last slice spans the
// whole tile, even when the wind leaves some of the upper slices empty.
uint PtOceanFirstBand(uint count, float minWaveSize)
{
    uint first = uint(findMSB(uint(min(minWaveSize * 8.0, 65535.0))) + 1);
    return min(first, count - 1u);
}

// The inversion and height probes each need a single cutoff. Only the
// first surviving octave can fall inside its smooth transition.
vec3 PtOceanBandSum(vec2 p, uint count, float minWaveSize)
{
    uint first = PtOceanFirstBand(count, minWaveSize);
    if (first >= uWaveCounts.y)
        return vec3(0.0);
    float weight = OceanDisplacementBandWeight(OceanFFTMaxWavelength(first, count), minWaveSize);
    vec3 sum = weight > 1e-4 ? weight * OceanSampleFFTBand(p, first) : vec3(0.0);
    for (uint i = first + 1u; i < uWaveCounts.y; ++i)
        sum += OceanSampleFFTBand(p, i);
    return sum;
}

vec2 PtWaveSource(vec2 p, uint count, float minWaveSize)
{
    vec2 source = p;
    if (uWaveShape.z > 0.0)
    {
        for (int i = 0; i < 2; ++i)
        {
            vec2 offset = PtOceanBandSum(source, count, minWaveSize).xz * uWaveShape.y;
            source = p - clamp(offset, vec2(-uWaveShape.z), vec2(uWaveShape.z));
        }
    }
    return source;
}

vec3 PtWaveDisplacement(vec2 p)
{
    vec3 d = vec3(0.0);
    if (uWaveCounts.y == 0u)
    {
        for (uint i = 0u; i < uWaveCounts.x; ++i)
        {
            vec4 w = uWaves[2u * i];
            vec4 motion = uWaves[2u * i + 1u];
            vec2 dir = w.xy / max(length(w.xy), 1e-4);
            float k = 6.2831853 / max(w.w, 1e-3);
            float phase = k * dot(dir, p) + uWaterWaveParams.x * sqrt(9.81 * k) * motion.y + motion.z;
            d.xz += dir * (motion.x * uWaveShape.w * w.z * cos(phase));
            d.y += w.z * sin(phase);
        }
        return d;
    }

    // Prefer the same camera-centered cascade as the raster surface. At its edge blend
    // into the next level, then into the periodic FFT outside the last level.
    float remaining = 1.0;
    for (uint i = 0u; i < uWaveCounts.z; ++i)
    {
        vec4 layer = uWaveLayers[i];
        vec2 uv = (p - layer.xy) / (layer.z * float(textureSize(uPtCombined, 0).x));
        float edge = min(min(uv.x, uv.y), min(1.0 - uv.x, 1.0 - uv.y));
        if (edge <= 0.04)
            continue;
        float weight = smoothstep(0.04, 0.20, edge);
        d += remaining * weight * textureLod(uPtCombined, vec3(uv, float(i)), 0.0).xyz;
        remaining *= 1.0 - weight;
        if (remaining < 0.001)
            break;
    }
    if (remaining >= 0.001)
    {
        for (uint i = 0u; i < uWaveCounts.y; ++i)
            d += remaining * OceanSampleFFTBand(p, i);
    }
    vec3 limit = uWaveShape.zxz;
    return clamp(d * uWaveShape.y, -limit, limit);
}

// Use the same surface for primary, reflected and submerged rays. At grazing
// angles one pixel spans many meters along the water, even on a sharp horizon.
float PtOceanFootprint(vec2 p)
{
    vec2 offset = p - uCameraPos.xz;
    float range = length(offset);
    float pixelAngle = 2.0 * abs(uInvProj[1][1]) / max(float(uDims.y), 1.0);
    float height = abs(uCameraPos.y - uWaterPlane.x);
    return pixelAngle * range * range / max(max(height, 0.035 * range), 1e-4);
}

float PtWaterHeight(vec2 p)
{
    if (uWaveShape.x <= 0.0)
        return uWaterPlane.x;
    if (PtUsesDirectFFT())
    {
        // Only the physical last slice covers a full tile, even in still air.
        uint count = uint(textureSize(uPtDisplacement, 0).z);
        vec2 waveSize = OceanGeometryWaveSizes(PtOceanFootprint(p));
        if (OceanFFTMaxWavelength(uWaveCounts.y - 1u, count) <= waveSize.y)
            return uWaterPlane.x;
        vec2 source = PtWaveSource(p, count, waveSize.x);
        float height = PtOceanBandSum(source, count, waveSize.y).y * uWaveShape.y;
        return uWaterPlane.x + clamp(height, -uWaveShape.x, uWaveShape.x);
    }
    // Invert the horizontal displacement before reading the crest height.
    vec2 source = p;
    for (int i = 0; i < 2; ++i)
        source = p - PtWaveDisplacement(source).xz;
    return uWaterPlane.x + PtWaveDisplacement(source).y;
}

// Use the surface's shorter shading wavelengths at the undisplaced hit.
// The four gradient taps share one horizontal inversion and one band walk.
vec3 PtDirectFFTNormal(vec2 p, vec3 rd, float distanceM)
{
    uint count = uint(textureSize(uPtDisplacement, 0).z);
    float projected = PtOceanFootprint(p);
    vec2 source = PtWaveSource(p, count, OceanGeometryWaveSizes(projected).x);
    float pixelAngle = 2.0 / max(float(uDims.y), 1.0);
    float footprint = max(distanceM, 1.0) * pixelAngle / max(abs(rd.y), 0.08);
    float minWaveSize = max(0.20, max(projected, footprint) * 4.5);
    float h = clamp(minWaveSize * 0.5, 0.14, 32.0);
    vec2 dx = vec2(h, 0.0);
    vec4 taps = vec4(0.0);
    for (uint i = PtOceanFirstBand(count, minWaveSize); i < uWaveCounts.y; ++i)
    {
        float band = OceanDisplacementBandWeight(OceanFFTMaxWavelength(i, count), minWaveSize);
        if (band <= 1e-4)
            continue;
        taps += band * vec4(OceanSampleFFTBand(source - dx, i).y, OceanSampleFFTBand(source + dx, i).y,
                            OceanSampleFFTBand(source - dx.yx, i).y, OceanSampleFFTBand(source + dx.yx, i).y);
    }
    taps = clamp(taps * uWaveShape.y, -uWaveShape.x, uWaveShape.x);
    // Use the surface shader's distant slope fade to limit subpixel horizon shimmer.
    vec3 n = normalize(vec3(taps.x - taps.y, 2.0 * h, taps.z - taps.w));
    return normalize(mix(n, vec3(0.0, 1.0, 0.0), smoothstep(140.0, 750.0, distanceM) * 0.72));
}

float PtWaterDistance(vec3 p)
{
    float dy = p.y - uWaterPlane.x;
    return abs(dy) > uWaveShape.x ? dy : p.y - PtWaterHeight(p.xz);
}

// The hit normal points toward the incoming side. Reflection stays in that medium,
// including total internal reflection beneath a crest.
bool PtLeavesHitInWater(bool frontFace, vec3 orientedNormal, vec3 outgoing)
{
    return frontFace == (dot(outgoing, orientedNormal) < 0.0);
}

// Skip probes in clear air or water. Invert the original spacing so near a
// crossing the ray still visits the same probes, including the final endpoint.
int PtOceanMarchStep(int stepIndex, int steps, float traveled, float span, float clearance, float stride)
{
    if (stride == 0.0)
        return stepIndex + 1;
    float reach = traveled + min(2.0, abs(clearance) * stride);
    float fraction = min(reach / span, 1.0);
    if (span > 12.0)
        fraction = pow(fraction, 1.0 / 3.0);
    return clamp(int(ceil(fraction * float(steps))), stepIndex + 1, steps);
}

// Near a tangent a crest can cross the ray more than once. Bisect wide
// or shallow brackets and any that pin one endpoint after four trials.
float PtOceanRefineStep(float lo, float hi, float dLo, float dHi, int iteration)
{
    if (iteration < 4 && hi - lo <= 0.5 && abs(dLo - dHi) > 0.02 * (hi - lo))
        return lo + (hi - lo) * (dLo / (dLo - dHi));
    return 0.5 * (lo + hi);
}

bool PtIntersectOceanWater(vec3 ro, vec3 rd, float tMin, float tMax,
                           out float outT, out vec3 outN)
{
    outT = tMax;
    outN = vec3(0.0, 1.0, 0.0);
    if (uWaterPlane.w <= 0.5)
        return false;
    float bound = uWaveShape.x;
    if (bound <= 0.0)
    {
        if (abs(rd.y) < 1e-5)
            return false;
        // Terrain water keeps its flat intersection and procedural shading normal.
        float tW = (uWaterPlane.x - ro.y) / rd.y;
        if (tW <= tMin || tW >= tMax)
            return false;

        vec3 hitP = ro + rd * tW;
        float time = uWaterWaveParams.x;
        float amp = max(0.0, uWaterWaveParams.y);
        float freq = max(0.01, uWaterWaveParams.z);

        float ph1 = hitP.x * freq + time * 1.15;
        float ph2 = hitP.z * (freq * 1.37) - time * 0.85;
        float ph3 = (hitP.x + hitP.z) * (freq * 1.73) + time * 1.45;
        float dHdx = amp * (freq * cos(ph1) + 0.35 * (freq * 1.73) * cos(ph3));
        float dHdz = amp * (-0.55 * (freq * 1.37) * sin(ph2) + 0.35 * (freq * 1.73) * cos(ph3));
        vec3 geomN = (rd.y < 0.0) ? vec3(0.0, 1.0, 0.0) : vec3(0.0, -1.0, 0.0);
        vec3 waveN = normalize(vec3(-dHdx, (rd.y < 0.0) ? 1.0 : -1.0, -dHdz));
        outN = normalize(mix(geomN, waveN, 0.85));
        outT = tW;
        return true;
    }

    float start = tMin, end = tMax;
    if (abs(rd.y) > 1e-7)
    {
        vec2 slab = (vec2(-bound, bound) + (uWaterPlane.x - ro.y)) / rd.y;
        start = max(start, min(slab.x, slab.y));
        end = min(end, max(slab.x, slab.y));
    }
    else if (abs(ro.y - uWaterPlane.x) > bound)
        return false;
    if (start >= end)
        return false;

    // Bracket the first sign change in either direction, including grazing rays that
    // never meet the mean plane. Concentrate samples near the origin on long rays.
    float lo = start;
    float hi = start;
    float prev = PtWaterDistance(ro + rd * lo);
    float next = 0.0;
    float span = end - start;
    float horizontalSpeed = length(rd.xz);
    int steps = int(clamp(ceil(span * horizontalSpeed * 4.0), 1.0, 48.0));
    // Allow two meters of rise per horizontal meter in the filtered FFT.
    // Analytic waves and local overrides can be much steeper.
    float slope = 2.0 * max(1.0, uWaveShape.y);
    bool directFFT = PtUsesDirectFFT();
    float stride = directFFT ? 1.0 / (abs(rd.y) + slope * horizontalSpeed) : 0.0;
    bool bracketed = false;
    int i = 0;
    while (i < steps)
    {
        // A rounded slab entry may only have a distance to the mean plane.
        i = PtOceanMarchStep(i, steps, lo - start, span, prev, i == 0 && start > tMin ? 0.0 : stride);
        float f = float(i) / float(steps);
        hi = start + span * (span > 12.0 ? f * f * f : f);
        next = PtWaterDistance(ro + rd * hi);
        if (prev == 0.0 || next == 0.0 || (prev < 0.0) != (next < 0.0))
        {
            if (prev == 0.0)
                hi = lo;
            else if (next == 0.0)
                lo = hi;
            bracketed = true;
            break;
        }
        lo = hi;
        prev = next;
    }
    if (!bracketed)
        return false;

    // Rays find the first crossing on different steps. Let the lanes rejoin before
    // the wave samples for refinement and the normal.
    for (int j = 0; j < 20 && hi - lo > 0.0002; ++j)
    {
        float mid = directFFT ? PtOceanRefineStep(lo, hi, prev, next, j) : 0.5 * (lo + hi);
        float gap = PtWaterDistance(ro + rd * mid);
        if (directFFT && abs(gap) <= 1e-5)
        {
            lo = hi = mid;
            break;
        }
        if ((gap < 0.0) == (prev < 0.0))
        {
            lo = mid;
            prev = gap;
        }
        else
        {
            hi = mid;
            next = gap;
        }
    }
    outT = (lo + hi) * 0.5;
    if (outT <= tMin || outT >= tMax)
        return false;
    vec2 p = ro.xz + rd.xz * outT;
    if (directFFT)
    {
        outN = PtDirectFFTNormal(p, rd, outT);
        // A short ripple can tilt past a grazing ray. Keep the shading normal
        // on the side of the interface from which the ray entered the bracket.
        float facing = dot(outN, rd);
        if (prev != 0.0 && facing * sign(prev) >= 0.0)
            outN = normalize(outN - rd * (facing + sign(prev) * 1e-4));
        return true;
    }
    float h = clamp(outT * 0.0002, 0.015, 0.25);
    vec2 dx = vec2(h, 0.0);
    outN = normalize(vec3(PtWaterHeight(p - dx) - PtWaterHeight(p + dx), 2.0 * h,
                          PtWaterHeight(p - dx.yx) - PtWaterHeight(p + dx.yx)));
    return true;
}

bool PtOccludedByOutdoor(vec3 ro, vec3 rd, float maxDist)
{
    if ((uTerrainTextures.w & 1u) == 0u || maxDist <= 0.004)
        return false;
    float tHit;
    vec3 nHit, albHit;
    return PtIntersectTerrainHeightfield(ro, rd, 0.004, maxDist, tHit, nHit, albHit);
}

#endif // GE_PATH_TRACE_OUTDOOR_GLSL
