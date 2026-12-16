#ifndef GE_ALPHA_HASH_GLSL
#define GE_ALPHA_HASH_GLSL

// 3D world/object-space stochastic alpha hashing (Wyman & McGuire "Hashed Alpha Testing", I3D 2017).
// Eliminates sorting artifacts of alpha blending while sharpening nicely under TAA/MSAA.
float GE_Hash2To1(vec2 p)
{
    return fract(1.0e4 * sin(17.0 * p.x + 0.1 * p.y) * (0.1 + abs(sin(13.0 * p.y + p.x))));
}

float GE_Hash3To1(vec3 p)
{
    return GE_Hash2To1(vec2(GE_Hash2To1(p.xy), p.z));
}

float GE_AlphaHashThreshold(vec3 objectPos, float hashScale)
{
    float maxDeriv = max(length(dFdx(objectPos)), length(dFdy(objectPos)));
    float pixScale = 1.0 / max(hashScale * maxDeriv, 1.0e-5);
    vec2 pixScales = vec2(exp2(floor(log2(pixScale))), exp2(ceil(log2(pixScale))));

    vec2 a2 = vec2(
        GE_Hash3To1(floor(pixScales.x * objectPos)),
        GE_Hash3To1(floor(pixScales.y * objectPos))
    );
    float lerpFactor = fract(log2(pixScale));
    float x = mix(a2.x, a2.y, lerpFactor);
    float a = min(lerpFactor, 1.0 - lerpFactor);

    float c0 = 1.0 / (2.0 * a * (1.0 - a));
    float c1 = 0.5 * a;
    if (a < 1.0e-4)
        return clamp(x, 1.0e-4, 0.9999);

    float threshold = 0.5;
    if (x < c1)
        threshold = sqrt(x * 2.0 * a * (1.0 - a));
    else if (x < 1.0 - c1)
        threshold = (x - c1) / (1.0 - 2.0 * c1);
    else
        threshold = 1.0 - sqrt((1.0 - x) * 2.0 * a * (1.0 - a));

    (void)c0;
    return clamp(threshold, 1.0e-4, 0.9999);
}

void GE_ApplyAlphaHash(float opacity, vec3 objectPos, float hashScale)
{
    if (opacity < GE_AlphaHashThreshold(objectPos, hashScale))
        discard;
}

#endif // GE_ALPHA_HASH_GLSL
