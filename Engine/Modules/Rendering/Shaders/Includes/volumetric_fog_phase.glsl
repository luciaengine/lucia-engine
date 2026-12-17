// The volumetric fog's phase function. Shared like volumetric_fog_view.glsl.
#ifndef GE_VOLUMETRIC_FOG_PHASE_GLSL
#define GE_VOLUMETRIC_FOG_PHASE_GLSL

float FogHenyeyGreenstein(float cosTheta, float g)
{
    float gg = g * g;
    float denom = max(1.0 + gg - 2.0 * g * cosTheta, 1.0e-4);
    return (1.0 - gg) / (12.5663706 * denom * sqrt(denom));
}

// Energy-conserving dual-lobe Mie phase: retains broad base scatter while adding a forward
// silver-lining peak so backlit canopies and misty shafts show directional brightness.
float FogDualLobePhase(float cosTheta, float g)
{
    float gClamped = clamp(g, -0.92, 0.92);
    float base = FogHenyeyGreenstein(cosTheta, gClamped);
    if (gClamped <= 0.05)
        return base;
    float gSilver = clamp(mix(gClamped, 0.92, 0.65), gClamped, 0.94);
    float silverWeight = smoothstep(0.05, 0.85, gClamped) * 0.38;
    return mix(base, FogHenyeyGreenstein(cosTheta, gSilver), silverWeight);
}

#endif // GE_VOLUMETRIC_FOG_PHASE_GLSL
