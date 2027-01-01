#ifndef GE_IMPOSTOR_SILHOUETTE_GLSL
#define GE_IMPOSTOR_SILHOUETTE_GLSL
#include "impostor_frame.glsl"
#ifndef GE_OUTLINE_CARD
#include "bindless_textures.glsl"
#endif

const int kGE_ImpostorStripCount = 8;

// Impostors use the otherwise unused emissive material slot for this table.
uvec4 GE_ImpostorStripBytes(uint textureIndex, ivec2 pixel)
{
#ifdef GE_OUTLINE_CARD
    vec4 packed = texelFetch(uStripTable, pixel, 0);
#elif defined(GE_COMPAT_PROFILE)
    vec4 packed = texelFetch(sampler2D(ge_MaterialTextures3, ge_MaterialSamplers3), pixel, 0);
#else
    vec4 packed = texelFetch(ge_BindlessTextures[nonuniformEXT(textureIndex)], pixel, 0);
#endif
    return uvec4(round(packed * 255.0));
}

// Each texel contains four bands. Outside the requested interval use the
// empty encoding (left 15, right 0), neutral for both reductions.
uvec2 GE_ImpostorBandRange(uvec4 packed, int first, int last)
{
    const ivec4 bands = ivec4(0, 1, 2, 3);
    const uvec4 selected = mix(packed, uvec4(15u), notEqual(clamp(bands, first, last), bands));
    const uvec4 left = selected & 15u;
    const uvec4 right = selected >> 4u;
    return uvec2(min(min(left.x, left.y), min(left.z, left.w)),
                 max(max(right.x, right.y), max(right.z, right.w)));
}

// Bounds of one output strip, from all views with nonzero blend weight. Coverage
// is read on the card plane, before depth reprojection of the material.
vec2 GE_ImpostorStripBounds(int strip, vec3 right, vec3 up, vec2 viewCode, vec4 atlas,
                            float frameSize, uint textureIndex)
{
    vec2 frames[3];
    vec3 weights;
    GE_ImpostorBlendFrames(viewCode, atlas, frames, weights);
    const vec2 outputRows = vec2(strip, strip + 1) / float(kGE_ImpostorStripCount);
    const vec2 centeredRows = outputRows - 0.5;
    const int grid = int(atlas.x);
    vec2 combined = vec2(1.0, 0.0);
    for (int view = 0; view < 3; ++view)
    {
        if (weights[view] <= 0.0)
            continue;
        const vec2 frame = frames[view];
        const int frameIndex = frame.y == kGE_ImpostorPoleFrame.y ? grid * grid : int(frame.y) * grid + int(frame.x);
        const vec4 rect = GE_ImpostorFrameRect(frame, atlas);
        // A mip texel covers a base-level box. Linear filtering reaches one
        // additional mip texel from its center, including the trilinear sample.
        const vec2 margin = 1.5 * exp2(atlas.w) / (frameSize * rect.zw);
        vec3 sourceRight;
        vec3 sourceUp;
        GE_ImpostorFrameAxes(GE_ImpostorFrameDirection(frame, atlas), sourceRight, sourceUp);
        const vec2 sourceRowSlope = vec2(-dot(right, sourceUp), dot(up, sourceUp));
        const vec2 sourceRowOffsets = centeredRows * sourceRowSlope.y;
        const float halfRowWidth = abs(sourceRowSlope.x) * 0.5;
        const vec2 sourceRows = clamp(vec2(min(sourceRowOffsets.x, sourceRowOffsets.y) - halfRowWidth - margin.y,
                                          max(sourceRowOffsets.x, sourceRowOffsets.y) + halfRowWidth + margin.y) + 0.5,
                                      vec2(0.0), vec2(1.0));
        const int first = min(int(sourceRows.x * float(kGE_ImpostorStripCount)), kGE_ImpostorStripCount - 1);
        const int last = min(int(sourceRows.y * float(kGE_ImpostorStripCount)), kGE_ImpostorStripCount - 1);
        const uvec4 low = GE_ImpostorStripBytes(textureIndex, ivec2(0, frameIndex));
        const uvec4 high = GE_ImpostorStripBytes(textureIndex, ivec2(1, frameIndex));
        const uvec2 lower = GE_ImpostorBandRange(low, first, last);
        const uvec2 upper = GE_ImpostorBandRange(high, first - 4, last - 4);
        const uint left = min(lower.x, upper.x);
        const uint rightEdge = max(lower.y, upper.y);
        if (left > rightEdge)
            continue;

        const float slope = dot(right, sourceRight);
        if (abs(slope) < 0.001)
            return vec2(0.0, 1.0);
        vec2 sourceColumns = vec2(left, rightEdge) / 15.0 + vec2(-margin.x, margin.x);
        // Frame UVs clamp. Coverage at the first or last texel can extend past
        // that tile edge when a neighboring view projects onto the card.
        if (sourceColumns.x <= 0.0)
            sourceColumns.x = -1.0;
        if (sourceColumns.y >= 1.0)
            sourceColumns.y = 2.0;
        const vec2 sourceColumnOffsets = centeredRows * -dot(up, sourceRight);
        const vec2 limits = (sourceColumns - 0.5 -
                             vec2(max(sourceColumnOffsets.x, sourceColumnOffsets.y),
                                  min(sourceColumnOffsets.x, sourceColumnOffsets.y))) / slope + 0.5;
        combined.x = min(combined.x, min(limits.x, limits.y));
        combined.y = max(combined.y, max(limits.x, limits.y));
    }
    combined = clamp(combined, vec2(0.0), vec2(1.0));
    return combined.x <= combined.y ? combined : vec2(0.0);
}

vec2 GE_ImpostorStripUv(int strip, vec2 corner, vec3 right, vec3 up, vec2 code, vec4 atlas,
                        float frameSize, uint textureIndex)
{
    if (frameSize <= 0.0)
        return strip == 0 ? corner : vec2(0.0);
    const vec2 bounds = GE_ImpostorStripBounds(strip, right, up, code, atlas, frameSize, textureIndex);
    return vec2(mix(bounds.x, bounds.y, corner.x), (float(strip) + corner.y) / float(kGE_ImpostorStripCount));
}
#endif
