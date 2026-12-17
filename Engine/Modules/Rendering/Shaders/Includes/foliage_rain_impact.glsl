#ifndef GE_FOLIAGE_RAIN_IMPACT_GLSL
#define GE_FOLIAGE_RAIN_IMPACT_GLSL

#include "integer_hash.glsl"

// Clean-room stochastic raindrop impact cantilever impulse for leaves and grass blades.
// Uses integer hashing on quantized world anchor + per-element seed and returns a signed
// under-damped response in [-1, 1] driven strictly by the view's deformation clock.
float GE_FoliageRainImpact(vec3 anchorWS, float seed, float timeSeconds, float rainIntensity)
{
    float rain = clamp(rainIntensity, 0.0, 1.0);
    if (rain <= 0.001)
        return 0.0;

    ivec3 q = ivec3(floor(anchorWS * 8.0));
    uint seedBits = uint(floor(fract(seed) * 65536.0));
    uint cellHash = GE_HashU32(uint(q.x) * 73856093u ^ uint(q.y) * 19349663u ^
                               uint(q.z) * 83492791u ^ (seedBits * 0x9E3779B9u));

    float h0 = GE_HashUnit(cellHash);
    float h1 = GE_HashUnit(GE_HashU32(cellHash ^ 0xA511E9B3u));
    float rate = mix(0.55, 1.35, h0) * (0.55 + 0.45 * rain);
    float clock = timeSeconds * rate + h1 * 17.0;
    float cycle = floor(clock);
    float tau = fract(clock) / rate;

    float strike = GE_HashUnit(GE_HashU32(uint(cycle) ^ (cellHash * 0x27D4EB2Du)));
    if (strike > clamp(rain * 0.85, 0.0, 1.0))
        return 0.0;

    float rise = smoothstep(0.0, 0.018, tau);
    float decay = exp(-tau * 7.5);
    return clamp(-sin(tau * 22.0) * rise * decay, -1.0, 1.0);
}

#endif // GE_FOLIAGE_RAIN_IMPACT_GLSL
