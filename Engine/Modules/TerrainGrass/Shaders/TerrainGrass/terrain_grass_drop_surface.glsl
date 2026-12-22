// Adapted from maxliebscher/AllWeatherJS (MIT License, Copyright (c) 2026 Max Liebscher and AllWeatherJS contributors).
// Source: https://github.com/maxliebscher/AllWeatherJS/tree/4876307de96e7be156c8932195aa4bba9bb71f4f/demo/woodland/light.js
//
// Surface shader for instanced 3D sphere and hanging teardrop beads on nearby grass blades.
// Uses exact closed-form 2-interface spherical Snell optics shared via allweather_rain_skin.glsl.

#define GE_SURFACE_HAS_CUSTOM_WATER
#include "Includes/water_weather.glsl"
#include "Includes/allweather_rain_skin.glsl"

SurfaceOutput EvaluateSurface(SurfaceInput sIn)
{
    SurfaceOutput o = DefaultSurfaceOutput();
#ifdef GE_SHADES_SCENE_COLOUR
    // Discard droplets sheltered underneath roofs/canopies.
    if (Light.uRainFootprint.z > Light.uRainFootprint.x && GE_SurfaceRainExposure(sIn.positionWS, 0.35) < 0.05)
        discard;

    vec3 n = normalize(sIn.normalWS);
    vec3 v = normalize(sIn.viewDirWS);
    if (dot(v, n) < 0.0)
        n = -n;

    vec3 sunDir = dot(Light.uLightDirWorld.xyz, Light.uLightDirWorld.xyz) > 0.0
                      ? normalize(-Light.uLightDirWorld.xyz)
                      : vec3(0.0, 1.0, 0.0);
    // Convert directional illuminance (lux) to radiance; sky irradiance from IBL is already E / pi.
    vec3 sunRad = max(Light.uLightColorWorld.rgb, vec3(0.0)) * (Light.uLightDirWorld.w * (1.0 / 3.14159265));
#ifdef GE_IBL_ENABLED
    vec3 skyRad = max(GE_SampleEnvironmentIrradiance(vec3(0.0, 1.0, 0.0), 0.0), vec3(0.02));
#else
    vec3 skyRad = max(Light.uAmbient.rgb * Light.uAmbient.w, vec3(0.02));
#endif
    float lit = clamp(dot(n, sunDir) * 0.5 + 0.5, 0.0, 1.0);
    vec3 litLeaf = sIn.custom0.rgb * (skyRad * 0.82 + sunRad * (0.24 * lit));
    float sharpness = (Light.uRainElevation.w > 0.5) ? clamp(Light.uRainElevation.w - 1.0, 0.0, 1.0) : 0.65;
    float freeShare = mix(0.25, 1.0, clamp(sIn.custom0.a, 0.0, 1.0));
    vec3 bead = awShadeRefractiveBead(litLeaf, n, v, vec3(0.0, 1.0, 0.0),
                                      sunDir, sunRad, skyRad, freeShare, sharpness);

    o.baseColor = vec3(0.0);
    o.metallic = 0.0;
    o.roughness = 1.0;
    o.specularWeight = 0.0;
    o.ao = 0.0;
    o.emissive = max(bead, vec3(0.0));
    o.normalWS = n;
    o.opacity = 1.0;
#endif
    return o;
}
