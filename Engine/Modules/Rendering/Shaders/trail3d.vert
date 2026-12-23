#version 450

layout(set = 0, binding = 5) uniform CameraUBO {
#include "Includes/camera_ubo_fields.glsl"
} Cam;

// Mirrors Trail3DSegmentGpu in Trail3DRibbon.h (std430, 96 bytes).
struct Trail3DSegment
{
    vec4 PosStartWidth; // xyz = start pos relative to render origin, w = half-width
    vec4 PosEndWidth;   // xyz = end pos relative to render origin, w = half-width
    vec4 SideStartU;    // xyz = unit side vector at start, w = U start
    vec4 SideEndU;      // xyz = unit side vector at end, w = U end
    vec4 ColorStart;    // linear rgba * emissive at start
    vec4 ColorEnd;      // linear rgba * emissive at end
};

layout(std430, set = 0, binding = 0) readonly buffer Segments
{
    Trail3DSegment uSegments[];
};

layout(push_constant) uniform Trail3DPush
{
    // x = pre-exposure scale for linear emissive radiance (GE_PreExposure / ResolveViewPreExposureScale).
    vec4 Exposure;
    // x = first segment index in uSegments for this batch.
    uvec4 Batch;
} pc;

layout(location = 0) out vec2 vUV;
layout(location = 1) out vec4 vColor;

// Two triangles per ribbon segment: x in {0=start, 1=end}, y in {-1=left edge, +1=right edge}.
const vec2 kQuadVerts[6] = vec2[6](
    vec2(0.0, -1.0), vec2(1.0, -1.0), vec2(1.0,  1.0),
    vec2(0.0, -1.0), vec2(1.0,  1.0), vec2(0.0,  1.0)
);

void main()
{
    const Trail3DSegment seg = uSegments[pc.Batch.x + uint(gl_InstanceIndex)];
    const vec2 q = kQuadVerts[gl_VertexIndex];

    const vec3 center = mix(seg.PosStartWidth.xyz, seg.PosEndWidth.xyz, q.x);
    const float halfW = mix(seg.PosStartWidth.w, seg.PosEndWidth.w, q.x);
    const vec3 side   = mix(seg.SideStartU.xyz, seg.SideEndU.xyz, q.x);
    const float u     = mix(seg.SideStartU.w, seg.SideEndU.w, q.x);
    const vec4 col    = mix(seg.ColorStart, seg.ColorEnd, q.x);

    const vec3 worldRel = center + side * (q.y * halfW);
    gl_Position = Cam.uVPRel * vec4(worldRel, 1.0);

    vUV = vec2(u, q.y * 0.5 + 0.5);
    vColor = vec4(col.rgb * pc.Exposure.x, col.a);
}
