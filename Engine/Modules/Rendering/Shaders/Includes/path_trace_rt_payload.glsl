#ifndef GE_PATH_TRACE_RT_PAYLOAD_GLSL
#define GE_PATH_TRACE_RT_PAYLOAD_GLSL

struct GE_PTRtPayload
{
    float HitT;
    uint InstIdx;
    uint PrimIdx;
    uint HitKind; // 0 = miss, 1 = triangle hit
    vec2 Bary;
};

struct GE_PTRtShadowPayload
{
    uint Occluded;
};

#endif // GE_PATH_TRACE_RT_PAYLOAD_GLSL
