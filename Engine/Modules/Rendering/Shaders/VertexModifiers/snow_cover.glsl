// @deformationEnvelope 0.8
#include "Includes/snow_noise.glsl"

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
    float variation = 0.94 + GE_SnowNoise(world.xz * 2.8) * 0.12;
    vec3 delta = vec3(0.0, aUV0.x * (growth * variation - 1.0), 0.0);
#ifdef HAS_COLOR
    delta.xz = (2.0 * aColor.xy - 1.0) * (min(1.18, sqrt(growth)) - 1.0);
#endif
    delta *= min(1.0, 0.799 / max(length(delta), 0.001));
    return position + inverse(mat3(inst.modelMatrix)) * delta;
}
