#version 450

// Adapted from SamG-Coder/solstice (MIT License, Copyright (c) 2026 SamG-Coder).
// Additive HDR plasma core + soft corona glow for branching lightning bolts at pre-exposure.

layout(location = 0) in vec2 vCrossAlong;
layout(location = 1) flat in float vBrightness;
layout(location = 0) out vec4 oColor;

#define GE_EXPOSURE_HISTORY_BINDING 2
#include "Includes/exposure_history.glsl"

layout(push_constant) uniform LightningPC
{
    vec3 colorTint;
    float flashBrightness;
} pc;

void main()
{
    float d = abs(vCrossAlong.x);
    float core = exp2(-18.0 * d * d);
    float corona = exp2(-3.2 * d * d) * 0.35;
    float profile = core + corona;
    if (profile * vBrightness < 1.0e-4)
        discard;

    vec3 tint = mix(vec3(0.72, 0.84, 1.0), vec3(1.0, 0.99, 1.0), core);
    vec3 radiance = max(pc.colorTint, vec3(0.0)) * tint * (profile * vBrightness) * GE_PreExposure();
    oColor = vec4(radiance, 0.0);
}
