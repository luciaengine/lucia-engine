// Adapted from maxliebscher/AllWeatherJS (MIT License, Copyright (c) 2026 Max Liebscher and AllWeatherJS contributors).
// Source: https://github.com/maxliebscher/AllWeatherJS/tree/4876307de96e7be156c8932195aa4bba9bb71f4f/demo/woodland/light.js
//
// Physical StandardPBR thick-water transmission surface shader for instanced 3D sphere and
// hanging teardrop beads on nearby grass blades. Refracts the live rendered scene via
// TransmissivePassNode (ge_sceneColor + ge_sceneDepth) with true IOR 1.333 spherical lensing.

#define GE_SURFACE_HAS_CUSTOM_WATER
#include "Includes/water_weather.glsl"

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

    o.baseColor = vec3(0.01);
    o.metallic = 0.0;
    o.roughness = 0.012;
    o.specularIor = 1.333;
    o.specularWeight = 1.0;
    o.transmissionWeight = 1.0;
    o.transmissionRefractionStrength = 0.25;
    o.transmissionBlur = 0.0;
    o.refractionDistance = max(sIn.custom0.a * 1.5, 0.004);
    o.transmissionColor = vec3(0.98, 0.995, 1.0);
    o.planarReflectionMask = 0.0;
    o.normalWS = n;
    o.opacity = 1.0;
#endif
    return o;
}
