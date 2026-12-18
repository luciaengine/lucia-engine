#ifndef GE_GGX_ANISOTROPY_GLSL
#define GE_GGX_ANISOTROPY_GLSL

// Anisotropic GGX NDF (Filament D_GGX_Anisotropic, numerically-stable vec3 form).
// at/ab are the per-axis alphas and must be pre-floored by the caller. Reduces to
// GE_D_GGX when at == ab.
float GE_D_GGX_Aniso(float at, float ab, float ToH, float BoH, float NdotH)
{
    float a2 = at * ab;
    vec3  d  = vec3(ab * ToH, at * BoH, a2 * NdotH);
    float d2 = dot(d, d);
    float b2 = a2 / d2;
    return a2 * b2 * b2 * (1.0 / 3.14159265359);
}

// Height-correlated anisotropic Smith visibility (Heitz 2014). Returns V = G/(4 NdotV NdotL),
// so callers use spec = D*Vis*F with NO separate denominator (mirrors the clear-coat ccV).
float GE_V_SmithGGX_Aniso(float at, float ab, float ToV, float BoV, float ToL, float BoL,
                          float NdotV, float NdotL)
{
    float lambdaV = NdotL * length(vec3(at * ToV, ab * BoV, NdotV));
    float lambdaL = NdotV * length(vec3(at * ToL, ab * BoL, NdotL));
    return 0.5 / max(lambdaV + lambdaL, 1e-5);
}

#endif
