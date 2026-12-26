#ifndef GE_WINTER_ICE
#define GE_WINTER_ICE
#include "snow_noise.glsl"

// Distance to the bisector of the two closest crystal seeds.
float GE_IceSeam(vec2 p)
{
    vec2 cell = floor(p);
    vec2 f = fract(p);
    float closest = 8.0;
    float nextClosest = 8.0;
    for (int j = -1; j <= 1; ++j)
    for (int i = -1; i <= 1; ++i)
    {
        vec2 offset = vec2(i,j);
        ivec2 id = ivec2(cell + offset);
        uint key = GE_HashU32(uint(id.x) ^ uint(id.y) * 0x9E3779B9u);
        vec2 seed = vec2(GE_HashUnit(key), GE_HashUnit(GE_HashU32(key)));
        vec2 d = offset + 0.18 + 0.64 * seed - f;
        float r = dot(d,d);
        nextClosest = min(nextClosest, max(closest,r));
        closest = min(closest,r);
    }
    return sqrt(nextClosest) - sqrt(closest);
}

vec3 GE_IceColor(vec2 p, float depth, out float powder)
{
    vec2 warp = vec2(GE_SnowNoise(p * 1.65), GE_SnowNoise(p.yx * 1.91));
    float bubbles = GE_SnowNoise(p * 64.0);
    vec2 warped = p + 0.13 * warp + 0.019 * GE_SnowNoise(p * 15.0);
    float clouds = 0.49 * GE_SnowNoise(warped * 0.56) + 0.28 * warp.x
                 + 0.15 * GE_SnowNoise(warped * 6.5) + 0.08 * bubbles;
    float vein = (1.0 - smoothstep(0.001, 0.012, GE_IceSeam(warped * vec2(0.52,0.87))))
               * smoothstep(0.27, 0.78, warp.y);
    float hairline = (1.0 - smoothstep(0.0, 0.024, GE_IceSeam(warped * 2.45)))
                   * smoothstep(0.48, 0.8, clouds);
    powder = smoothstep(0.0, 0.065, depth * (0.32 + clouds));
    vec3 clearIce = mix(vec3(0.028,0.094,0.14), vec3(0.44,0.68,0.76), clouds * clouds);
    clearIce += vec3(0.55,0.56,0.51) * (vein + 0.47 * hairline + 0.24 * smoothstep(0.86,1.0,bubbles));
    return mix(clearIce, vec3(0.79,0.86,0.94) * (0.9 + clouds * 0.18), powder);
}
#endif
