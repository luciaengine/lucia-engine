#version 450

// Clean-room GLSL 450 toon/cel shading ramp and quantized retro palette fragment shader.

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 oColor;

layout(set = 0, binding = 0) uniform sampler2D uSource;

layout(set = 0, binding = 1) uniform StylizedPaletteBuffer
{
    vec4 PaletteColors[32];
    int PaletteCount;
    int Pad0;
    int Pad1;
    int Pad2;
} uPalette;

layout(push_constant) uniform ToonQuantizeParams
{
    vec4 ShadowTint;       // rgb = linear tint, a = rim threshold
    vec4 HighlightTint;    // rgb = linear tint, a = rim strength
    int Mode;              // 0 = toon/cel ramp, 1 = retro palette quantization
    int Bands;             // cel bands (1..16)
    float Softness;        // band transition softness (0..1)
    float DitherStrength;  // ordered 4x4 Bayer dither strength (0..1)
} pc;

const float kEpsilon = 1e-6;

const float kBayer4x4[16] = float[16](
     0.0 / 16.0,  8.0 / 16.0,  2.0 / 16.0, 10.0 / 16.0,
    12.0 / 16.0,  4.0 / 16.0, 14.0 / 16.0,  6.0 / 16.0,
     3.0 / 16.0, 11.0 / 16.0,  1.0 / 16.0,  9.0 / 16.0,
    15.0 / 16.0,  7.0 / 16.0, 13.0 / 16.0,  5.0 / 16.0
);

float SanitizeFloat(float v)
{
    return (isnan(v) || isinf(v)) ? 0.0 : v;
}

vec3 SanitizeRgb(vec3 c)
{
    return max(vec3(0.0), vec3(SanitizeFloat(c.r), SanitizeFloat(c.g), SanitizeFloat(c.b)));
}

float Luminance(vec3 rgb)
{
    return dot(SanitizeRgb(rgb), vec3(0.2126, 0.7152, 0.0722));
}

float PerceptualDistance(vec3 a, vec3 b)
{
    vec3 d = SanitizeRgb(a) - SanitizeRgb(b);
    float dy = 0.299 * d.r + 0.587 * d.g + 0.114 * d.b;
    float dcb = -0.168736 * d.r - 0.331264 * d.g + 0.5 * d.b;
    float dcr = 0.5 * d.r - 0.418688 * d.g - 0.081312 * d.b;
    return sqrt(max(0.0, dy * dy * 2.0 + dcb * dcb * 0.45 + dcr * dcr * 0.55));
}

float EvaluateToonRamp(float value, int bands, float softness)
{
    float clamped = clamp(value, 0.0, 1.0);
    if (bands <= 1)
        return clamped;
    float steps = float(bands) - 1.0;
    float scaled = clamped * steps;
    float idx = floor(scaled);
    float frac = scaled - idx;
    if (softness <= kEpsilon)
        return clamp(round(scaled) / steps, 0.0, 1.0);
    float halfWidth = clamp(softness * 0.5, 0.0, 0.5);
    float blend = smoothstep(0.5 - halfWidth, 0.5 + halfWidth, frac);
    return clamp((idx + blend) / steps, 0.0, 1.0);
}

vec4 ApplyToon(vec4 src)
{
    vec3 rgb = SanitizeRgb(src.rgb);
    float luma = Luminance(rgb);
    float unitLuma = clamp(luma, 0.0, 1.0);
    int bands = clamp(pc.Bands, 1, 16);
    float quantized = EvaluateToonRamp(unitLuma, bands, clamp(pc.Softness, 0.0, 1.0));

    float scale = (luma > kEpsilon) ? (quantized / luma) : 0.0;
    vec3 tint = mix(SanitizeRgb(pc.ShadowTint.rgb), SanitizeRgb(pc.HighlightTint.rgb), quantized);
    float rimThreshold = clamp(pc.ShadowTint.a, 0.0, 1.0);
    float rimStrength = clamp(pc.HighlightTint.a, 0.0, 2.0);
    float rim = (rimStrength > 0.0 && unitLuma >= rimThreshold)
        ? rimStrength * smoothstep(rimThreshold, 1.0, unitLuma)
        : 0.0;

    vec3 outRgb = max(vec3(0.0), rgb * scale * 0.65 + tint * quantized * 0.35 + vec3(rim));
    return vec4(outRgb, clamp(src.a, 0.0, 1.0));
}

vec4 ApplyRetroPalette(vec4 src, ivec2 pixelCoord)
{
    int count = clamp(uPalette.PaletteCount, 0, 32);
    if (count <= 0)
        return vec4(SanitizeRgb(src.rgb), clamp(src.a, 0.0, 1.0));

    int bayerIdx = (pixelCoord.y & 3) * 4 + (pixelCoord.x & 3);
    float ditherOffset = (kBayer4x4[bayerIdx] - 0.5) * clamp(pc.DitherStrength, 0.0, 1.0) * 0.35;
    vec3 candidate = clamp(SanitizeRgb(src.rgb) + vec3(ditherOffset), vec3(0.0), vec3(1.0));

    vec3 bestColor = SanitizeRgb(uPalette.PaletteColors[0].rgb);
    float bestDist = PerceptualDistance(candidate, bestColor);
    for (int i = 1; i < count; ++i)
    {
        vec3 entry = SanitizeRgb(uPalette.PaletteColors[i].rgb);
        float dist = PerceptualDistance(candidate, entry);
        if (dist < bestDist)
        {
            bestDist = dist;
            bestColor = entry;
        }
    }
    return vec4(bestColor, clamp(src.a, 0.0, 1.0));
}

void main()
{
    vec4 src = texture(uSource, vUv);
    if (pc.Mode == 1)
        oColor = ApplyRetroPalette(src, ivec2(gl_FragCoord.xy));
    else
        oColor = ApplyToon(src);
}
