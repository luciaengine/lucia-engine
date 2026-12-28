#version 460
#extension GL_EXT_ray_tracing : require

#include "Includes/path_trace_rt_payload.glsl"

layout(location = 1) rayPayloadInEXT GE_PTRtShadowPayload ge_ptShadowPayload;

void main()
{
    ge_ptShadowPayload.Occluded = 0u;
}
