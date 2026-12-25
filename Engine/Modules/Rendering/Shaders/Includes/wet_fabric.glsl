// Two-stage wet fabric response shared by adapter_forward.glsl and host tests (GlslShim.h).
//
// Stage 1 (weave soak): water wicks into porous fibers early and darkens dyed weave across
// evaporation long after rainfall stops.
// Stage 2 (surface film): standing water forms on the outer weave during active rain and
// evaporates quickly once rain ceases, leaving the darker damp weave behind.

#ifndef GE_WET_FABRIC_GLSL
#define GE_WET_FABRIC_GLSL

// GE_SHARED_WET_FABRIC_BEGIN
float GE_WetFabricWeaveSoak(float wetness, float porosity)
{
    float w = clamp(wetness, 0.0f, 1.0f);
    float p = clamp(porosity, 0.0f, 1.0f);
    return clamp(smoothstep(0.0f, 0.55f, w) * p, 0.0f, 1.0f);
}

float GE_WetFabricSurfaceFilm(float wetness, float rainRate)
{
    float w = clamp(wetness, 0.0f, 1.0f);
    float r = clamp(rainRate, 0.0f, 1.0f);
    return smoothstep(0.45f, 0.95f, w) * mix(0.25f, 1.0f, r);
}

// Per-channel porous weave darkening: lower-albedo dye channels lose a larger relative share
// than bright channels, increasing saturation when soaked. Bit-exact no-op when soak is 0.
float GE_WetFabricAlbedoChannel(float channel, float soak)
{
    float ratio = mix(0.38f, 0.92f, clamp(channel, 0.0f, 1.0f));
    return channel * mix(1.0f, ratio, clamp(soak, 0.0f, 1.0f));
}

vec3 GE_WetFabricAlbedo(vec3 albedo, float soak)
{
    float s = clamp(soak, 0.0f, 1.0f);
    if (s <= 0.0f)
        return albedo;
    return vec3(GE_WetFabricAlbedoChannel(albedo.x, s),
                GE_WetFabricAlbedoChannel(albedo.y, s),
                GE_WetFabricAlbedoChannel(albedo.z, s));
}

// Soak alone slightly smooths swollen fibers while keeping the matte weave intact;
// an active surface water film levels the specular lobe toward water.
float GE_WetFabricRoughness(float roughness, float soak, float film)
{
    float s = clamp(soak, 0.0f, 1.0f);
    float f = clamp(film, 0.0f, 1.0f);
    float soakedRoughness = mix(roughness, roughness * 0.92f, s);
    return mix(soakedRoughness, min(soakedRoughness, 0.14f), f);
}

vec3 GE_WetFabricSheenTint(vec3 sheenColor, float soak)
{
    float s = clamp(soak, 0.0f, 1.0f);
    if (s <= 0.0f)
        return sheenColor;
    float scale = mix(1.0f, 0.25f, s);
    return vec3(sheenColor.x * scale, sheenColor.y * scale, sheenColor.z * scale);
}

float GE_WetFabricSheenRoughness(float sheenRoughness, float soak)
{
    float s = clamp(soak, 0.0f, 1.0f);
    return mix(sheenRoughness, max(sheenRoughness * 0.65f, 0.15f), s);
}
// GE_SHARED_WET_FABRIC_END

#endif // GE_WET_FABRIC_GLSL
