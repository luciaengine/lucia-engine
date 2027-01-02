#version 450
// Adapted from Aureliengmz/Glowing-plankton, MIT, Copyright (c) 2027 Lumaris. See ../../Licenses/LICENSE.txt.
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

layout(set = 0, binding = 0) uniform sampler2D uHdr;
layout(set = 0, binding = 1) uniform sampler2D uBloom;
layout(set = 0, binding = 2) uniform sampler2D uRayDist;
layout(set = 0, binding = 3, std140) uniform CompositeUBO {
    vec4 uParams;   // x = exposure (1.75), y = bloomStrength (0.08), z = time, w = displayScale
    vec4 uFlags;    // x = includeSky (0/1), y = upstreamFilmicLook (0/1), z = neutralUndo (0/1), w = rayLenFactor
    vec4 uProj;     // x = proj[2][2], y = proj[3][2] / scale, z = tanHalfFovY, w = aspect
};

float hash(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

vec3 aces(vec3 x) {
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
}

vec3 tone(vec3 c, float expVal) {
    return aces(c * expVal);
}

// Undo Lucia's Neutral curve toe/shoulder when emitting display-referred filmic color.
vec3 neutralInput(vec3 painted) {
    float high = max(painted.r, max(painted.g, painted.b));
    if (high > 0.76) {
        float peak = 0.52 + 0.0576 / max(1.0 - high, 0.06);
        painted = max(vec3(0.0), painted + (painted - high) * (0.15 * (peak - high))) * (peak / high);
    }
    float low = max(0.0, min(painted.r, min(painted.g, painted.b)));
    return painted + (low < 0.04 ? 0.4 * sqrt(low) - low : 0.04);
}

void main() {
    float rayDist = texture(uRayDist, vUv).r;
    if (uFlags.x < 0.5 && rayDist <= 0.0) {
        discard;
    }

    if (rayDist > 0.0) {
        vec2 ndc = vec2(vUv.x * 2.0 - 1.0, 1.0 - vUv.y * 2.0);
        float rayLen = length(vec3(ndc.x * uProj.w * uProj.z, ndc.y * uProj.z, 1.0));
        float axialDist = max(rayDist / max(rayLen, 1e-4), 1e-3);
        gl_FragDepth = clamp(uProj.x + uProj.y / axialDist, 0.0, 1.0);
    } else {
        gl_FragDepth = 0.0;
    }

    float expVal = uParams.x;
    float bloomK = uParams.y;
    float uTime = uParams.z;
    float displayScale = uParams.w;

    vec2 p = 1.0 / vec2(textureSize(uHdr, 0));
    vec3 c = texture(uHdr, vUv).rgb;

    if (uFlags.y > 0.5) {
        vec3 m = tone(c, expVal);
        vec3 a = tone(texture(uHdr, vUv + vec2(-1.0, -1.0) * p).rgb, expVal);
        vec3 b = tone(texture(uHdr, vUv + vec2(1.0, -1.0) * p).rgb, expVal);
        vec3 d = tone(texture(uHdr, vUv + vec2(-1.0, 1.0) * p).rgb, expVal);
        vec3 e = tone(texture(uHdr, vUv + p).rgb, expVal);
        const vec3 L = vec3(0.3, 0.59, 0.11);
        float lm = dot(m, L);
        float la = dot(a, L);
        float lb = dot(b, L);
        float ld = dot(d, L);
        float le = dot(e, L);
        vec2 dir = vec2(-((la + lb) - (ld + le)), (la + ld) - (lb + le));
        float mn = min(lm, min(min(la, lb), min(ld, le)));
        float mx = max(lm, max(max(la, lb), max(ld, le)));
        dir = clamp(dir / (min(abs(dir.x), abs(dir.y)) + 0.03), -4.0, 4.0) * p;
        if (mx - mn > 0.03 && lm < mx * 0.98) {
            c = 0.5 * (texture(uHdr, vUv - dir * 0.17).rgb + texture(uHdr, vUv + dir * 0.17).rgb);
        }
        c = c + texture(uBloom, vUv).rgb * bloomK;
        vec2 q = vUv - 0.5;
        c *= 1.0 - 0.55 * dot(q, q);
        c = tone(c, expVal);
        float lum = dot(c, L);
        c = clamp(mix(vec3(lum), c, 1.06), 0.0, 1.0);
        // Subtle dither in linear space matching upstream grain feel.
        float g = hash(gl_FragCoord.xy + fract(uTime * 7.13) * 917.0) - 0.5;
        c = max(c + g * 0.012 * (1.0 - 0.7 * lum), vec3(0.0));
        if (uFlags.z > 0.5) {
            c = neutralInput(c);
        }
        outColor = vec4(c * displayScale, 1.0);
    } else {
        vec3 hdrOut = c + texture(uBloom, vUv).rgb * bloomK;
        outColor = vec4(max(hdrOut, vec3(0.0)) * (expVal * displayScale * 0.5), 1.0);
    }
}
