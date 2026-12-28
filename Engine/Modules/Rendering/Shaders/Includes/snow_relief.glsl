#ifndef GE_SNOW_RELIEF
#define GE_SNOW_RELIEF
// Wind-sculpted leaning drifts, sastrugi ledges, boot-sole SDF, and ragged forward-plowed
// track rims adapted from dxu/wobble-fx (snow/docs/snow/drifts.mjs and snow/docs/snow/tracks.mjs,
// MIT License, Copyright (c) 2026 dxu). See THIRD_PARTY_NOTICES.md.
#include "snow_noise.glsl"

const vec2 kGE_SnowDefaultWind = vec2(0.93, 0.37);

vec2 GE_SnowWindward(vec2 p, vec2 windDir)
{
    vec2 w = dot(windDir, windDir) > 1e-6 ? normalize(windDir) : kGE_SnowDefaultWind;
    return vec2(dot(p, w), dot(p, vec2(-w.y, w.x)));
}

// Slide each hill crest downwind by its own height: long windward ramp, steeper lee slope.
float GE_SnowLeaning(vec2 p, float size, float lean, float seed)
{
    vec2 q = GE_SnowWindward(p, kGE_SnowDefaultWind) / max(size, 0.001) * vec2(0.72, 1.0) + seed;
    float height = GE_SnowLayered(q, 2);
    return GE_SnowLayered(q - vec2(lean * height, 0.0), 2);
}

// Wind-carved sastrugi sheets: shallow windward scoops ending in rounded steps.
float GE_SnowLedges(vec2 p, float height)
{
    vec2 q = GE_SnowWindward(p, kGE_SnowDefaultWind);
    vec2 bend = vec2(GE_SnowLayered(q * 0.6 + 9.0, 2), GE_SnowLayered(q * 0.6 + 31.0, 2));
    float level = height * 5.0 + 2.0 * GE_SnowLayered(q * vec2(0.26, 0.95) + 0.9 * bend, 2)
                + 0.30 * GE_SnowWave(q * vec2(0.9, 2.6) + 5.0);
    float f = fract(level);
    float sheet = floor(level);
    float here = smoothstep(-0.1, 0.5, GE_SnowWave(q * vec2(0.4, 0.7) + sheet * 3.3));
    float down = smoothstep(0.0, 0.68, f);
    float up = smoothstep(0.62, 1.0, f);
    return (up - down) * here;
}

float GE_SnowDrift(vec2 xz)
{
    float carved = smoothstep(0.0, 0.6, GE_SnowLayered(xz * 0.19 + 40.0, 2) + 0.35);
    float relief = 0.62 * GE_SnowLeaning(xz, 6.4, 0.55, 0.0)
                 + 0.17 * GE_SnowLeaning(xz, 2.3, 0.6, 20.0) * (0.4 + 0.6 * carved);
    relief += 0.060 * GE_SnowLedges(xz, relief) * smoothstep(0.20, 0.85, carved);
    relief += 0.025 * GE_SnowLeaning(xz, 0.75, 0.5, 60.0)
            + 0.015 * GE_SnowLayered(xz * 1.3 + 7.0, 2);
#ifdef GE_SNOW_FIELD_SAMPLE
    relief += GE_SnowTrunkHollow(xz, kGE_SnowDefaultWind) * 2.5;
#endif
    return max(0.25, 1.0 + 0.45 * relief);
}

// Signed distance to a boot sole silhouette in sole-local meters (negative inside).
float GE_SnowSoleSdf(vec2 q)
{
    float toe = length(vec2(q.x - 0.006 * (1.0 - q.y * 6.0), max(0.0, abs(q.y - 0.062) - 0.045))) - 0.048;
    float heel = length(vec2(q.x, max(0.0, abs(q.y + 0.098) - 0.018))) - 0.036;
    float arch = max(abs(q.x) - 0.027, abs(q.y + 0.03) - 0.06);
    return min(min(toe, heel), arch);
}

// Returns vec3(heightDeltaMeters, compaction01, looseRim01) for all active boot prints.
vec3 GE_SnowPrintEx(vec3 world)
{
    vec3 fieldTrack = vec3(0.0);
    float fieldMask = 0.0;
#ifdef GE_SNOW_FIELD_SAMPLE
    fieldMask = GE_SampleSnowTrackField(world, fieldTrack);
#endif
    float press = 0.0;
    float rim = 0.0;
    float compaction = 0.0;
    float looseRim = 0.0;
    if (fieldMask < 0.999)
    {
        for (int i = 0; i < int(Light.uSnowOptics.z); ++i)
        {
            vec4 mark = Light.uSnowPrints[i];
            vec3 d = world - mark.xyz;
            if (dot(d.xz, d.xz) > 0.11 || abs(d.y) > 0.8)
                continue;
            float a = floor(mark.w) * 0.09817477;
            vec2 f = vec2(sin(a), cos(a));
            vec2 q = vec2(dot(d.xz, vec2(f.y, -f.x)), dot(d.xz, f));
            float relief = fract(mark.w) * (1.0 - smoothstep(0.24, 0.8, abs(d.y)));
            float edge = GE_SnowSoleSdf(q) + 0.006 * GE_SnowWave(world.xz * 13.0) + 0.0012 * GE_SnowWave(world.xz * 41.0);
            float ahead = smoothstep(0.0, 0.16, q.y);
            if (edge < 0.0)
            {
                float inside = smoothstep(0.0, -0.016, edge);
                float tread = 1.0 - 0.085 * smoothstep(0.0, 0.5, sin(q.y * 260.0 + 2.2 * abs(q.x) * 60.0))
                            * smoothstep(0.0, -0.010, edge);
                press = max(press, relief * inside * tread);
                compaction = max(compaction, inside * smoothstep(0.0, 0.05, relief));
            }
            else if (edge < 0.13)
            {
                float rough = 0.30 + 1.15 * smoothstep(-0.5, 0.6, GE_SnowLayered(world.xz * 3.6, 3))
                            + 0.30 * GE_SnowLayered(world.xz * 11.0, 3);
                float roughPos = max(0.0, rough);
                float outward = edge / (0.026 + 0.022 * ahead);
                float ragged = 0.25 + 0.55 * min(1.7, roughPos * roughPos)
                             + 0.7 * max(0.0, GE_SnowLayered(world.xz * 34.0, 2));
                ragged *= smoothstep(0.13, 0.035, edge + 0.03 * GE_SnowLayered(world.xz * 9.0, 2));
                float lip = (0.14 + 0.24 * ahead) * outward * exp(1.0 - outward) * ragged;
                rim = max(rim, relief * lip);
                looseRim = max(looseRim, clamp(0.60 * exp(-outward * 0.7) * ragged * smoothstep(0.0, 0.03, relief), 0.0, 1.0));
            }
        }
    }
    vec3 analytic = vec3(rim - press, compaction, looseRim);
    return mix(analytic, fieldTrack, fieldMask);
}

// A boot's sole displaces a shallow ragged lip of snow. Keep the impression at the contact elevation.
float GE_SnowPrint(vec3 world)
{
    return GE_SnowPrintEx(world).x;
}
#endif
