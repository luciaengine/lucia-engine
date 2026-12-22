struct GE_PTRadCacheEntry
{
    uvec4 KeyAndFrameRgb;  // x = tag (0 = empty), yzw = per-frame atomic RGB * 1024
    uvec4 FrameCountMeta;  // x = per-frame atomic count, y = lastFrame, z = sample count or published photon tag, w = guideTotalSamples
    vec4  MeanAndShortR;   // rgb = MSME long-term radiance, w = MSME shortMean.r
    vec4  ShortGBAndStats; // x = shortMean.g, y = shortMean.b, z = variance, w = packed half2x16(inconsistency, vbbr)
    uint  GuideBins[16];   // 4x4 hemi-octahedral directional luminance bins (fixed-point * 64)
};

// Photon tags are even. Use their 31 significant bits and set the high
// bit to distinguish them from empty slots and radiance counts (0 to 1024).
uint PtPublishedFluxTag(uint tag)
{
    return 0x80000000u | (tag >> 1u);
}
