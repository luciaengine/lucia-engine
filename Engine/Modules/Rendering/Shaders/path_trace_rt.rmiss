#version 460
#extension GL_EXT_ray_tracing : require

#include "Includes/path_trace_rt_payload.glsl"

layout(location = 0) rayPayloadInEXT GE_PTRtPayload ge_ptPayload;

void main()
{
    ge_ptPayload.HitKind = 0u;
}
