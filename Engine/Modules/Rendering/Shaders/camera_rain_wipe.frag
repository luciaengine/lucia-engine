#version 450
// Adapted from SardineFish/raindrop-fx (MIT License, Copyright (c) 2021 SardineFish).
#include "Includes/compat_profile.glsl"

layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 oWipe;

layout(set = 0, binding = 0) uniform sampler2D uRainField;

layout(push_constant) uniform CameraRainWipePC
{
    float dt;
    float intensity;
    float pitchUp;
    float pad1;
} pc;

void main()
{
    float H = GE_TAP_LOD0(uRainField, vUV).a;
    if (H > 0.08)
    {
        float eraseAlpha = smoothstep(0.08, 0.24, H);
        oWipe = vec4(0.0, 0.0, 0.0, eraseAlpha);
        return;
    }

    // Slowly re-accumulate delicate wet film & micro-spray; faster when tilted up into the storm.
    float pitchBoost = 1.0 + clamp(pc.pitchUp, 0.0, 1.0) * 2.5;
    float regrowRate = (pc.intensity > 0.01) ? (pc.dt * pitchBoost / 14.0) : (pc.dt / 6.0);
    oWipe = vec4(1.0, 1.0, 1.0, clamp(regrowRate, 0.0, 0.14));
}
