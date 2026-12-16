#version 450

layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 oColor;

layout(set = 0, binding = 0) uniform sampler2D uSceneColor;

layout(push_constant) uniform CasPC {
    float casStrength; // 0 = bypass, 1 = strongest sharpening.
} pc;

// Contrast-adaptive sharpening adapted from SamG-Coder/solstice (MIT License, Copyright (c) 2026 SamG-Coder).
// Clamps strictly to the 5-tap neighborhood [low, high] to prevent bright/dark edge halos.

void main()
{
    float w = clamp(pc.casStrength, 0.0, 1.0);
    vec4 center = texture(uSceneColor, vUV);
    if (w <= 1e-5)
    {
        oColor = center;
        return;
    }

    vec2 texel = 1.0 / vec2(textureSize(uSceneColor, 0));

    vec3 c = center.rgb;
    vec3 n = texture(uSceneColor, clamp(vUV + vec2(0.0, -texel.y), 0.5 * texel, 1.0 - 0.5 * texel)).rgb;
    vec3 s = texture(uSceneColor, clamp(vUV + vec2(0.0,  texel.y), 0.5 * texel, 1.0 - 0.5 * texel)).rgb;
    vec3 e = texture(uSceneColor, clamp(vUV + vec2( texel.x, 0.0), 0.5 * texel, 1.0 - 0.5 * texel)).rgb;
    vec3 wv = texture(uSceneColor, clamp(vUV + vec2(-texel.x, 0.0), 0.5 * texel, 1.0 - 0.5 * texel)).rgb;

    vec3 low = min(c, min(min(n, s), min(e, wv)));
    vec3 high = max(c, max(max(n, s), max(e, wv)));
    vec3 lowC = max(low, vec3(0.0));
    vec3 highC = max(high, vec3(0.0));

    vec3 sdrRatio = min(lowC, max(vec3(1.0) - highC, vec3(0.0))) / max(highC, vec3(1e-4));
    vec3 softLow = lowC / (vec3(1.0) + lowC);
    vec3 softHigh = highC / (vec3(1.0) + highC);
    vec3 hdrRatio = min(softLow, vec3(1.0) - softHigh) / max(softHigh, vec3(1e-4));
    vec3 ratio = mix(sdrRatio, hdrRatio, smoothstep(vec3(0.95), vec3(1.5), highC));

    vec3 amount = sqrt(clamp(ratio, vec3(0.0), vec3(1.0)));
    vec3 weight = -amount * w * 0.2;
    vec3 sharpened = (c + (n + s + e + wv) * weight) / (vec3(1.0) + 4.0 * weight);
    oColor = vec4(clamp(sharpened, low, high), center.a);
}
