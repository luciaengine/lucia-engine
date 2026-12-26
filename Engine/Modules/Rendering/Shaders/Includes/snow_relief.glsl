#ifndef GE_SNOW_RELIEF
#define GE_SNOW_RELIEF
#include "snow_noise.glsl"

float GE_SnowDrift(vec2 xz)
{
    vec2 q = mat2(0.8, 0.6, -0.6, 0.8) * xz;
    return 0.74 + 0.43 * GE_SnowNoise(q * vec2(0.35, 0.7)) + 0.13 * GE_SnowNoise(q * vec2(1.3, 3.8));
}

// A boot's sole displaces a shallow lip of snow. Keep the impression at the contact elevation.
float GE_SnowPrint(vec3 world)
{
    float press = 0.0;
    float rim = 0.0;
    for (int i = 0; i < int(Light.uSnowOptics.z); ++i)
    {
        vec4 mark = Light.uSnowPrints[i];
        vec3 d = world - mark.xyz;
        if (dot(d.xz, d.xz) > 0.068 || abs(d.y) > 0.8)
            continue;
        float a = floor(mark.w) * 0.09817477;
        vec2 f = vec2(sin(a), cos(a));
        vec2 p = vec2(dot(d.xz, vec2(f.y,-f.x)), dot(d.xz, f));
        float toe = length((p - vec2(0.0,0.048)) / vec2(0.064,0.105));
        float heel = length((p + vec2(0.0,0.083)) / vec2(0.05,0.066));
        float edge = min(toe, heel);
        float relief = fract(mark.w) * (1.0 - smoothstep(0.24, 0.8, abs(d.y)));
        float tread = 0.93 + 0.07 * cos((p.y + abs(p.x) * 0.45) * 220.0);
        press = max(press, relief * (1.0 - smoothstep(0.72, 1.10, edge)) * tread);
        // The toe plows loose snow forward and the sides squeeze out smaller ridges.
        float ridge = (1.0 - smoothstep(0.0, 0.54, abs(edge - 1.22))) * smoothstep(0.83, 1.15, edge);
        float mound = length((p - vec2(0.0, 0.174)) / vec2(0.09, 0.069));
        float pushed = 0.32 * (1.0 - smoothstep(0.1, 1.0, mound));
        rim = max(rim, relief * (0.22 * ridge + pushed) * (0.87 + 0.13 * sin(59.0 * p.x + 37.0 * p.y)));
    }
    return rim - press;
}
#endif
