// Trunk-stable tree LOD silhouette blending shared by tree surface shaders and host tests (GlslShim.h).
//
// Primary trunk vertices stay pinned at full coverage at every distance while finer outer branches
// and twig clusters progressively fade by world-space pixel footprint so sky silhouettes do not pop.

#ifndef GE_TREE_LOD_SILHOUETTE_GLSL
#define GE_TREE_LOD_SILHOUETTE_GLSL

// GE_SHARED_TREE_LOD_SILHOUETTE_BEGIN
// Classifies a tree vertex or card from 0 (primary trunk core) to 1 (fine outer twig/leaf tip).
float GE_TreeBranchFineness(float heightFraction, float radialFraction, float youngSkin)
{
    float h = clamp(heightFraction, 0.0f, 1.0f);
    float r = clamp(radialFraction, 0.0f, 1.0f);
    float y = clamp(youngSkin, 0.0f, 1.0f);
    float crownReach = clamp(h * 0.45f + r * 0.55f, 0.0f, 1.0f);
    return clamp(max(y, crownReach * smoothstep(0.12f, 0.45f, h + r)), 0.0f, 1.0f);
}

// Returns silhouette coverage in [0, 1]. Geometry at or below `trunkAnchor` always returns 1.0.
// Close-up pixels at or below `fadeStartMeters` always return 1.0.
float GE_TreeSilhouetteCoverage(float branchFineness,
                                float pixelFootprintMeters,
                                float trunkAnchor,
                                float fadeStartMeters,
                                float fadeEndMeters)
{
    float anchor = clamp(trunkAnchor, 0.0f, 0.99f);
    float fineness = clamp(branchFineness, 0.0f, 1.0f);
    if (fineness <= anchor)
        return 1.0f;
    float startM = max(fadeStartMeters, 0.0f);
    float endM = max(fadeEndMeters, startM + 1.0e-4f);
    if (pixelFootprintMeters <= startM)
        return 1.0f;
    float branchT = clamp((fineness - anchor) / max(1.0f - anchor, 1.0e-4f), 0.0f, 1.0f);
    float span = endM - startM;
    float effectiveStart = mix(endM, startM, branchT);
    float effectiveEnd = mix(endM + span * 0.6f, endM, branchT);
    return 1.0f - smoothstep(effectiveStart, effectiveEnd, pixelFootprintMeters);
}

// Deterministic stochastic opacity test shared by depth prepass and color pass.
float GE_TreeSilhouetteOpacity(float baseOpacity,
                               float branchFineness,
                               float pixelFootprintMeters,
                               float trunkAnchor,
                               float fadeStartMeters,
                               float fadeEndMeters,
                               float ditherThreshold)
{
    float coverage = GE_TreeSilhouetteCoverage(
        branchFineness, pixelFootprintMeters, trunkAnchor, fadeStartMeters, fadeEndMeters);
    if (coverage >= 0.999f)
        return baseOpacity;
    return coverage > ditherThreshold ? baseOpacity : 0.0f;
}
// GE_SHARED_TREE_LOD_SILHOUETTE_END

#endif // GE_TREE_LOD_SILHOUETTE_GLSL
