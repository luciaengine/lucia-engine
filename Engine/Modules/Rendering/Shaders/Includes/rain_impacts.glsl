#ifndef GE_RAIN_IMPACTS_GLSL
#define GE_RAIN_IMPACTS_GLSL
#include "integer_hash.glsl"
const float GE_RAIN_CELL_SIZE = 0.60;
float GE_RainHash(vec2 p)
{
    vec2 wholeF = floor(p);
    ivec2 whole = ivec2(wholeF);
    uvec2 fracQ = uvec2(floor((p - wholeF) * 1024.0 + 0.5));
    uint h = GE_HashU32(uint(whole.x) ^ (fracQ.x * 0x27D4EB2Du));
    h = GE_HashU32(h ^ (uint(whole.y) * 0x9E3779B9u) ^ (fracQ.y * 0x165667B1u));
    return GE_HashUnit(h);
}
vec2 GE_RainCenter(vec2 id)
{
    uint h = uint(int(id.x)) * 1664525u ^ uint(int(id.y)) * 1013904223u;
    h ^= h >> 16u;
    vec2 jitter = vec2(h & 65535u, (h >> 16u) & 65535u) / 65535.0;
    return (id + 0.15 + 0.70 * jitter) * GE_RAIN_CELL_SIZE;
}
struct GE_RainImpact
{
    vec2 center;
    float phase;
    float cycle;
    float secondsSinceImpact;
    float rate;
};
GE_RainImpact GE_SampleRainImpact(vec2 id, float seconds, float speed)
{
    float seed = GE_RainHash(id + 73.1);
    float rate = max((0.65 + seed * 0.45) * speed, 0.001);
    float clock = seconds * rate + seed * 19.0;
    GE_RainImpact impact;
    impact.center = GE_RainCenter(id);
    impact.phase = fract(clock);
    impact.cycle = floor(clock);
    impact.secondsSinceImpact = impact.phase / rate;
    impact.rate = rate;
    return impact;
}
// Only layer zero leaves a ring. Its incoming streak targets the next
// cycle, then both the crown and the surface read the just-landed cycle.
GE_RainImpact GE_PrimaryRainImpact(vec2 id, float seconds)
{
    return GE_SampleRainImpact(id, seconds, 0.95);
}
float GE_RainDiameterFactor(vec2 seed, float cycle)
{
    return mix(0.7, 1.3, GE_RainHash(seed + cycle));
}
float GE_RainActive(vec2 id, float cycle, float intensity)
{
    return intensity > 0.0 ? step(GE_RainHash(id + cycle + 41.0), intensity) : 0.0;
}
#endif
