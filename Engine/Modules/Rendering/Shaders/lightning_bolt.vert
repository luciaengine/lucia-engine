#version 450

// Adapted from SamG-Coder/solstice (MIT License, Copyright (c) 2026 SamG-Coder).
// Camera-facing ribbon expansion for branching lightning bolt segments in the relative frame.

layout(location = 0) out vec2 vCrossAlong;
layout(location = 1) flat out float vBrightness;

struct LightningSegmentGPU
{
    vec4 startAndWidth;     // .xyz = start WS, .w = core width (m)
    vec4 endAndBrightness;  // .xyz = end WS,   .w = normalized brightness
};

layout(set = 0, binding = 0, std430) readonly buffer LightningSegmentsBuffer
{
    LightningSegmentGPU segments[];
};

layout(set = 0, binding = 1, std140) uniform ViewParamsBlock
{
#define GE_VP_MAT4(name) mat4 name;
#define GE_VP_VEC4(name) vec4 name;
#include "Includes/view_params_fields.glsl"
#undef GE_VP_VEC4
#undef GE_VP_MAT4
} ViewParams;
#include "Includes/view_origin.glsl"

layout(push_constant) uniform LightningPC
{
    vec3 colorTint;
    float flashBrightness;
} pc;

void main()
{
    LightningSegmentGPU seg = segments[gl_InstanceIndex];
    vec3 origin = GE_ViewOriginOf(ViewParams.ge_renderOrigin);
    vec3 aRel = seg.startAndWidth.xyz - origin;
    vec3 bRel = seg.endAndBrightness.xyz - origin;

    vec3 eyeRel = ViewParams.ge_cameraPosRel.xyz;
    vec3 axis = bRel - aRel;
    float len = max(length(axis), 1.0e-4);
    vec3 tangent = axis / len;
    vec3 mid = 0.5 * (aRel + bRel);
    vec3 toEye = normalize(eyeRel - mid);
    vec3 side = cross(tangent, toEye);
    float sideLen = length(side);
    side = (sideLen > 1.0e-4) ? (side / sideLen) : vec3(1.0, 0.0, 0.0);

    // Quad vertices: two triangles across width (expanded for glow corona) and length.
    const vec2 kQuad[6] = vec2[](
        vec2(-1.0, 0.0), vec2(1.0, 0.0), vec2(1.0, 1.0),
        vec2(-1.0, 0.0), vec2(1.0, 1.0), vec2(-1.0, 1.0)
    );
    vec2 q = kQuad[gl_VertexIndex % 6];

    float coronaWidth = max(seg.startAndWidth.w, 0.1) * 4.0;
    vec3 posRel = mix(aRel, bRel, q.y) + side * (q.x * coronaWidth);
    gl_Position = ViewParams.ge_proj * (ViewParams.ge_viewRel * vec4(posRel, 1.0));
    vCrossAlong = q;
    vBrightness = seg.endAndBrightness.w * max(pc.flashBrightness, 0.0);
}
