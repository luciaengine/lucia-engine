#version 450

layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 oColor;

layout(set = 0, binding = 0) uniform sampler2D uSceneColor;

layout(push_constant) uniform LdrFxPC {
    float casStrength;
    int casStackOrder;
    float vignetteIntensity;
    float vignetteSmoothness;
    int vignetteRounded;
    float vignetteColorR;
    float vignetteColorG;
    float vignetteColorB;
    int vignetteStackOrder;
    float shaderAnimationTime;
    float pad0;
} pc;

// Vignette: natural vignetting of a lens, light at field angle theta falls as cos^n(theta),
// the cosine-fourth law for n = 4. tan(theta) at the frame corner at Intensity 1, Rounded off (56.3 degrees).
const float kVignetteCornerTangent = 1.5;
// The cosine power per unit Smoothness: the default Smoothness 0.2 gives the cos^4 law.
const float kVignettePowerPerSmoothness = 20.0;

float Luma(vec3 c)
{
    return dot(c, vec3(0.2126, 0.7152, 0.0722));
}

// Rounded off: r is 1 at the frame corner (an ellipse). Rounded on: r is measured in pixels (a circle).
// cos^n(theta) = (1 + tan^2(theta))^(-n/2). vignetteColor is the edge's transmission per channel, so
// black gives the plain law and no pixel gets lighter.
vec3 ApplyVignette(vec3 c, vec2 uv, float intensity, vec2 size)
{
    if (intensity <= 1e-5)
        return c;
    vec2 p = uv * 2.0 - 1.0;
    if (pc.vignetteRounded != 0)
        p.x *= size.x / size.y;
    float radiusSquared = 0.5 * dot(p, p);
    float cornerTangent = intensity * kVignetteCornerTangent;
    float tangentSquared = cornerTangent * cornerTangent * radiusSquared;
    float power = max(pc.vignetteSmoothness, 0.0) * kVignettePowerPerSmoothness;
    float falloff = pow(1.0 + tangentSquared, -0.5 * power);
    vec3 transmission = vec3(pc.vignetteColorR, pc.vignetteColorG, pc.vignetteColorB);
    return c * (falloff + (1.0 - falloff) * transmission);
}

// CAS must see the same stage of the stack at the center and at every tap.
vec3 CasTap(vec2 offset, vec2 texel, bool vignetteFirst, float vigW, vec2 size)
{
    vec2 uv = clamp(vUV + offset * texel, 0.5 * texel, 1.0 - 0.5 * texel);
    vec3 color = texture(uSceneColor, uv).rgb;
    return vignetteFirst ? ApplyVignette(color, uv, vigW, size) : color;
}

// Contrast-adaptive sharpening adapted from SamG-Coder/solstice (MIT License, Copyright (c) 2026 SamG-Coder).
// Clamps strictly to the 5-tap neighborhood [low, high] to prevent bright/dark edge halos.
vec3 ApplyCas(vec3 c, vec2 texel, bool vignetteFirst, float vigW, vec2 size)
{
    float w = clamp(pc.casStrength, 0.0, 1.0);
    if (w <= 1e-5)
        return c;

    vec3 n = CasTap(vec2(0.0, -1.0), texel, vignetteFirst, vigW, size);
    vec3 s = CasTap(vec2(0.0, 1.0), texel, vignetteFirst, vigW, size);
    vec3 e = CasTap(vec2(1.0, 0.0), texel, vignetteFirst, vigW, size);
    vec3 wv = CasTap(vec2(-1.0, 0.0), texel, vignetteFirst, vigW, size);

    vec3 low = min(c, min(min(n, s), min(e, wv)));
    vec3 high = max(c, max(max(n, s), max(e, wv)));
    vec3 lowC = max(low, vec3(0.0));
    vec3 highC = max(high, vec3(0.0));

    // Exact FidelityFX / Solstice adaptation on [0, 1], smoothly transitioning to
    // Reinhard-compressed contrast for HDR highlights above 1.0.
    vec3 sdrRatio = min(lowC, max(vec3(1.0) - highC, vec3(0.0))) / max(highC, vec3(1e-4));
    vec3 softLow = lowC / (vec3(1.0) + lowC);
    vec3 softHigh = highC / (vec3(1.0) + highC);
    vec3 hdrRatio = min(softLow, vec3(1.0) - softHigh) / max(softHigh, vec3(1e-4));
    vec3 ratio = mix(sdrRatio, hdrRatio, smoothstep(vec3(0.95), vec3(1.5), highC));

    vec3 amount = sqrt(clamp(ratio, vec3(0.0), vec3(1.0)));
    vec3 weight = -amount * w * 0.2;
    vec3 sharpened = (c + (n + s + e + wv) * weight) / (vec3(1.0) + 4.0 * weight);
    return clamp(sharpened, low, high);
}

void main()
{
    vec4 src = texture(uSceneColor, vUV);
    vec2 size = vec2(textureSize(uSceneColor, 0));
    vec2 texel = 1.0 / size;

    float casW = clamp(pc.casStrength, 0.0, 1.0);
    float vigW = clamp(pc.vignetteIntensity, 0.0, 1.0);

    // CAS and the vignette in stack order, a tie running CAS first (at the defaults, casStackOrder 1
    // and vignetteStackOrder 0, the vignette runs before the sharpen). The LUT is not here: it runs
    // inside the Tonemap pass, before every display-referred effect.
    bool vignetteFirst = pc.vignetteStackOrder < pc.casStackOrder;
    vec3 rgb = src.rgb;
    if (vignetteFirst && vigW > 1e-5)
        rgb = ApplyVignette(rgb, vUV, vigW, size);
    if (casW > 1e-5)
        rgb = ApplyCas(rgb, texel, vignetteFirst && vigW > 1e-5, vigW, size);
    if (!vignetteFirst && vigW > 1e-5)
        rgb = ApplyVignette(rgb, vUV, vigW, size);

    oColor = vec4(rgb, src.a);
}
