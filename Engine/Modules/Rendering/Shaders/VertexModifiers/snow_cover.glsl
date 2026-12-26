// @deformationEnvelope 0.8
#include "Includes/snow_noise.glsl"

vec3 ModifyVertex(vec3 position, InstanceData inst)
{
    float depth = Light.uSnowCover.x * Light.uSnowOptics.w;
    if (depth <= 0.012)
        return vec3(0);
    vec3 world = vec3(inst.sector) * GE_SECTOR_SIZE + (inst.modelMatrix * vec4(position, 1.0)).xyz;
    float growth = clamp((depth - 0.012) / 0.168, 0.0, 2.0);
    float variation = 0.94 + GE_SnowNoise(world.xz * 2.8) * 0.12;
    vec3 delta = vec3(0.0, aUV0.x * (growth * variation - 1.0), 0.0);
#ifdef HAS_COLOR
    delta.xz = (2.0 * aColor.xy - 1.0) * (min(1.18, sqrt(growth)) - 1.0);
#endif
    return position + inverse(mat3(inst.modelMatrix)) * delta;
}
