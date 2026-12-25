// Volume-conserving puddle hollow solver shared by puddle_ground.glsl and host tests (GlslShim.h).
//
// Each hollow shape stores normalized weights (bowl, parabola, crack) summing to 1:
//   V(h) = bowl * h + parabola * h^2 + crack * h^3,  for water line h in [0, 1].
// A flat bowl fills linearly (h ~ V), a parabolic basin rises as sqrt(V), and a narrow
// crack fills rapidly as cbrt(V) under the same rainfall volume.

#ifndef GE_PUDDLE_VOLUME_GLSL
#define GE_PUDDLE_VOLUME_GLSL

// GE_SHARED_PUDDLE_VOLUME_BEGIN
vec3 GE_NormalizePuddleHollowWeights(float bowlWeight, float parabolaWeight, float crackWeight)
{
    float b = max(bowlWeight, 0.0f);
    float p = max(parabolaWeight, 0.0f);
    float c = max(crackWeight, 0.0f);
    float sum = b + p + c;
    if (sum <= 1.0e-6f)
        return vec3(1.0f, 0.0f, 0.0f);
    float invSum = 1.0f / sum;
    return vec3(b * invSum, p * invSum, c * invSum);
}

// Normalized water volume [0, 1] filling a hollow profile to water line `waterLine` in [0, 1].
float GE_PuddleHollowVolume(float waterLine, float bowlWeight, float parabolaWeight, float crackWeight)
{
    float h = clamp(waterLine, 0.0f, 1.0f);
    vec3 w = GE_NormalizePuddleHollowWeights(bowlWeight, parabolaWeight, crackWeight);
    return h * (w.x + h * (w.y + h * w.z));
}

// Inverts V(h) = volume via four clamped Newton-Raphson iterations from a power-law guess.
float GE_SolvePuddleWaterLine(float volume, float bowlWeight, float parabolaWeight, float crackWeight)
{
    if (volume <= 0.0f)
        return 0.0f;
    if (volume >= 1.0f)
        return 1.0f;
    vec3 w = GE_NormalizePuddleHollowWeights(bowlWeight, parabolaWeight, crackWeight);
    float effectiveExponent = 1.0f + w.y + 2.0f * w.z;
    float h = pow(volume, 1.0f / effectiveExponent);
    for (int i = 0; i < 4; ++i)
    {
        float f = h * (w.x + h * (w.y + h * w.z)) - volume;
        float df = max(w.x + h * (2.0f * w.y + 3.0f * h * w.z), 1.0e-5f);
        h = clamp(h - f / df, 0.0f, 1.0f);
    }
    return h;
}

// Derives normalized (bowl, parabola, crack) hollow weights from multi-octave depression depth.
// Fine-octave-dominated depressions classify as steep cracks; coarse-dominated ones as broad bowls.
vec3 GE_PuddleHollowProfileFromOctaves(float coarseDepth, float midDepth, float fineDepth)
{
    float c = clamp(coarseDepth, 0.0f, 1.0f);
    float m = clamp(midDepth, 0.0f, 1.0f);
    float f = clamp(fineDepth, 0.0f, 1.0f);
    float bowl = 0.15f + c * c;
    float parabola = 0.25f + m * 0.9f;
    float crack = 0.05f + max(f - c * 0.6f, 0.0f) * 2.2f + f * f * 0.5f;
    return GE_NormalizePuddleHollowWeights(bowl, parabola, crack);
}

// Returns vec2(puddleMask, dampMask) for surface depression depth [0, 1] and solved water line.
// Depression depth 1 is the deepest floor (elevation 0); depth 0 is dry crest (elevation 1).
vec2 GE_PuddleSubmersionAndDamp(float depressionDepth, float waterLine, float edgeSoftness)
{
    if (waterLine <= 0.0f)
        return vec2(0.0f, 0.0f);
    if (waterLine >= 1.0f)
        return vec2(1.0f, 1.0f);
    float width = max(edgeSoftness, 0.01f);
    float elevation = 1.0f - clamp(depressionDepth, 0.0f, 1.0f);
    float depthAboveSurface = waterLine - elevation;
    float puddle = smoothstep(-width, width, depthAboveSurface);
    float damp = smoothstep(-width * 3.0f, width, depthAboveSurface);
    return vec2(puddle, damp);
}
// GE_SHARED_PUDDLE_VOLUME_END

#endif // GE_PUDDLE_VOLUME_GLSL
