// AF-NTC Anisotropic Footprint-Conditioned Neural Texture Compression GLSL helpers.
// Adapted from https://github.com/maxliebscher/afntc (MIT License, Copyright (c) 2026 wrong-nebula).
// Provides closed-form 2x2 SVD anisotropic footprint extraction, conditioning encoders,
// decoder activations, octahedral normal decoding, and tap-line sampling utilities.

#ifndef AFNTC_DECODE_GLSL
#define AFNTC_DECODE_GLSL

const float AFNTC_PI = 3.14159265358979323846;
const float AFNTC_NEG_LOG2E = -1.4426950408889634;

// Span mode enum matching AFNTC header `span_mode`
const int AFNTC_SPAN_LINEAR = 0;
const int AFNTC_SPAN_EXCESS_SQRT = 1;
const int AFNTC_SPAN_EXCESS_BLEND = 2;

// Activation enum matching AFNTC header `activation`
const int AFNTC_ACT_RELU = 0;
const int AFNTC_ACT_SILU = 1;
const int AFNTC_ACT_RELU2 = 2;
const int AFNTC_ACT_GELU = 3;
const int AFNTC_ACT_SIN = 4;

float afntc_sigmoid(float x) {
    return 1.0 / (1.0 + exp2(clamp(x * AFNTC_NEG_LOG2E, -80.0, 80.0)));
}

float afntc_activation(float x, int actMode) {
    if (actMode == AFNTC_ACT_RELU) {
        return max(x, 0.0);
    }
    if (actMode == AFNTC_ACT_SILU) {
        return x * afntc_sigmoid(x);
    }
    if (actMode == AFNTC_ACT_RELU2) {
        float r = max(x, 0.0);
        return r * r;
    }
    if (actMode == AFNTC_ACT_GELU) {
        return x * afntc_sigmoid(1.702 * x);
    }
    if (actMode == AFNTC_ACT_SIN) {
        return sin(x);
    }
    return max(x, 0.0);
}

// Closed-form 2x2 SVD anisotropic ellipse from screen-space UV derivatives.
void afntc_compute_footprint(
    vec2 uv,
    float baseRes,
    out float minorLod,
    out float aspect,
    out float theta
) {
    vec2 jx = dFdx(uv) * baseRes;
    vec2 jy = dFdy(uv) * baseRes;

    float a = jx.x * jx.x + jy.x * jy.x;
    float c = jx.y * jx.y + jy.y * jy.y;
    float b = jx.x * jx.y + jy.x * jy.y;

    float trace = a + c;
    float diff = a - c;
    float disc = sqrt(diff * diff + 4.0 * b * b + 1e-10);

    float eigMax = max(0.5 * (trace + disc), 1e-6);
    float eigMin = max(0.5 * (trace - disc), 1e-6);

    minorLod = clamp(0.5 * log2(eigMin), 0.0, 6.0);
    aspect = clamp(sqrt(eigMax / eigMin), 1.0, 16.0);
    theta = 0.5 * atan(2.0 * b, diff);
}

float afntc_compute_span_factor(float aspect, int spanMode) {
    float asp = clamp(aspect, 1.0, 16.0);
    if (spanMode == AFNTC_SPAN_EXCESS_SQRT) {
        return sqrt(max(asp * asp - 1.0, 0.0));
    }
    if (spanMode == AFNTC_SPAN_EXCESS_BLEND) {
        return sqrt(max(asp * asp - 0.75, 0.0));
    }
    return asp;
}

vec3 afntc_encode_footprint_raw3(float minorLod, float aspect, float theta) {
    float lodN = clamp(minorLod, 0.0, 6.0) * 0.25;
    float logA = log2(clamp(aspect, 1.0, 16.0)) * 0.25;
    float thWrap = mod(mod(theta, AFNTC_PI) + AFNTC_PI, AFNTC_PI);
    return vec3(lodN, logA, thWrap / AFNTC_PI);
}

vec4 afntc_encode_footprint_trig4(float minorLod, float aspect, float theta) {
    float lodN = clamp(minorLod, 0.0, 6.0) * 0.25;
    float logA = log2(clamp(aspect, 1.0, 16.0)) * 0.25;
    float twoT = 2.0 * theta;
    return vec4(lodN, logA, cos(twoT), sin(twoT));
}

void afntc_encode_footprint_trig6(
    float minorLod,
    float aspect,
    float theta,
    out vec4 c0,
    out vec2 c1
) {
    float lodN = clamp(minorLod, 0.0, 6.0) * 0.25;
    float aspC = clamp(aspect, 1.0, 16.0);
    float logA = log2(aspC) * 0.25;
    float twoT = 2.0 * theta;
    float excess = sqrt(max(aspC * aspC - 1.0, 0.0)) / 12.0;
    c0 = vec4(lodN, logA, cos(twoT), sin(twoT));
    c1 = vec2(lodN * logA, excess);
}

vec4 afntc_encode_footprint_jacobian4(float minorLod, float aspect, float theta) {
    float lodN = clamp(minorLod, 0.0, 6.0) * 0.25;
    float aspC = clamp(aspect, 1.0, 16.0);
    float ecc = (aspC - 1.0) / (aspC + 1.0);
    float twoT = 2.0 * theta;
    float c2 = cos(twoT);
    float s2 = sin(twoT);
    return vec4(lodN, 0.5 * (1.0 + ecc * c2), 0.5 * ecc * s2, 0.5 * (1.0 - ecc * c2));
}

// Decode octahedral (u, v) in [-1, 1]^2 hemisphere coordinates to [0, 1]-encoded (nx, ny).
vec2 afntc_decode_oct_to_nxny(vec2 octRaw) {
    vec2 uv = tanh(octRaw);
    float nzRaw = 1.0 - abs(uv.x) - abs(uv.y);
    float t = max(-nzRaw, 0.0);
    float nx = uv.x + (uv.x >= 0.0 ? -t : t);
    float ny = uv.y + (uv.y >= 0.0 ? -t : t);
    float nz = max(nzRaw, 0.05);
    float invLen = inversesqrt(nx * nx + ny * ny + nz * nz + 1e-8);
    return clamp(vec2(nx, ny) * invLen * 0.5 + 0.5, 0.0, 1.0);
}

vec3 afntc_normal_rgb_from_enc(vec2 nEnc) {
    float nx = clamp(nEnc.x * 2.0 - 1.0, -1.0, 1.0);
    float ny = clamp(nEnc.y * 2.0 - 1.0, -1.0, 1.0);
    float nz = sqrt(max(1.0 - nx * nx - ny * ny, 1e-4));
    return vec3(nEnc, nz * 0.5 + 0.5);
}

// Sample a 4-tap anisotropic line along the ellipse major axis and return centered mean in [-1, 1].
vec4 afntc_sample_aniso_4tap(
    sampler2D pyrTex,
    vec2 uv,
    float minorLod,
    float aspect,
    float theta,
    float baseRes,
    float pyrRes,
    float spanScale,
    int spanMode,
    float lodBiasShift,
    float maxMipLevel,
    vec4 tapOffsets,
    vec4 tapWeights
) {
    float lodBias = log2(baseRes / pyrRes);
    float aspEff = afntc_compute_span_factor(aspect, spanMode);
    float span = exp2(minorLod) * aspEff * (spanScale / baseRes);
    vec2 dir = vec2(cos(theta), sin(theta)) * span;
    float lodPyr = clamp(minorLod - lodBias + lodBiasShift, 0.0, maxMipLevel);

    vec4 s0 = textureLod(pyrTex, fract(uv + dir * tapOffsets.x), lodPyr) * 2.0 - 1.0;
    vec4 s1 = textureLod(pyrTex, fract(uv + dir * tapOffsets.y), lodPyr) * 2.0 - 1.0;
    vec4 s2 = textureLod(pyrTex, fract(uv + dir * tapOffsets.z), lodPyr) * 2.0 - 1.0;
    vec4 s3 = textureLod(pyrTex, fract(uv + dir * tapOffsets.w), lodPyr) * 2.0 - 1.0;
    return s0 * tapWeights.x + s1 * tapWeights.y + s2 * tapWeights.z + s3 * tapWeights.w;
}

// Sample a 2-tap anisotropic line along the ellipse major axis (used for aux high-res pyramid).
vec4 afntc_sample_aniso_2tap(
    sampler2D pyrTex,
    vec2 uv,
    float minorLod,
    float aspect,
    float theta,
    float baseRes,
    float pyrRes,
    float spanScale,
    int spanMode,
    float lodBiasShift,
    float maxMipLevel,
    vec2 tapOffsets,
    vec2 tapWeights
) {
    float lodBias = log2(baseRes / pyrRes);
    float aspEff = afntc_compute_span_factor(aspect, spanMode);
    float span = exp2(minorLod) * aspEff * (spanScale / baseRes);
    vec2 dir = vec2(cos(theta), sin(theta)) * span;
    float lodPyr = clamp(minorLod - lodBias + lodBiasShift, 0.0, maxMipLevel);

    vec4 s0 = textureLod(pyrTex, fract(uv + dir * tapOffsets.x), lodPyr) * 2.0 - 1.0;
    vec4 s1 = textureLod(pyrTex, fract(uv + dir * tapOffsets.y), lodPyr) * 2.0 - 1.0;
    return s0 * tapWeights.x + s1 * tapWeights.y;
}

#endif // AFNTC_DECODE_GLSL
