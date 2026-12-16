#version 450

// 3D Gaussian Splat ellipse fragment rasterizer (premultiplied alpha output).

layout(set = 0, binding = 2) uniform sampler2D uSceneDepth;

layout(push_constant) uniform SplatRenderPC {
    vec2 viewportSize;
} pc;

layout(location = 0) in vec2 vDeltaPx;
layout(location = 1) flat in vec3 vConic;
layout(location = 2) flat in vec4 vColorOpacity;
layout(location = 3) flat in float vReverseZDepth;

layout(location = 0) out vec4 oColor;

void main()
{
    vec2 depthUv = gl_FragCoord.xy / max(pc.viewportSize, vec2(1.0));
    float sceneDepth = texture(uSceneDepth, depthUv).r;
    if (vReverseZDepth < sceneDepth) discard;

    float power = -0.5 * (vConic.x * vDeltaPx.x * vDeltaPx.x +
                          2.0 * vConic.y * vDeltaPx.x * vDeltaPx.y +
                          vConic.z * vDeltaPx.y * vDeltaPx.y);
    if (power > 0.0) discard;

    float alpha = min(0.99, vColorOpacity.a * exp(power));
    if (alpha < 1.0 / 255.0) discard;

    oColor = vec4(vColorOpacity.rgb * alpha, alpha);
}
