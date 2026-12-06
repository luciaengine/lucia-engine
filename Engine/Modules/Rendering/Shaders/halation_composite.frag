#version 450
#include "Includes/halation_blur.glsl"
layout(location=0) in vec2 vUV;
layout(location=0) out vec4 oColor;
layout(set=0,binding=0) uniform sampler2D uHDR;
layout(set=0,binding=1) uniform sampler2D uHighlights;
layout(push_constant) uniform PC {
    float halationRadius;
    float halationIntensity;
    float halationTintR;
    float halationTintG;
    float halationTintB;
} pc;
void main()
{
    vec4 scene = texture(uHDR, vUV);
    vec3 halo = HalationBlur(uHighlights, vUV, vec2(0, 1), pc.halationRadius);
    vec3 tint = max(vec3(pc.halationTintR, pc.halationTintG, pc.halationTintB), 0.0);
    // A broad white highlight already dominates its own film exposure. Reveal the
    // tint where scattered highlight light exceeds the local receiver instead.
    // Both samples are in the same pre-exposed HDR units.
    float scattered = max(halo.r, max(halo.g, halo.b));
    float receiver = max(0.0, max(scene.r, max(scene.g, scene.b)));
    float spill = scattered > receiver ? (scattered - receiver) / scattered : 0.0;
    oColor = vec4(scene.rgb + spill * halo * tint * max(pc.halationIntensity, 0.0), scene.a);
}
