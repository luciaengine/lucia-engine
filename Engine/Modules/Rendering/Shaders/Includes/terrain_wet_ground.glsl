// The ground's response to surface wetness (Light.uClimate.y), shared by the ground (cbt_surface.glsl)
// and the blade root (terrain_grass_surface.glsl), so a wet blade base and the wet ground beside it
// take the same colour and the same change of gloss.
//
// Two stages, in the order rain soaks ground:
//   * Soak. Water fills the pores of a porous ground first. Light then reflects inside the water
//     around each grain more often before it leaves, so the grain absorbs more of it. A dark grain
//     loses a larger share than a bright one, and each colour channel loses by its own albedo, so wet
//     ground is darker and more saturated. A soaked channel keeps kTerrainWetDarkAlbedoRatio of its
//     dry albedo at albedo 0, rising to all of it at albedo 1; measured wet soils keep about half to
//     two thirds of their dry reflectance. The soak is complete at kTerrainWetSoakFull.
//   * Film. Above kTerrainWetFilmStart, water stands on the grains and smooths the surface. A porous
//     ground takes the water in and forms less film than a compact one. The soak alone does not
//     change the roughness: the grains keep their shape until water stands on them.
//
// Porosity comes from the material's roughness value: rough natural ground (soil, sand, gravel) is
// porous, smooth ground (polished rock, ice, a road) is not, and metal is not.
//
// The literals carry the `f` suffix and the block reads components rather than swizzles because it
// is lifted verbatim into the host tests (GlslShim.h).

#ifndef GE_TERRAIN_WET_GROUND_GLSL
#define GE_TERRAIN_WET_GROUND_GLSL

// GE_SHARED_TERRAIN_WET_GROUND_BEGIN
// Wetness at which the pores are full and the darkening is complete.
const float kTerrainWetSoakFull = 0.6f;
// Wetness where a water film starts to form on the grains.
const float kTerrainWetFilmStart = 0.3f;
// The share of its dry albedo a soaked channel of albedo 0 keeps.
const float kTerrainWetDarkAlbedoRatio = 0.5f;
// The roughness a full water film levels the ground to.
const float kTerrainWetFilmRoughness = 0.2f;
// The film a fully porous ground forms, against 1 for a compact one. Soaked soil with no standing
// water keeps a faint sheen: its flat, even film would otherwise glare toward a low sun.
const float kTerrainWetPorousFilmShare = 0.1f;

// The porosity of a ground material from its roughness value and its metallic share.
float TerrainWetPorosity(float roughness, float metallic)
{
    return smoothstep(0.3f, 0.8f, roughness) * (1.0f - clamp(metallic, 0.0f, 1.0f));
}

// The share of the soak reached at this wetness.
float TerrainWetSoak(float wetness)
{
    return clamp(wetness / kTerrainWetSoakFull, 0.0f, 1.0f);
}

// One albedo channel, wet. `amount` is soak x porosity x the terrain's Wet Darkening.
float TerrainWetAlbedoChannel(float albedo, float amount)
{
    float ratio = mix(kTerrainWetDarkAlbedoRatio, 1.0f, clamp(albedo, 0.0f, 1.0f));
    return albedo * mix(1.0f, ratio, clamp(amount, 0.0f, 1.0f));
}

// The ground's albedo at `wetness`. `darkening` is the terrain's Wet Darkening (1 = physical).
vec3 TerrainWetAlbedo(vec3 albedo, float wetness, float porosity, float darkening)
{
    float amount = TerrainWetSoak(wetness) * porosity * darkening;
    return vec3(TerrainWetAlbedoChannel(albedo.x, amount), TerrainWetAlbedoChannel(albedo.y, amount),
                TerrainWetAlbedoChannel(albedo.z, amount));
}

// The ground's roughness at `wetness`. `gloss` is the terrain's Wet Gloss (1 = physical).
float TerrainWetRoughness(float roughness, float wetness, float porosity, float gloss)
{
    float film = smoothstep(kTerrainWetFilmStart, 1.0f, wetness) * mix(1.0f, kTerrainWetPorousFilmShare, porosity);
    return mix(roughness, min(roughness, kTerrainWetFilmRoughness), clamp(film * gloss, 0.0f, 1.0f));
}
// GE_SHARED_TERRAIN_WET_GROUND_END

#endif // GE_TERRAIN_WET_GROUND_GLSL
