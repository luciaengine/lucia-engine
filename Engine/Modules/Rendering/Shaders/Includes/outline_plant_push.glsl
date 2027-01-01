// 128 bytes shared with PlantPush. The view and instance split preserves
// the same sector-relative position math as the material vertex adapter.
layout(push_constant) uniform PlantPush
{
    mat4 viewProjection;
    ivec3 originSector;
    uint instanceIndex;
    float cutoff;
    float opacity;
    float motion;
    uint flags; // scene wind, root pin, UV1, preserved alpha coverage
    vec4 windStrength;
    vec4 windParams;
} pc;

// Flags 4..7 select history, fallback, strip geometry and owner lookup.
// A mesh stores its level starting at bit 8. A strip instead packs the
// atlas grid, layout, ready mip and silhouette resolution there.
bool GE_OutlineCard() { return (pc.flags & 64u) != 0u; }
vec4 GE_OutlineAtlas()
{
    return vec4(float((pc.flags >> 8u) & 255u), float((pc.flags >> 16u) & 3u) - 1.0,
                0.0, float((pc.flags >> 18u) & 15u));
}
float GE_OutlineFrameSize() { return float(pc.flags >> 22u); }
