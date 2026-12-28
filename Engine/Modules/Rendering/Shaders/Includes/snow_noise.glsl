#ifndef GE_SNOW_NOISE
#define GE_SNOW_NOISE
// Quintic Perlin wave and rotated FBM helpers adapted from dxu/wobble-fx
// (snow/docs/noise.mjs, MIT License, Copyright (c) 2026 dxu). See THIRD_PARTY_NOTICES.md.
// Cell seeding and random sampling reuse Lucia's integer hash (integer_hash.glsl).
#include "integer_hash.glsl"

float GE_SnowHash(vec2 p)
{
    ivec2 c = ivec2(floor(p));
    return GE_HashUnit(GE_HashU32(uint(c.x) * 0x9E3779B9u ^ uint(c.y) * 0x85EBCA6Bu));
}

float GE_SnowNoise(vec2 p)
{
    vec2 k = floor(p);
    vec2 f = smoothstep(vec2(0), vec2(1), fract(p));
    return mix(mix(GE_SnowHash(k), GE_SnowHash(k + vec2(1,0)), f.x),
               mix(GE_SnowHash(k + vec2(0,1)), GE_SnowHash(k + vec2(1)), f.x), f.y);
}

uint GE_SnowCellSeed(ivec2 cell)
{
    return GE_HashU32(uint(cell.x) + GE_HashU32(uint(cell.y) + 0x9E3779B9u));
}

float GE_SnowRand(inout uint seed)
{
    seed = GE_HashU32(seed + 0x9E3779B9u);
    return float(seed >> 8u) / 16777216.0;
}

vec2 GE_SnowRand2(ivec2 cell)
{
    uint seed = GE_SnowCellSeed(cell);
    float x = GE_SnowRand(seed);
    return vec2(x, GE_SnowRand(seed));
}

// Quintic Perlin gradient noise in approximately [-1, 1].
float GE_SnowWave(vec2 p)
{
    ivec2 cell = ivec2(floor(p));
    vec2 f = fract(p);
    vec2 blend = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    float a00 = 6.2831853 * GE_SnowRand2(cell).x;
    float a10 = 6.2831853 * GE_SnowRand2(cell + ivec2(1, 0)).x;
    float a01 = 6.2831853 * GE_SnowRand2(cell + ivec2(0, 1)).x;
    float a11 = 6.2831853 * GE_SnowRand2(cell + ivec2(1, 1)).x;
    float c00 = dot(vec2(cos(a00), sin(a00)), f);
    float c10 = dot(vec2(cos(a10), sin(a10)), f - vec2(1.0, 0.0));
    float c01 = dot(vec2(cos(a01), sin(a01)), f - vec2(0.0, 1.0));
    float c11 = dot(vec2(cos(a11), sin(a11)), f - vec2(1.0, 1.0));
    return 1.5 * mix(mix(c00, c10, blend.x), mix(c01, c11, blend.x), blend.y);
}

// Rotated multi-octave FBM over GE_SnowWave.
float GE_SnowLayered(vec2 p, int count)
{
    float sum = 0.0;
    float share = 0.5;
    const mat2 rotate = mat2(1.62, 1.18, -1.18, 1.62);
    for (int i = 0; i < count; ++i)
    {
        sum += share * GE_SnowWave(p);
        p = rotate * p + 17.3;
        share *= 0.5;
    }
    return sum;
}

#endif
