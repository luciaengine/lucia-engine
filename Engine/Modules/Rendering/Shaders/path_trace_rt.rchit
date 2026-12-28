#version 460
#extension GL_EXT_ray_tracing : require

#include "Includes/path_trace_rt_payload.glsl"

layout(location = 0) rayPayloadInEXT GE_PTRtPayload ge_ptPayload;
hitAttributeEXT vec2 ge_ptHitBary;

void main()
{
    ge_ptPayload.HitT = gl_HitTEXT;
    ge_ptPayload.InstIdx = uint(gl_InstanceCustomIndexEXT);
    ge_ptPayload.PrimIdx = uint(gl_PrimitiveID);
    ge_ptPayload.HitKind = 1u;
    ge_ptPayload.Bary = ge_ptHitBary;
}
