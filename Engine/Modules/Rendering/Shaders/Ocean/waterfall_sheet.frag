#version 450

// Continuous ballistic waterfall sheet shader with dual scrolling flow layers,
// crest/plunge foam blending, and Fresnel transparency.

layout(location = 0) in vec3 vWorldNormal;
layout(location = 1) in vec2 vFlowUv;
layout(location = 2) in float vFoamWeight;
layout(location = 3) in vec3 vViewDir;

layout(std140, set = 0, binding = 0) uniform WaterfallParams
{
    vec4 uPhasesAndOpacity; // x=sheetPhase, y=foamPhase, z=mistPhase, w=baseOpacity
    vec4 uWaterColor;       // rgb=deep tint, a=foam brightness
    vec4 uFoamColor;        // rgb=foam tint, a=unused
};

layout(location = 0) out vec4 outColor;

float StreakPattern(vec2 uv)
{
    float waveA = sin(uv.x * 18.0 + sin(uv.y * 6.0) * 1.4) * 0.5 + 0.5;
    float waveB = sin(uv.x * 31.0 - uv.y * 11.0) * 0.5 + 0.5;
    return smoothstep(0.25, 0.85, waveA * 0.65 + waveB * 0.35);
}

void main()
{
    float sheetPhase = uPhasesAndOpacity.x;
    float foamPhase = uPhasesAndOpacity.y;
    float baseOpacity = uPhasesAndOpacity.w;

    float layerA = StreakPattern(vec2(vFlowUv.x, vFlowUv.y * 0.45 - sheetPhase * 4.0));
    float layerB = StreakPattern(vec2(vFlowUv.x * 1.7 + 0.37, vFlowUv.y * 0.8 - foamPhase * 6.0));
    float foamMask = clamp(vFoamWeight * 0.85 + (layerA * 0.5 + layerB * 0.5) * (0.25 + 0.65 * vFoamWeight), 0.0, 1.0);

    vec3 n = normalize(vWorldNormal);
    vec3 v = normalize(vViewDir);
    float fresnel = pow(1.0 - max(dot(n, v), 0.0), 3.0);

    vec3 color = mix(uWaterColor.rgb, uFoamColor.rgb * uWaterColor.a, foamMask);
    color += uFoamColor.rgb * (fresnel * 0.25);

    float alpha = clamp(baseOpacity + foamMask * 0.22 + fresnel * 0.15, 0.0, 1.0);
    outColor = vec4(color, alpha);
}
