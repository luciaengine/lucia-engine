// Both wavefront stages use 8x4 tiles. Pack only silhouette pixels, then
// assign adjacent lanes to the taps of one pixel. Keep one word per lane
// so parallel taps never race to update the same coverage mask.
shared uint s_EdgeCount;
shared uint s_EdgePixel[32];
shared uint s_EdgeBits[32];
#ifdef GE_PT_WF_RESOLVE
shared float s_EdgeMid[32];
const uint kEdgeTaps = 4u;
#else
const uint kEdgeTaps = 8u;
#endif

void WfCoverageRay(vec2 centerUv, vec2 pxStep, uint i, out vec3 origin, out vec3 dir)
{
#ifdef GE_PT_WF_RESOLVE
    const vec2 taps[4] = vec2[4](vec2(1,-3), vec2(-1,3), vec2(3,1), vec2(-3,-1));
    vec2 xy = (centerUv + taps[i] * 0.125 / vec2(uDims.xy)) * vec2(2.0, -2.0) + vec2(-1.0, 1.0);
#else
    const vec2 taps[8] = vec2[8](vec2(1,-3), vec2(-1,3), vec2(5,1), vec2(-3,-5),
                                vec2(-5,5), vec2(-7,-1), vec2(3,7), vec2(7,-7));
    vec2 xy = (centerUv + taps[i] * (0.0625 * pxStep)) * vec2(2.0, -2.0) + vec2(-1.0, 1.0);
#endif
    vec4 a = uInvProj * vec4(xy, 1.0, 1.0);
    vec4 b = uInvProj * vec4(xy, 0.5, 1.0);
    origin = (uInvView * vec4(a.xyz / a.w, 1.0)).xyz;
    dir = normalize((uInvView * vec4(b.xyz / b.w, 1.0)).xyz - origin);
}

// Called uniformly, including padding lanes. For two depth layers the
// midpoint sign says whether the neighbor is closer. Sky rays use full range.
uint WfCoverageMask(bool edge, float signedMid)
{
    uint lid = gl_LocalInvocationIndex;
    if (lid == 0u)
        s_EdgeCount = 0u;
    barrier();
    uint slot = 0u;
    if (edge)
    {
        slot = atomicAdd(s_EdgeCount, 1u);
        s_EdgePixel[slot] = lid;
#ifdef GE_PT_WF_RESOLVE
        s_EdgeMid[slot] = signedMid;
#endif
    }
    barrier();

    // The barrier publishes one count for the whole tile. Empty tiles can
    // skip the final barrier together. Only the last batch can have idle lanes.
    uint count = s_EdgeCount;
    if (count == 0u)
        return 0u;
    const uint batch = 32u / kEdgeTaps;
    uint bits = 0u;
    for (uint roundIndex = 0u; roundIndex * batch < count; ++roundIndex)
    {
        uint index = roundIndex * batch + lid / kEdgeTaps;
        if (index >= count)
            continue;
        uint owner = s_EdgePixel[index];
        uvec2 pixel = gl_WorkGroupID.xy * gl_WorkGroupSize.xy + uvec2(owner % 8u, owner / 8u);
        vec2 uv = (vec2(pixel) + 0.5) / vec2(uDims.xy);
        vec3 origin, dir;
        WfCoverageRay(uv, 1.0 / vec2(uDims.xy), lid % kEdgeTaps, origin, dir);
#ifdef GE_PT_WF_RESOLVE
        float mid = s_EdgeMid[index];
        float limit = abs(mid) - length(origin - uCameraPos.xyz);
        bool covered = PtTraceVisibility(origin, dir, limit, PtColorMask()) == (mid < 0.0);
#else
        bool covered = PtTraceVisibility(origin, dir, 10000.0, PtColorMask());
#endif
        if (covered)
            bits |= 1u << roundIndex;
    }
    s_EdgeBits[lid] = bits;
    barrier();

    // Invert the lane assignment. Tap order determines the primary ray.
    uint mask = 0u;
    if (edge)
    {
        uint first = (slot % batch) * kEdgeTaps;
        for (uint tap = 0u; tap < kEdgeTaps; ++tap)
            mask |= ((s_EdgeBits[first + tap] >> (slot / batch)) & 1u) << tap;
    }
    return mask;
}
