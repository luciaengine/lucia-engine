#ifndef GE_SNOW_CRYSTAL
#define GE_SNOW_CRYSTAL
// Prismatic rainbow spectrum and Henyey-Greenstein scattering phase adapted from dxu/wobble-fx
// (snow/docs/snow/sparkle.mjs and snow/docs/snow/airborne.mjs, MIT License, Copyright (c) 2026 dxu).
// See THIRD_PARTY_NOTICES.md.

// Fold six primary arms onto one axis. Pairs of smaller branches leave it at 60 degrees.
float GE_SnowCrystal(vec2 p, float angle, float seed, float softness)
{
    float radius = length(p);
    float sector = abs(mod(atan(p.y, p.x + 0.00001) + angle + 0.523599, 1.047198) - 0.523599);
    vec2 arm = radius * vec2(cos(sector), sin(sector));
    float branches = 5.0 + floor(4.0 * seed);
    float phase = (arm.x - arm.y * 0.57735) * branches;
    float rib = abs(fract(phase + 0.5) - 0.5) / branches;
    float span = 0.22 * (1.0 - smoothstep(0.52, 1.0, arm.x)) * (0.77 + 0.23 * cos(floor(phase + 0.5) * 3.1));
    float vein = min(arm.y * 0.64, max(rib, arm.y - span));
    float edge = 0.012 + 0.009 * seed;
    return (1.0 - smoothstep(edge, edge + softness, vein)) * (1.0 - smoothstep(0.86, 1.0, radius));
}

// Spectral dispersion tint for prismatic ice-crystal glints.
vec3 GE_SnowRainbow(float x)
{
    return clamp(1.5 - abs(4.0 * vec3(x) - vec3(1.0, 2.0, 3.0)), 0.0, 1.0);
}

// Henyey-Greenstein scattering phase function (1 = isotropic).
float GE_SnowHenyeyGreenstein(float cosTheta, float g)
{
    float g2 = g * g;
    float denom = max(1.0 + g2 - 2.0 * g * cosTheta, 1e-4);
    return (1.0 - g2) / pow(denom, 1.5);
}

// Bounded forward-scattering response for airborne flakes and blowing powder.
float GE_SnowAirPhase(float cosTheta, float g)
{
    return min(1.1, GE_SnowHenyeyGreenstein(cosTheta, g) * 0.105 + 0.07);
}
#endif
