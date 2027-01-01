#include "weather_wind_resolve.glsl"
#include "foliage_shadow_sway.glsl"

void GE_PlantWind(InstanceData inst, vec4 strength, float frequency, float useVolumes,
                  out float windMag, out vec2 windDir, out float t, out float offset)
{
    float strengthScale = strength.w;
    mat3 basis = mat3(inst.modelMatrix);
    vec3 basisLenSq = vec3(dot(basis[0], basis[0]),
                           dot(basis[1], basis[1]),
                           dot(basis[2], basis[2]));
    vec3 invBasisLen = inversesqrt(max(basisLenSq, vec3(1e-8)));
    vec3 windVelocity = strength.xyz;
    float speed = max(frequency, 0.0);

    if (useVolumes > 0.5 && GE_WEATHER_LIGHT.uWeatherWindCount.x >= 0.5)
    {
        GE_ResolvedWind baseWind = GE_DefaultWind();
        baseWind.velocity = basis * (windVelocity / strengthScale);
        baseWind.frequency = speed;
        baseWind.gustScale = 1.0;
        vec3 treeWorld = vec3(inst.sector) * GE_SECTOR_SIZE + inst.modelMatrix[3].xyz;
        GE_ResolvedWind resolved = GE_ResolveWeatherWind(treeWorld, baseWind);
        windVelocity = vec3(dot(resolved.velocity, basis[0]),
                            dot(resolved.velocity, basis[1]),
                            dot(resolved.velocity, basis[2])) * invBasisLen * strengthScale;
        speed = resolved.frequency;
    }

    windMag = length(windVelocity);
    windDir = windMag > 1e-4 ? (windVelocity.xz / windMag) : vec2(1.0, 0.0);
    t = inst.deformationTimeSeconds * speed;
    offset = dot(inst.modelMatrix[3].xz, vec2(0.21, 0.33));
}

float GE_PlantSway(vec3 position, float windMag, float wSway, float heightScale, float t, float offset)
{
    float swayAmp = windMag * wSway * min(1.0, heightScale * 0.55);
    float gust = sin(t * 1.72 + offset + dot(position.xz, vec2(0.35, 0.22)));
    return swayAmp * (0.084 + 0.112 * gust + 0.047 * sin(t * 2.45 + position.y + offset));
}

// The two strips meeting at a row must agree even if their cutout widths differ.
// Sample along the centerline, in the unshifted frame, so the trunk stays planted.
vec3 GE_CardWind(InstanceData inst, vec4 bounds, vec3 up, float row, vec4 strength,
                 vec4 params, float useVolumes)
{
    if (strength.w < 0.0001 || GE_FoliageShadowIsStill(inst))
        return vec3(0.0);
    float height = max(params.z, 0.001);
    vec3 point = bounds.xyz + up * (row * bounds.w);
    float h = clamp((point.y - params.w) / height, 0.0, 1.0);
    float weight = h * h * smoothstep(0.28, 0.73, h) * 0.64;
    float magnitude, t, offset;
    vec2 direction;
    GE_PlantWind(inst, strength, params.x, useVolumes, magnitude, direction, t, offset);
    vec2 delta = direction * GE_PlantSway(point, magnitude, weight, height, t, offset);
    return vec3(delta.x, 0.0, delta.y) / max(bounds.w, 0.001);
}
