#ifndef GE_LIGHT_PATTERNS_GLSL
#define GE_LIGHT_PATTERNS_GLSL

// Per-pixel animated light patterns adapted from Dynamic Lighting (MIT) and JasperEngine (S105).
// Matches CPU reference in Rendering/Lighting/DynamicLightEffects.cpp.

float GE_EvaluateLightPattern(int patternType, float phase, float frequency, vec3 lightPosWS, vec3 worldPosWS)
{
    if (patternType <= 0) return 1.0;
    vec3 rel = worldPosWS - lightPosWS;
    float dist = length(rel);
    if (dist <= 1e-5) return 1.0;
    vec3 dir = rel / dist;
    float freq = max(0.1, frequency);

    if (patternType == 1) // Rotor
        return clamp(0.5 + 0.5 * cos((atan(dir.x, dir.z) + phase * 2.0) * freq), 0.0, 1.0);
    if (patternType == 2) // Wave
        return clamp(0.5 + 0.5 * sin(dist * freq - phase * 3.0), 0.0, 1.0);
    if (patternType == 3) // Disco
    {
        float p = sin(dir.x * freq * 3.0 + phase * 2.0) *
                  sin(dir.y * freq * 3.0 - phase * 1.7) *
                  sin(dir.z * freq * 3.0 + phase * 1.3);
        return (p > 0.15) ? 1.0 : 0.15;
    }
    if (patternType == 4) // WaterShimmer
        return clamp(0.65 + 0.35 * sin(rel.x * freq + phase * 1.8) * cos(rel.z * freq - phase * 1.4), 0.0, 1.0);
    if (patternType == 5) // Caustics
    {
        float c1 = sin(rel.x * freq * 1.7 + phase);
        float c2 = sin(rel.z * freq * 1.9 - phase * 1.2);
        return clamp(pow(abs(c1 + c2) * 0.5, 1.5), 0.0, 1.0);
    }
    if (patternType == 6) // Scanline
        return clamp(0.5 + 0.5 * sin(rel.y * freq * 4.0 - phase * 4.0), 0.1, 1.0);
    if (patternType == 7) // Blinds
        return (sin(rel.y * freq * 5.0 + phase) > 0.0) ? 1.0 : 0.15;
    if (patternType == 8) // Grid
    {
        float gx = abs(sin(rel.x * freq * 2.0 + phase));
        float gz = abs(sin(rel.z * freq * 2.0 + phase));
        return (gx > 0.9 || gz > 0.9) ? 1.0 : 0.2;
    }
    return 1.0;
}

#endif
