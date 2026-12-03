// Prepares the inputs of a device temporal upscaler at the INTERNAL extent.
//   Color: scene colour at the reference pre-exposure R instead of this frame's pre-exposure P. R is what
//     the CPU gives the upscaler. The upscaler divides by R, so its history stays in one space when
//     P changes. R is a recent P, so the ratio stays near 1 and the result stays in fp16 range.
//   Motion: viewport-UV motion, current minus previous, for every pixel: the movers' exact motion
//     where the motion target holds it, else the camera reprojection of the depth.
//   Exposure (1x1): the exposure the tonemap applies to scene-linear colour. The upscaler blends in a
//     display-referred space; without it, fine bright-and-dark detail such as foliage comes out dark.

layout(local_size_x = 8, local_size_y = 8) in;

layout(set = 0, binding = 0, rgba16f) uniform writeonly image2D uOutColor;
layout(set = 0, binding = 1, rg16f) uniform writeonly image2D uOutMotion;
layout(set = 0, binding = 2) uniform sampler2D uSceneColor;
layout(set = 0, binding = 3) uniform sampler2D uDepth;
layout(set = 0, binding = 4) uniform sampler2D uMV;
#ifdef GE_WRITE_UPSCALER_DEPTH
layout(set = 0, binding = 8, r32f) uniform writeonly image2D uOutDepth;
#endif
layout(set = 0, binding = 7, r16f) uniform writeonly image2D uOutExposure;

#define GE_EXPOSURE_HISTORY_BINDING 5
#include "exposure_history.glsl"
#include "camera_motion.glsl"
#include "hdr_sanitize.glsl"

layout(std140, set = 0, binding = 6) uniform TemporalUpscalePrepareParams
{
    // Unjittered, as in taa_resolve.comp.
    mat4 uInvViewProj;
    mat4 uPrevViewProj;
    vec4 uExtent; // xy = internal size, zw = 1 / internal size
    // x = reference pre-exposure R, y = 1 when the CPU certified the camera and content unchanged,
    // z = the view's static exposure scale, w = 1 when auto exposure meters the view.
    vec4 uParams;
} Prepare;

// Mover motion below this is exact; the motion target is cleared far above it
// (kMotionVectorSentinelDelta).
const float kMVSentinel = 50.0;

void main()
{
    ivec2 p = ivec2(gl_GlobalInvocationID.xy);
    if (any(greaterThanEqual(p, ivec2(Prepare.uExtent.xy))))
        return;
    if (all(equal(p, ivec2(0))))
    {
        float exposure = GE_ResolveExposureScale(Prepare.uParams.z, int(Prepare.uParams.w), uExposure.exposureScale);
        imageStore(uOutExposure, ivec2(0), vec4(exposure, 0.0, 0.0, 0.0));
    }

    // The FSR Vulkan backend samples every input in SHADER_READ_ONLY_OPTIMAL.
#ifdef GE_WRITE_UPSCALER_DEPTH
    imageStore(uOutDepth, p, vec4(texelFetch(uDepth, p, 0).r));
#endif
    vec3 color = texelFetch(uSceneColor, p, 0).rgb;
    imageStore(uOutColor, p, vec4(Sanitize(color * (Prepare.uParams.x / GE_PreExposure())), 1.0));

    vec2 motion = vec2(0.0);
    if (Prepare.uParams.y < 0.5)
    {
        motion = texelFetch(uMV, p, 0).rg;
        if (motion.x >= kMVSentinel)
        {
            float depth = texelFetch(uDepth, p, 0).r;
            vec2 uv = (vec2(p) + 0.5) * Prepare.uExtent.zw;
            float expectedPrevDepth;
            motion = GE_CameraMotion(uv, depth, Prepare.uInvViewProj, Prepare.uPrevViewProj, expectedPrevDepth);
        }
    }
    imageStore(uOutMotion, p, vec4(motion, 0.0, 0.0));
}
