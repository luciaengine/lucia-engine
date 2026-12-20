#version 450

#define GE_EXPOSURE_HISTORY_BINDING 2
#include "Includes/exposure_history.glsl"

layout(set = 0, binding = 0) uniform sampler2D uDecal;

layout(std140, set = 0, binding = 1) uniform MeshDecalProjection
{
    mat4 viewProjection;
    mat4 model;
    vec4 tint;
    vec4 uvTransform;
    vec4 edgeFeatherAngle;
    vec4 maskOptions;
    uvec4 palette;
    vec4 decalAxis;
} projector;

layout(location = 0) in vec3 vWorldNormal;
layout(location = 1) in vec2 vDecalUV;
layout(location = 0) out vec4 oColor;

void main()
{
    if (any(greaterThan(vDecalUV, vec2(1.0001))) || any(lessThan(vDecalUV, vec2(-0.0001))))
        discard;

    vec4 ink = texture(uDecal, vDecalUV * projector.uvTransform.xy + projector.uvTransform.zw);
    if (projector.maskOptions.x > 0.5)
        ink.rgb = vec3(1.0);
    ink *= projector.tint;

    if (projector.edgeFeatherAngle.y > 0.5)
    {
        float cosine = abs(dot(normalize(vWorldNormal), normalize(projector.decalAxis.xyz)));
        float startCos = projector.edgeFeatherAngle.z;
        float endCos = projector.edgeFeatherAngle.w;
        ink.a *= startCos > endCos ? smoothstep(endCos, startCos, cosine) : step(endCos, cosine);
    }
    if (projector.edgeFeatherAngle.x > 0.0)
    {
        vec2 centered = vDecalUV * 2.0 - 1.0;
        float edge = 1.0 - max(abs(centered.x), abs(centered.y));
        ink.a *= smoothstep(0.0, projector.edgeFeatherAngle.x, edge);
    }
    float opacity = clamp(ink.a, 0.0, 1.0);
    if (projector.maskOptions.z > 0.5)
        oColor = vec4(mix(vec3(1.0), clamp(ink.rgb, 0.0, 1.0), opacity), opacity);
    else
        oColor = vec4(ink.rgb * GE_PreExposure(), opacity);
}
