#version 450

// Diegetic world-space UI quad fragment shader with Reverse-Z scene depth occlusion.

layout(std140, set = 0, binding = 0) uniform WorldSpaceUIParams
{
    mat4 viewProjRel;
    vec4 centerRelWidth;
    vec4 rightHeight;
    vec4 upLit;
    vec4 tintOpacity;
    vec4 viewportSizePad;
} ubo;

layout(set = 0, binding = 1) uniform sampler2D uPanelTex;
layout(set = 0, binding = 2) uniform sampler2D uSceneDepth;

layout(location = 0) in vec2 vUv;
layout(location = 1) flat in float vReverseZDepth;

layout(location = 0) out vec4 oColor;

void main()
{
    vec2 depthUv = gl_FragCoord.xy / max(ubo.viewportSizePad.xy, vec2(1.0));
    float sceneDepth = texture(uSceneDepth, depthUv).r;
    if (vReverseZDepth < sceneDepth)
        discard;

    vec4 tex = texture(uPanelTex, vUv);
    float alpha = tex.a * ubo.tintOpacity.a;
    if (alpha <= 0.002)
        discard;

    oColor = vec4(tex.rgb * ubo.tintOpacity.rgb, alpha);
}
