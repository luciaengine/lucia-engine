#ifndef GE_CAMERA_MOTION_GLSL
#define GE_CAMERA_MOTION_GLSL

#include "screen_position.glsl"

// The motion of a static surface that the camera alone moved: the viewport-UV delta, current minus
// previous, of the surface at viewport UV `uv` with raster depth `depth`. Both matrices are
// unjittered. `expectedPrevDepth` gets the surface's NDC depth in the previous frame, or -1 when the
// surface does not project into it (the result is then zero).
vec2 GE_CameraMotion(vec2 uv, float depth, mat4 invViewProj, mat4 prevViewProj, out float expectedPrevDepth)
{
    expectedPrevDepth = -1.0;
    vec4 world = invViewProj * vec4(GE_ViewportUVToYUpNdc(uv), depth, 1.0);
    if (abs(world.w) < 1e-9)
        return vec2(0.0);
    world /= world.w;
    vec4 prevClip = prevViewProj * world;
    if (prevClip.w <= 1e-6)
        return vec2(0.0);
    vec3 prevNdc = prevClip.xyz / prevClip.w;
    expectedPrevDepth = prevNdc.z;
    return uv - GE_YUpNdcToViewportUV(prevNdc.xy);
}

#endif
