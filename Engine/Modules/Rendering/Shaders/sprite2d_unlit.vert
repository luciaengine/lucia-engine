#version 450

layout(set = 0, binding = 5) uniform CameraUBO {
#include "Includes/camera_ubo_fields.glsl"
} Cam;

// Mirrors SpriteInstance in SpriteRenderFeature.h (std430, 96 bytes).
struct SpriteInstance
{
    vec4 Center;
    vec4 AxisX;
    vec4 AxisY;
    vec4 UVRect;
    vec4 Tint;
    vec4 Surface;
};

layout(std430, set = 0, binding = 0) readonly buffer Instances
{
    SpriteInstance uInstances[];
};

layout(push_constant) uniform SpritePush
{
    // x = 1 / exposure; yz = inverse atlas size (1 / width, 1 / height) when known.
    vec4 InvExposure;
    // x = index of this batch's first instance.
    uvec4 Batch;
} pc;

layout(location = 0) out vec2 vUV;
layout(location = 1) out vec4 vTint;
layout(location = 2) flat out vec4 vClampedBounds;

const vec2 kCorners[6] = vec2[6](vec2(-1.0, -1.0), vec2(1.0, -1.0), vec2(1.0, 1.0),
                                 vec2(-1.0, -1.0), vec2(1.0, 1.0), vec2(-1.0, 1.0));

void main()
{
    const SpriteInstance inst = uInstances[pc.Batch.x + uint(gl_InstanceIndex)];
    const vec2 corner = kCorners[gl_VertexIndex];

    const vec3 worldPos = inst.Center.xyz + corner.x * inst.AxisX.xyz + corner.y * inst.AxisY.xyz;
    gl_Position = Cam.uVPRel * vec4(worldPos, 1.0);

    const vec2 lo = min(inst.UVRect.xy, inst.UVRect.zw);
    const vec2 hi = max(inst.UVRect.xy, inst.UVRect.zw);
    const vec2 inset = min(0.5 * pc.InvExposure.yz, (hi - lo) * 0.5);
    vClampedBounds = vec4(lo + inset, hi - inset);

    const vec2 t = corner * 0.5 + 0.5;
    vUV = vec2(mix(inst.UVRect.x, inst.UVRect.z, t.x), mix(inst.UVRect.w, inst.UVRect.y, t.y));
    vTint = vec4(inst.Tint.rgb * pc.InvExposure.x, inst.Tint.a);
}
