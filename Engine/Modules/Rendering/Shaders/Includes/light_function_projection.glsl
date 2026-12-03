#ifndef GE_LIGHT_FUNCTION_PROJECTION_GLSL
#define GE_LIGHT_FUNCTION_PROJECTION_GLSL

#include "octahedral_normal.glsl"

// All vectors are in light-local axes (+Z forward). The caller subtracts
// receiver and light positions in the same render-origin-relative frame.
bool GE_SpotLightFunctionUV(vec3 localReceiver, float outerCosine, out vec2 uv)
{
    uv = vec2(0.5);
    if (localReceiver.z <= 0.0 || outerCosine <= 0.0 || outerCosine >= 1.0)
        return false;
    float coneRadius = localReceiver.z * sqrt(1.0 - outerCosine * outerCosine) / outerCosine;
    vec2 plane = localReceiver.xy / coneRadius;
    uv = 0.5 * plane + 0.5;
    return dot(plane, plane) <= 1.0;
}

bool GE_PointLightFunctionUV(vec3 localReceiver, out vec2 uv)
{
    uv = vec2(0.5);
    if (dot(localReceiver, localReceiver) == 0.0)
        return false;
    uv = GE_OctEncode(localReceiver);
    return true;
}

#ifdef GE_PROJECT_LIGHT_FUNCTIONS
vec3 GE_DirectionalFunction(float id, float roll, vec3 forward, vec3 positionWS)
{
    if (id == 0.0)
        return vec3(1);
    vec3 reference = abs(forward.y) < 0.95 ? vec3(0, 1, 0) : vec3(0, 0, 1);
    vec3 base = normalize(cross(reference, forward));
    vec3 right = cos(roll) * base + sin(roll) * cross(forward, base);
    vec3 local = vec3(dot(positionWS, right), dot(positionWS, cross(forward, right)), dot(positionWS, forward));
    return clamp(EvaluateLightFunction(uint(id), 0u, local.xy, local, Light.uTimeParams.x), 0.0, 1.0);
}
#endif
#endif
