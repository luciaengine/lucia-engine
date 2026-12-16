#version 450

// Procedural subdivided shallow-water pool mesh displaced by WaterRippleSimulation's RGBA8_UNORM
// normal+height texture (a = height encoded in [0, 1] around 0.5).

#include "Includes/view_params.glsl"
#include "Includes/view_origin.glsl"

layout(set = 0, binding = 0) uniform sampler2D uRippleMap;

layout(push_constant) uniform WaterRipplePoolPC
{
    vec4 boundsXZ;    // xy = minXZ, zw = spanXZ
    vec4 waterParams; // x = waterY, y = maxAmplitude, z = normalStrength, w = gridDivisions
    vec4 sunDirInt;   // xyz = normalized sun direction toward light, w = sun intensity
    vec4 tintAndFade; // rgb = shallow water tint, a = edgeFadeUV
} pc;

layout(location = 0) out vec2 vUv;
layout(location = 1) out vec3 vPosRel;
layout(location = 2) out float vHeight;

void main()
{
    uint divs = max(1u, uint(pc.waterParams.w));
    uint quadIdx = uint(gl_VertexIndex) / 6u;
    uint corner = uint(gl_VertexIndex) % 6u;

    uint qx = quadIdx % divs;
    uint qz = quadIdx / divs;

    uvec2 offset = uvec2(0u);
    if (corner == 1u || corner == 3u)
        offset = uvec2(1u, 0u);
    else if (corner == 2u || corner == 4u)
        offset = uvec2(0u, 1u);
    else if (corner == 5u)
        offset = uvec2(1u, 1u);

    vec2 uv = vec2(float(qx + offset.x), float(qz + offset.y)) / float(divs);
    float hNorm = textureLod(uRippleMap, uv, 0.0).a * 2.0 - 1.0;
    float dispY = hNorm * pc.waterParams.y;

    vec3 worldPos = vec3(
        pc.boundsXZ.x + uv.x * pc.boundsXZ.z,
        pc.waterParams.x + dispY,
        pc.boundsXZ.y + uv.y * pc.boundsXZ.w);
    vec3 posRel = worldPos - GE_ViewOrigin();

    vUv = uv;
    vPosRel = posRel;
    vHeight = dispY;
    gl_Position = ge_proj * ge_viewRel * vec4(posRel, 1.0);
}
