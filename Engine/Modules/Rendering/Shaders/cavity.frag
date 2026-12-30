#version 450
#extension GL_GOOGLE_include_directive : require

#include "Includes/reverse_z.glsl"

// Fullscreen Cavity pass (S100): ridge highlight and valley darkening for stylized/low-poly shading.
// Works in Lucia's reverse-Z depth convention (near=1.0, far=0.0).

layout(location = 0) in vec2 v_Uv;
layout(location = 0) out vec4 o_Color;

layout(set = 0, binding = 0) uniform sampler2D u_SceneColor;
layout(set = 0, binding = 1) uniform sampler2D u_DepthTex;
layout(set = 0, binding = 2) uniform sampler2D u_NormalTex;

layout(push_constant) uniform CavityPush
{
    vec4 screenParams; // x = mode (0=off,1=screen,2=world,3=both), y = ridge, z = valley, w = radiusPx
    vec4 worldParams;  // x = ridge, y = valley, z = radiusMeters, w = unused
    vec4 depthTerms;   // (m22, m32, m23, m33) for LinearizeReverseZ
    vec2 texelSize;
} pc;

void main()
{
    vec4 base = texture(u_SceneColor, v_Uv);
    int mode = int(pc.screenParams.x + 0.5);
    if (mode == 0)
    {
        o_Color = base;
        return;
    }

    float rawD = texture(u_DepthTex, v_Uv).r;
    if (IsBackgroundDepth(rawD))
    {
        o_Color = base;
        return;
    }

    float centerZ = LinearizeReverseZ(rawD, pc.depthTerms);
    float mul = 1.0;

    if (mode == 1 || mode == 3)
    {
        vec2 stepUv = pc.texelSize * pc.screenParams.w;
        vec3 nC = normalize(texture(u_NormalTex, v_Uv).xyz * 2.0 - 1.0);
        vec3 nL = normalize(texture(u_NormalTex, v_Uv - vec2(stepUv.x, 0.0)).xyz * 2.0 - 1.0);
        vec3 nR = normalize(texture(u_NormalTex, v_Uv + vec2(stepUv.x, 0.0)).xyz * 2.0 - 1.0);
        vec3 nU = normalize(texture(u_NormalTex, v_Uv - vec2(0.0, stepUv.y)).xyz * 2.0 - 1.0);
        vec3 nD = normalize(texture(u_NormalTex, v_Uv + vec2(0.0, stepUv.y)).xyz * 2.0 - 1.0);

        float zL = LinearizeReverseZ(texture(u_DepthTex, v_Uv - vec2(stepUv.x, 0.0)).r, pc.depthTerms);
        float zR = LinearizeReverseZ(texture(u_DepthTex, v_Uv + vec2(stepUv.x, 0.0)).r, pc.depthTerms);
        float silhouetteGuard = smoothstep(0.15 * max(centerZ, 1.0), 0.02 * max(centerZ, 1.0), max(abs(zL - centerZ), abs(zR - centerZ)));

        float curve = ((nR.x - nL.x) + (nU.y - nD.y)) * silhouetteGuard;
        float ridge = max(0.0, curve) * pc.screenParams.y;
        float valley = max(0.0, -curve) * pc.screenParams.z;
        mul *= clamp(1.0 + ridge - valley, 0.25, 1.75);
    }

    if (mode == 2 || mode == 3)
    {
        float rMeters = max(pc.worldParams.z, 0.01);
        float rPx = clamp((rMeters / max(centerZ, 0.5)) * 400.0, 1.0, 12.0);
        vec2 offsets[4] = vec2[](vec2(1, 0), vec2(-1, 0), vec2(0, 1), vec2(0, -1));
        float sumDiff = 0.0;
        for (int i = 0; i < 4; ++i)
        {
            float sd = texture(u_DepthTex, v_Uv + offsets[i] * pc.texelSize * rPx).r;
            if (!IsBackgroundDepth(sd))
            {
                float sz = LinearizeReverseZ(sd, pc.depthTerms);
                sumDiff += clamp((sz - centerZ) / rMeters, -1.0, 1.0);
            }
        }
        float avg = sumDiff * 0.25;
        mul *= clamp(1.0 + max(0.0, avg) * pc.worldParams.x - max(0.0, -avg) * pc.worldParams.y, 0.35, 1.5);
    }

    o_Color = vec4(base.rgb * mul, base.a);
}
