// Shared Storm Meadow coastal dune heightfield, surface normal, and wind-gust wave functions.

#ifndef GE_SPLAT_STORM_MEADOW_COMMON_GLSL
#define GE_SPLAT_STORM_MEADOW_COMMON_GLSL

#include "splat_common.glsl"

const vec2 kMeadowMinXZ = vec2(-104.0, -56.0);
const vec2 kMeadowMaxXZ = vec2( 104.0,  56.0);
const vec2 kMeadowSpanXZ = kMeadowMaxXZ - kMeadowMinXZ;

float StormMeadowShoreZ(float x)
{
    return 44.0 + 7.5 * sin(x * 0.038 + 0.6) + 4.5 * cos(x * 0.075 - 0.9);
}

float StormMeadowHeight(vec2 xz, float heightScale)
{
    // Sculpted rolling coastal dunes framing an open central saddle overlooking the storm sea (+Z):
    // prominent foreground-left swell, dramatic midground-right sunlit headland crest,
    // and distant left coastal bluff.
    vec2 dLeftFore = (xz - vec2(-26.0, -14.0)) / vec2(34.0, 22.0);
    float hLeftFore = 7.8 * exp(-dot(dLeftFore, dLeftFore));

    vec2 dRightCrest = (xz - vec2(22.0, 12.0)) / vec2(34.0, 22.0);
    float hRightCrest = 11.4 * exp(-dot(dRightCrest, dRightCrest));

    vec2 dFarRight = (xz - vec2(68.0, 6.0)) / vec2(36.0, 26.0);
    float hFarRight = 8.6 * exp(-dot(dFarRight, dFarRight));

    vec2 dLeftMid = (xz - vec2(-42.0, 16.0)) / vec2(32.0, 20.0);
    float hLeftMid = 8.8 * exp(-dot(dLeftMid, dLeftMid));

    vec2 dFarLeft = (xz - vec2(-82.0, 8.0)) / vec2(34.0, 26.0);
    float hFarLeft = 7.4 * exp(-dot(dFarLeft, dFarLeft));

    // Organic wind-carved dune hollows and undulations.
    float fbmBroad = GeSplatFbm2D(xz * 0.026 + vec2(3.7, 1.9));
    float fbmMid = GeSplatFbm2D(xz * 0.062 + vec2(8.1, 4.4));
    float fbmFine = GeSplatFbm2D(xz * 0.13 + vec2(14.3, 6.1));
    float baseElevation = 2.4 + (fbmBroad - 0.5) * 4.2 + (fbmMid - 0.5) * 2.0 + (fbmFine - 0.5) * 0.7;

    float h = baseElevation + hLeftFore + hRightCrest + hFarRight + hLeftMid + hFarLeft;

    // Natural curved coastal bluff sloping cleanly down to sea level (y = 0) along +Z.
    float shoreZ = StormMeadowShoreZ(xz.x);
    float shoreFade = 1.0 - smoothstep(shoreZ - 26.0, shoreZ + 4.0, xz.y);
    return max(-0.15, h * shoreFade * heightScale);
}

vec3 StormMeadowNormal(vec2 xz, float heightScale)
{
    const float eps = 0.75;
    float hL = StormMeadowHeight(xz - vec2(eps, 0.0), heightScale);
    float hR = StormMeadowHeight(xz + vec2(eps, 0.0), heightScale);
    float hD = StormMeadowHeight(xz - vec2(0.0, eps), heightScale);
    float hU = StormMeadowHeight(xz + vec2(0.0, eps), heightScale);
    return normalize(vec3(hL - hR, 2.0 * eps, hD - hU));
}

// Local ridge convexity [0 = shadowed hollow, 1 = exposed sunlit crest].
float StormMeadowRidgeAO(vec2 xz, float hCenter, float heightScale)
{
    const float r = 3.2;
    float hAvg = 0.25 * (
        StormMeadowHeight(xz + vec2(r, 0.0), heightScale) +
        StormMeadowHeight(xz - vec2(r, 0.0), heightScale) +
        StormMeadowHeight(xz + vec2(0.0, r), heightScale) +
        StormMeadowHeight(xz - vec2(0.0, r), heightScale));
    float convexity = clamp((hCenter - hAvg) * 0.85 + 0.5, 0.0, 1.0);
    float elev = clamp((hCenter - 1.2) / max(10.0 * heightScale, 1.0), 0.0, 1.0);
    return clamp(convexity * 0.55 + elev * 0.45, 0.0, 1.0);
}

// Travelling storm cloud shadow & sunlight break factor across the meadow [0.35 .. 1.32].
float StormMeadowSunBreak(vec2 xz, vec2 windDir, float t)
{
    vec2 drift = xz * 0.020 - windDir * (t * 0.075);
    float clouds = GeSplatFbm2D(drift + vec2(2.4, 5.1));
    float ridgeSun = smoothstep(0.30, 0.74, clouds);
    return mix(0.38, 1.30, ridgeSun);
}

// Multi-scale travelling wind gust field: returns (gustStrength [0..1.5], lateralCurl [-1..1]).
vec2 StormMeadowGustField(vec2 xz, vec2 windDir, float t, float turbulence, float gustFreq, float gustScale)
{
    float invScale = 1.0 / max(gustScale, 8.0);
    vec2 advect = xz * invScale * 2.2 - windDir * (t * 0.34 * max(gustFreq, 0.1));
    float warp = GeSplatFbm2D(advect + vec2(4.2, 8.7));

    float phase = dot(xz, windDir) * 0.11 - t * (1.95 * max(gustFreq, 0.1)) + warp * 4.4;
    float primaryWave = 0.5 + 0.5 * sin(phase);
    primaryWave = pow(primaryWave, 1.45);

    vec2 eddyCoord = xz * 0.072 - windDir * (t * 0.58) + vec2(warp * 1.9, -warp * 1.3);
    float eddy = GeSplatFbm2D(eddyCoord);

    float gust = mix(0.18, 1.35, clamp(primaryWave * 0.68 + eddy * (0.34 + 0.44 * turbulence), 0.0, 1.0));
    float curl = (eddy - 0.5) * 2.0 * (0.35 + 0.65 * turbulence);
    return vec2(gust, curl);
}

// Quaternion rotating +Y onto unit normal n (w, x, y, z).
vec4 StormMeadowQuatAlignUp(vec3 n)
{
    vec3 up = vec3(0.0, 1.0, 0.0);
    float d = clamp(dot(up, n), -1.0, 1.0);
    if (d > 0.9995)
        return vec4(1.0, 0.0, 0.0, 0.0);
    if (d < -0.9995)
        return vec4(0.0, 1.0, 0.0, 0.0);
    vec3 axis = normalize(cross(up, n));
    return GeSplatQuatFromAxisAngle(axis, acos(d));
}

#endif // GE_SPLAT_STORM_MEADOW_COMMON_GLSL
