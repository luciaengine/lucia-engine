#include "Includes/screen_position.glsl"
#define GE_EXPOSURE_HISTORY_BINDING 2
#include "Includes/exposure_history.glsl"

#ifdef GE_DECAL_MULTISAMPLED
layout(set = 0, binding = 0) uniform sampler2DMS uDepth;
layout(set = 0, binding = 4) uniform sampler2DMS uDecalMask;
#else
layout(set = 0, binding = 0) uniform sampler2D uDepth;
layout(set = 0, binding = 4) uniform sampler2D uDecalMask;
#endif
layout(set = 0, binding = 1) uniform sampler2D uDecal;
layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 oColor;

layout(std140, set = 0, binding = 3) uniform Projection
{
    mat4 clipToLocal;
    mat4 localToWorld;
    vec4 tint;
    vec4 uvTransform;
    float edgeFeather;
    float angleEnabled;
    float startCos;
    float endCos;
    vec4 maskOptions;
} projector;

void main()
{
    if (projector.maskOptions.y > 0.5 &&
        texelFetch(uDecalMask, ivec2(gl_FragCoord.xy), 0).r > 0.5)
        discard;
    float depth = texelFetch(uDepth, ivec2(gl_FragCoord.xy), 0).r;
    vec4 h = projector.clipToLocal * vec4(GE_ViewportUVToYUpNdc(vUV), depth, 1.0);
    vec3 local = h.xyz / (h.w == 0.0 ? 1.0 : h.w);
    vec2 uv = vec2(local.x, -local.z) + 0.5;
    vec4 ink = texture(uDecal, uv * projector.uvTransform.xy + projector.uvTransform.zw);
    if (projector.maskOptions.x > 0.0)
        ink.rgb = vec3(1.0);
    ink *= projector.tint;
    if (projector.angleEnabled > 0.0)
    {
        vec3 offset = mat3(projector.localToWorld) * local;
        vec3 normal = cross(dFdx(offset), dFdy(offset));
        float cosine = abs(dot(normal, normalize(projector.localToWorld[1].xyz))) /
                       max(length(normal), 1e-20);
        ink.a *= projector.startCos > projector.endCos
            ? smoothstep(projector.endCos, projector.startCos, cosine)
            : step(projector.endCos, cosine);
    }
    if (projector.edgeFeather > 0.0)
    {
        float edge = 1.0 - 2.0 * max(abs(local.x), abs(local.z));
        ink.a *= smoothstep(0.0, projector.edgeFeather, edge);
    }
    if (depth <= 0.0 || h.w <= 0.0 || any(greaterThan(abs(local), vec3(0.5))))
        discard;
    float opacity = clamp(ink.a, 0.0, 1.0);
    if (projector.maskOptions.z > 0.5)
        oColor = vec4(mix(vec3(1.0), clamp(ink.rgb, 0.0, 1.0), opacity), opacity);
    else
        oColor = vec4(ink.rgb * GE_PreExposure(), opacity);
}
