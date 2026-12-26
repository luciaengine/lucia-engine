#version 450

// Clean-room GLSL 450 stylized spatial scaling & perceptual downsampling fragment shader.
// Modes:
//   0 = Contour-preserving free-scale pixel-art reconstruction
//   1 = Perceptual contrast-aware downsampling (local variance gain restoration)
//   2 = Gradient-steered 12-tap spatial upscaling + contrast-limited 5-sample sharpening cross

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 oColor;

layout(set = 0, binding = 0) uniform sampler2D uSource;

layout(push_constant) uniform StylizedScaleParams
{
    vec2 SrcTexelSize;     // (1.0 / srcWidth, 1.0 / srcHeight)
    vec2 DstTexelSize;     // (1.0 / dstWidth, 1.0 / dstHeight)
    int Mode;              // 0 = contour, 1 = perceptual downsample, 2 = gradient upscale
    float ParamA;          // threshold (contour) | contrastStrength (downsample) | edgeSensitivity (upscale)
    float ParamB;          // dominanceRatio (contour) | maxGain (downsample) | directionalStretch (upscale)
    float ParamC;          // edgeBlendWidth (contour) | noiseFloor (downsample) | sharpness (upscale)
} pc;

const float kEpsilon = 1e-6;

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

vec4 SampleTexelOffset(ivec2 baseTexel, ivec2 offset)
{
    vec2 uv = (vec2(baseTexel + offset) + vec2(0.5)) * pc.SrcTexelSize;
    uv = clamp(uv, pc.SrcTexelSize * 0.5, vec2(1.0) - pc.SrcTexelSize * 0.5);
    vec4 s = texture(uSource, uv);
    s.rgb = SanitizeRgb(s.rgb);
    s.a = clamp((isnan(s.a) || isinf(s.a)) ? 1.0 : s.a, 0.0, 1.0);
    return s;
}

vec4 EvaluateContourPixelArt(vec2 uv)
{
    vec2 srcSize = 1.0 / max(pc.SrcTexelSize, vec2(kEpsilon));
    vec2 pos = uv * srcSize;
    ivec2 centerTexel = ivec2(floor(pos));
    vec2 frac = fract(pos);
    ivec2 dir = ivec2(frac.x >= 0.5 ? 1 : -1, frac.y >= 0.5 ? 1 : -1);
    vec2 local = abs(frac - vec2(0.5)) * 2.0;

    vec4 e = SampleTexelOffset(centerTexel, ivec2(0, 0));
    vec4 f = SampleTexelOffset(centerTexel, ivec2(dir.x, 0));
    vec4 h = SampleTexelOffset(centerTexel, ivec2(0, dir.y));
    vec4 b = SampleTexelOffset(centerTexel, ivec2(0, -dir.y));
    vec4 d = SampleTexelOffset(centerTexel, ivec2(-dir.x, 0));

    // Exact flat-region fast path.
    if (PerceptualDistance(e.rgb, f.rgb) <= kEpsilon &&
        PerceptualDistance(e.rgb, h.rgb) <= kEpsilon &&
        PerceptualDistance(e.rgb, b.rgb) <= kEpsilon &&
        PerceptualDistance(e.rgb, d.rgb) <= kEpsilon)
    {
        return e;
    }

    vec4 i = SampleTexelOffset(centerTexel, dir);
    vec4 c = SampleTexelOffset(centerTexel, ivec2(dir.x, -dir.y));
    vec4 g = SampleTexelOffset(centerTexel, ivec2(-dir.x, dir.y));
    vec4 f1 = SampleTexelOffset(centerTexel, ivec2(dir.x * 2, 0));
    vec4 h1 = SampleTexelOffset(centerTexel, ivec2(0, dir.y * 2));
    vec4 i0 = SampleTexelOffset(centerTexel, ivec2(dir.x * 2, dir.y));
    vec4 i1 = SampleTexelOffset(centerTexel, ivec2(dir.x, dir.y * 2));

    float threshold = clamp(pc.ParamA, 0.0, 1.0);
    float dominanceRatio = clamp(pc.ParamB, 0.25, 1.5);
    float blendWidth = clamp(pc.ParamC, 0.0, 1.0);

    float distEF = PerceptualDistance(e.rgb, f.rgb);
    float distEH = PerceptualDistance(e.rgb, h.rgb);
    if (distEF <= threshold || distEH <= threshold)
        return e;

    float distFH = PerceptualDistance(f.rgb, h.rgb);
    if (distFH > max(threshold * 2.5, 0.25))
        return e;

    float distEC = PerceptualDistance(e.rgb, c.rgb);
    float distEG = PerceptualDistance(e.rgb, g.rgb);
    if (distEC > threshold && distEG > threshold)
        return e;

    float distEI = PerceptualDistance(e.rgb, i.rgb);
    float diagContour = distEC + distEG + PerceptualDistance(i.rgb, h1.rgb) +
                        PerceptualDistance(i.rgb, f1.rgb) + 4.0 * distFH;
    float diagCross = PerceptualDistance(h.rgb, d.rgb) + PerceptualDistance(h.rgb, i1.rgb) +
                      PerceptualDistance(f.rgb, b.rgb) + PerceptualDistance(f.rgb, i0.rgb) +
                      4.0 * distEI;

    if (diagContour >= diagCross * dominanceRatio)
        return e;

    vec4 blendColor = (distEF <= distEH) ? f : h;
    float distFG = PerceptualDistance(f.rgb, g.rgb);
    float distHC = PerceptualDistance(h.rgb, c.rgb);
    bool shallow = (distFG * 2.0 <= distHC) && (distEG <= threshold);
    bool steep = (distHC * 2.0 <= distFG) && (distEC <= threshold);

    float signedDist = (local.x + local.y) - 1.0;
    if (shallow && !steep)
        signedDist = (local.x + 2.0 * local.y) - 1.5;
    else if (steep && !shallow)
        signedDist = (2.0 * local.x + local.y) - 1.5;

    float t = (blendWidth <= kEpsilon)
        ? (signedDist >= 0.0 ? 1.0 : 0.0)
        : smoothstep(-blendWidth, blendWidth, signedDist);
    return mix(e, blendColor, t);
}

vec4 EvaluatePerceptualDownsample(vec2 uv)
{
    float strength = clamp(pc.ParamA, 0.0, 2.0);
    float maxGain = clamp(pc.ParamB, 1.0, 6.0);
    float noiseFloor = clamp(pc.ParamC, 0.0, 0.5);
    float noiseFloorSq = noiseFloor * noiseFloor;

    vec2 stepUv = max(pc.DstTexelSize * 0.5, pc.SrcTexelSize);
    vec4 center = texture(uSource, uv);
    center.rgb = SanitizeRgb(center.rgb);

    // Estimate local mean and second moment across a 3x3 Gaussian footprint.
    float wKernel[3] = float[3](0.25, 0.5, 0.25);
    float meanL = 0.0;
    float meanLSq = 0.0;
    float highM2 = 0.0;

    for (int dy = -1; dy <= 1; ++dy)
    {
        for (int dx = -1; dx <= 1; ++dx)
        {
            float w = wKernel[dx + 1] * wKernel[dy + 1];
            vec2 offset = vec2(float(dx), float(dy)) * stepUv;
            vec3 s = SanitizeRgb(texture(uSource, clamp(uv + offset, vec2(0.0), vec2(1.0))).rgb);
            float l = Luminance(s);
            meanL += l * w;
            meanLSq += l * l * w;

            // Fine sub-tap second moment estimate across high-res source texels.
            vec3 sFine = SanitizeRgb(texture(uSource, clamp(uv + offset * 0.5, vec2(0.0), vec2(1.0))).rgb);
            float lFine = Luminance(sFine);
            highM2 += lFine * lFine * w;
        }
    }

    float baseL = Luminance(center.rgb);
    float detailL = baseL - meanL;
    float varBase = max(0.0, meanLSq - meanL * meanL);
    float varHigh = max(varBase, highM2 - meanL * meanL);

    float activity = varHigh / (varHigh + noiseFloorSq + kEpsilon);
    float rawGain = sqrt(max(1.0, (varHigh + noiseFloorSq) / (varBase + noiseFloorSq + kEpsilon)));
    float gain = clamp(1.0 + strength * activity * (rawGain - 1.0), 1.0, maxGain);

    float targetL = max(0.0, meanL + gain * detailL);
    vec3 restored = clamp(center.rgb + vec3(targetL - baseL), vec3(0.0), vec3(1.0));
    return vec4(restored, clamp(center.a, 0.0, 1.0));
}

float DirectionalRadialWeight(float distSq)
{
    if (distSq >= 4.0)
        return 0.0;
    float inner = max(0.0, 1.0 - 0.25 * distSq);
    float lobe = 1.0 - 1.15 * distSq + 0.22 * distSq * distSq;
    return lobe * inner * inner;
}

vec4 SampleGradientUpscaleCore(vec2 uv)
{
    vec2 srcSize = 1.0 / max(pc.SrcTexelSize, vec2(kEpsilon));
    vec2 pos = uv * srcSize - vec2(0.5);
    ivec2 baseTexel = ivec2(floor(pos));
    vec2 f = fract(pos);

    const ivec2 kOffsets[12] = ivec2[12](
        ivec2(0, 0), ivec2(1, 0), ivec2(0, 1), ivec2(1, 1),
        ivec2(0, -1), ivec2(1, -1),
        ivec2(0, 2), ivec2(1, 2),
        ivec2(-1, 0), ivec2(-1, 1),
        ivec2(2, 0), ivec2(2, 1)
    );

    vec4 samples[12];
    float lumas[12];
    for (int t = 0; t < 12; ++t)
    {
        samples[t] = SampleTexelOffset(baseTexel, kOffsets[t]);
        lumas[t] = Luminance(samples[t].rgb);
    }

    vec3 innerMin = min(min(samples[0].rgb, samples[1].rgb), min(samples[2].rgb, samples[3].rgb));
    vec3 innerMax = max(max(samples[0].rgb, samples[1].rgb), max(samples[2].rgb, samples[3].rgb));

    float gx = ((lumas[1] - lumas[0]) + (lumas[3] - lumas[2])) * 0.5;
    float gy = ((lumas[2] - lumas[0]) + (lumas[3] - lumas[1])) * 0.5;
    float gradLen = length(vec2(gx, gy));

    vec2 dir = (gradLen > kEpsilon) ? vec2(gx, gy) / gradLen : vec2(1.0, 0.0);
    float edgeSensitivity = clamp(pc.ParamA, 0.0, 16.0);
    float maxStretch = clamp(pc.ParamB, 1.0, 3.0);
    float edgeFactor = clamp(gradLen * edgeSensitivity, 0.0, 1.0);
    float stretch = mix(1.0, maxStretch, edgeFactor);
    float invStretch = 1.0 / stretch;

    vec4 sum = vec4(0.0);
    float wSum = 0.0;
    for (int t = 0; t < 12; ++t)
    {
        vec2 d = vec2(kOffsets[t]) - f;
        float pn = dot(d, dir) * stretch;
        float pt = dot(d, vec2(-dir.y, dir.x)) * invStretch;
        float w = DirectionalRadialWeight(pn * pn + pt * pt);
        sum += samples[t] * w;
        wSum += w;
    }

    vec4 result = (abs(wSum) > kEpsilon) ? (sum / wSum) : samples[0];
    result.rgb = clamp(result.rgb, innerMin, innerMax);
    result.a = clamp(result.a, 0.0, 1.0);
    return result;
}

vec4 EvaluateGradientUpscale(vec2 uv)
{
    vec4 c = SampleGradientUpscaleCore(uv);
    float sharpness = clamp(pc.ParamC, 0.0, 1.0);
    if (sharpness <= kEpsilon)
        return c;

    vec3 n = SampleGradientUpscaleCore(uv + vec2(0.0, -pc.DstTexelSize.y)).rgb;
    vec3 s = SampleGradientUpscaleCore(uv + vec2(0.0, pc.DstTexelSize.y)).rgb;
    vec3 w = SampleGradientUpscaleCore(uv + vec2(-pc.DstTexelSize.x, 0.0)).rgb;
    vec3 e = SampleGradientUpscaleCore(uv + vec2(pc.DstTexelSize.x, 0.0)).rgb;

    vec3 lo = min(c.rgb, min(min(n, s), min(w, e)));
    vec3 hi = max(c.rgb, max(max(n, s), max(w, e)));
    float peakWeight = 0.125 + 0.075 * sharpness;

    vec3 headroom = clamp(min(lo, max(vec3(0.0), vec3(1.0) - hi)) / max(hi, vec3(kEpsilon)), 0.0, 1.0);
    vec3 negW = -sqrt(headroom) * peakWeight;
    vec3 denom = max(vec3(kEpsilon), vec3(1.0) + 4.0 * negW);
    vec3 sharpened = (negW * (n + s + w + e) + c.rgb) / denom;
    return vec4(clamp(sharpened, lo, hi), c.a);
}

void main()
{
    if (pc.Mode == 1)
        oColor = EvaluatePerceptualDownsample(vUv);
    else if (pc.Mode == 2)
        oColor = EvaluateGradientUpscale(vUv);
    else
        oColor = EvaluateContourPixelArt(vUv);
}
