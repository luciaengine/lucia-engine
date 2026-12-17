// Outdoor world intersection helpers for native hardware path tracing:
// - CBT heightfield terrain raymarch + binary refinement + bindless height/normal/color sampling
// - Ocean surface plane intersection + multi-octave Gerstner micro-normal perturbation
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
    return normalize(vec3(hL - hR, 2.0 * min(epsXZ.x, epsXZ.y), hD - hU));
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

bool PtIntersectOceanWater(vec3 ro, vec3 rd, float tMin, float tMax,
                           out float outT, out vec3 outN)
{
    outT = tMax;
    outN = vec3(0.0, 1.0, 0.0);
    if (uWaterPlane.w <= 0.5 || abs(rd.y) < 1e-5)
        return false;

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

bool PtOccludedByOutdoor(vec3 ro, vec3 rd, float maxDist)
{
    if ((uTerrainTextures.w & 1u) == 0u || maxDist <= 0.004)
        return false;
    float tHit;
    vec3 nHit, albHit;
    return PtIntersectTerrainHeightfield(ro, rd, 0.004, maxDist, tHit, nHit, albHit);
}

#endif // GE_PATH_TRACE_OUTDOOR_GLSL
