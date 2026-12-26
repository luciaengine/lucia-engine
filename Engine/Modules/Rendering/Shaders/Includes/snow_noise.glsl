#ifndef GE_SNOW_NOISE
#define GE_SNOW_NOISE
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

#endif
