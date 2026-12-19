// Shared Wavefront buffers, flags, and helpers for split-kernel path tracing:
// Requires Includes/path_trace_core.glsl included first.
#ifndef GE_PATH_TRACE_WF_COMMON_GLSL
#define GE_PATH_TRACE_WF_COMMON_GLSL

#include "octahedral_normal.glsl"

// Four fixed visibility samples resolve the silhouette during native camera
// motion. Anchor the shading ray and its virtual image to the same center.
bool WfCenteredCoverage()
{
    return (uFlags.z & 4096u) != 0u && uTraceCfg.y == 1u &&
           (uTerrainTextures.w & 1u) == 0u && uWaterPlane.w <= 0.5 && all(equal(uDims.xy, uPrevDims.zw));
}

// Glass uses negative hit metadata. A moving transmitted ray can store its
// receiver in the mantissa of a finite value between -2 and -4. Keep five
// bits per octahedral axis and the high 13 bits of a positive hit distance.
const float kGlassHit = -1.0;
const float kGlassMotionHit = -2.0;

float WfGlassReceiver(vec3 normal, float distanceToHit)
{
    uvec2 oct = uvec2(round(GE_OctEncode(normal) * 31.0));
    uint depth = floatBitsToUint(distanceToHit) >> 18u;
    return uintBitsToFloat(floatBitsToUint(kGlassMotionHit) | (depth << 10u) | (oct.y << 5u) | oct.x);
}

vec3 WfReceiverNormal(float guide)
{
    uint bits = floatBitsToUint(guide);
    return GE_OctDecode(vec2(bits & 31u, (bits >> 5u) & 31u) / 31.0);
}

float WfReceiverDistance(float guide)
{
    return uintBitsToFloat(((floatBitsToUint(guide) >> 10u) & 8191u) << 18u);
}

const uint kWfQueueDiffuse = 0u;
const uint kWfQueueGlossy  = 1u;
const uint kWfQueueDelta   = 2u;

const uint kWfStateTracePixel     = 1u << 0;
const uint kWfStateIsGlass        = 1u << 1;
const uint kWfStateGbufferProxy   = 1u << 2;
const uint kWfStatePrimaryOpaque  = 1u << 3;
const uint kWfStateB1Valid        = 1u << 4;
const uint kWfStateHasB1Cache     = 1u << 5;
const uint kWfStateTermByCache    = 1u << 6;
const uint kWfStatePrimarySpSpec  = 1u << 7;
const uint kWfStateSampleUsedGi   = 1u << 8;
const uint kWfStateB1Sky          = 1u << 9;
const uint kWfStatePrimaryRestir  = 1u << 10;

const uint kWfStateSurfaceReuse   = 1u << 11;
const uint kWfStateSurfaceUpdate  = 1u << 12;
const uint kWfStateMatteReceiver  = 1u << 13;
// Bits 14..16 count sky misses for a partially covered 8-sample silhouette.
const uint kWfSkyShift            = 14u;

const uint kWfRayPrimarySpec      = 1u << 0;
const uint kWfRayPrevWasDelta     = 1u << 1;
const uint kWfRayInWater          = 1u << 2;
const uint kWfRayThroughGlass     = 1u << 3;

// A single sky miss contributes no path radiance. Keep the trace bit and
// guide for coverage. Checkerboard reconstruction needs its proxy record,
// and multiple samples can straddle the silhouette.
bool WfNeedsPathState(bool traced, float depth, uint spp, bool checkerboard)
{
    return checkerboard || (traced && (depth > 0.0 || spp > 1u));
}

// A pixel uses thirteen vec4 values across four regions. Keep frequently
// accessed fields together without loading bounce data for deferred hits.
const uint kWfSampleDiff = 0u; // rgb = sampleDiff, w = gBounce1Dist
const uint kWfSampleSpec = 1u; // rgb = sampleSpec, w = first primary hit x
const uint kWfFrameDiff = 2u; // rgb = frameDiff, w = first primary hit y
const uint kWfFrameSpec = 3u; // rgb = frameSpec, w = first primary hit z
const uint kWfPrevHitAndFlags = 4u; // xyz = gPrevHitPos, w = uintBitsToFloat(stateFlags)
const uint kWfB0StartDiff = 5u; // xyz = b0StartDiff, w = diffuse PDF
const uint kWfB0AfterTp = 6u; // xyz = b0AfterTp, w = glass IOR or zero
const uint kWfB1Pos = 7u; // xyz = b1FirstPos, w = moving glass receiver or zero
const uint kWfB1Norm = 8u; // xyz = b1FirstNorm, w = packed path tint or zero
const uint kWfCachePos = 9u; // xyz = b1CachePos, w = 0
const uint kWfCacheNorm = 10u; // xyz = b1CacheNorm, w = 0
const uint kWfCacheTp = 11u; // xyz = b1CacheTp, w = 0
const uint kWfCacheStart = 12u; // xyz = b1CacheStartSum, w = 0

uint WfIndex(uint pixel, uint field)
{
    // Separate the previous hit and flags from the three 64-byte records.
    // Use the exact trace dimensions so odd resolutions need no padding.
    uint pixels = uDims.x * uDims.y;
    if (field < kWfPrevHitAndFlags)
        return pixel * 4u + field;
    if (field == kWfPrevHitAndFlags)
        return pixels * 4u + pixel;
    if (field < kWfCachePos)
        return pixels * kWfB0StartDiff + pixel * 4u + (field - kWfB0StartDiff);
    return pixels * kWfCachePos + pixel * 4u + (field - kWfCachePos);
}

struct GE_PTWfRay
{
    vec4 OrigAndTMin;      // xyz = ro, w = tMin
    vec4 DirAndPrevPdf;    // xyz = rd, w = prevBsdfPdf
    vec4 ThroughputAndRng; // rgb = throughput, w = uintBitsToFloat(seed)
    uvec4 Meta;            // x = pxIdx, y = bounceIdx, z = rayFlags, w = floatBitsToUint(prevLobeRoughness)
};

layout(push_constant) uniform PTWfPush
{
    uint SampleIndex;
    uint BounceIndex;
    uint ReadBank;
    uint WriteBank;
} uWfPush;

// Resolve consumes the final dispatch's bounce data. Trace sample zero last
// so its guide, GI candidate and reflection distance describe the same path.
uint WfSampleIndex()
{
    return max(1u, uTraceCfg.y) - 1u - uWfPush.SampleIndex;
}

layout(std430, set = 0, binding = 32) buffer PTWfCountersBuffer
{
    uvec4 ge_wfCounters[]; // [bank * 4u + queueId] = (groupCountX, 1, 1, rayCount)
};

layout(std430, set = 0, binding = 33) buffer PTWfStateBuffer
{
    vec4 ge_wfState[];
};

// Keep the exact jittered sample position across bounces without expanding
// the per-pixel wavefront state. Bounce kernels accumulate into the RGB lanes only.
vec3 WfPrimaryHit(uint pixel)
{
    return vec3(ge_wfState[WfIndex(pixel, kWfSampleSpec)].w,
                ge_wfState[WfIndex(pixel, kWfFrameDiff)].w,
                ge_wfState[WfIndex(pixel, kWfFrameSpec)].w);
}

layout(std430, set = 0, binding = 34) buffer PTWfRayPoolBuffer
{
    GE_PTWfRay ge_wfRays[];
};

layout(std430, set = 0, binding = 35) buffer PTWfIndexQueuesBuffer
{
    uint ge_wfQueues[]; // [bank * 3u * totalPx + queueId * totalPx + idx]
};

void WfEnqueueRay(uint bank, uint queueId, uint pxIdx, uint totalPx)
{
    uint slot = atomicAdd(ge_wfCounters[bank * 4u + queueId].w, 1u);
    if (slot < totalPx)
        ge_wfQueues[bank * 3u * totalPx + queueId * totalPx + slot] = pxIdx;
}

uint WfClassifyHitQueue(GE_HitSurface hs, bool isWater)
{
    if (isWater || hs.TransWeight > 0.01 || hs.HasSss)
        return kWfQueueDelta;
    if (hs.Surf.Metalness > 0.4 || hs.Surf.Roughness < 0.25 || hs.Surf.ClearCoat > 0.25)
        return kWfQueueGlossy;
    return kWfQueueDiffuse;
}

#endif // GE_PATH_TRACE_WF_COMMON_GLSL
