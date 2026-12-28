// @deformationEnvelope 0.8
// Layered snow-cap displacement with live persistent track-field indentation adapted from
// dxu/wobble-fx (snow/docs/snow/tracks.mjs, MIT License, Copyright (c) 2026 dxu).
// See THIRD_PARTY_NOTICES.md.
#ifdef GE_SNOW_FIELD_VERTEX
#ifndef GE_STAGE_VERTEX
#define GE_STAGE_VERTEX
#endif
#include "Includes/bindless_textures.glsl"
#include "Includes/snow_field.glsl"
#define GE_SNOW_FIELD_SAMPLE
#endif
#include "Includes/snow_noise.glsl"
#ifdef GE_SNOW_FIELD_VERTEX
#include "Includes/snow_relief.glsl"
#endif

vec3 ModifyVertex(vec3 position, InstanceData inst)
{
    float depth = Light.uSnowCover.x * Light.uSnowOptics.w;
    if (depth <= 0.012)
        return position;
    vec3 world = vec3(inst.sector) * GE_SECTOR_SIZE + (inst.modelMatrix * vec4(position, 1.0)).xyz;
    float growth = clamp((depth - 0.012) / 0.168, 0.0, 2.0);
    if (aUV0.y > 0.5)
    {
        for (int i = 0; i < 4; ++i)
        {
            vec4 release = Light.uSnowReleases[i];
            if (release.w <= 0.0)
                continue;
            float age = release.w - 1.0;
            float loss = smoothstep(0.0, 0.17, age) * (1.0 - smoothstep(1.1, 2.4, age));
            growth *= 1.0 - loss * (1.0 - smoothstep(0.14, 0.47, distance(release.xyz, world)));
        }
    }
    float variation = 1.0 + 0.10 * GE_SnowLayered(world.xz * 2.2, 2) + 0.03 * GE_SnowWave(world.xz * 5.7 + 11.0);
    float trackDelta = 0.0;
#ifdef GE_SNOW_FIELD_VERTEX
    trackDelta = GE_SnowPrintEx(world).x * Light.uSnowOptics.w;
#endif
    vec3 delta = vec3(0.0, aUV0.x * (growth * variation - 1.0) + trackDelta, 0.0);
#ifdef HAS_COLOR
    delta.xz = (2.0 * aColor.xy - 1.0) * (min(1.18, sqrt(growth)) - 1.0);
#endif
    delta *= min(1.0, 0.799 / max(length(delta), 0.001));
    return position + inverse(mat3(inst.modelMatrix)) * delta;
}
