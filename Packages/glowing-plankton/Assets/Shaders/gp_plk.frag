#version 450
// Adapted from Aureliengmz/Glowing-plankton, MIT, Copyright (c) 2027 Lumaris. See ../../Licenses/LICENSE.txt.
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 o;

#include "gp_common.glsl"

layout(set = 0, binding = 0) uniform sampler2D uSrc;
layout(set = 0, binding = 1) uniform sampler2D uVel;
layout(set = 0, binding = 2) uniform sampler2D uRipN;
layout(set = 0, binding = 3) uniform sampler2D uShore;
layout(set = 0, binding = 4) uniform sampler2D uSurf;

layout(set = 0, binding = 5, std140) uniform PlkUBO {
    vec4 uParams;   // x = uDt, y = uT, z = uL, w = uNSeg
    vec4 uDecay;    // x = flashTau (0.17), y = afterglowTau (1.0), z = refillTau (7.0), w = filamentDensity (1.0)
    vec4 uSeg[10];  // ax, az, bx, bz
    vec4 uSegP[10]; // radius, push, vx, vz
    vec4 uSegG[3];  // packed 10 excitation floats (x,y,z,w; x,y,z,w; x,y)
    vec4 uRing[4];  // x, z, age, strength
};

float getSegG(int i) {
    if (i < 4) return uSegG[0][i];
    if (i < 8) return uSegG[1][i - 4];
    return uSegG[2][i - 8];
}

void main() {
    float uDt = uParams.x;
    float uT = uParams.y;
    int nSeg = int(uParams.w + 0.5);
    float flashTau = max(uDecay.x, 0.02);
    float afterglowTau = max(uDecay.y, 0.05);
    float refillTau = max(uDecay.z, 0.25);
    float densScale = max(uDecay.w, 0.0);

    vec2 xz = (vUv - 0.5) * DOM + DOMC;
    vec2 px = 1.0 / vec2(textureSize(uVel, 0));
    float tx = DOM * px.x;
    vec2 v = texture(uVel, vUv).xy;
    vec4 s = texture(uSrc, vUv - v * uDt / DOM);
    vec2 dx = (texture(uVel, vUv + vec2(px.x, 0.0)).xy - texture(uVel, vUv - vec2(px.x, 0.0)).xy) / (2.0 * tx);
    vec2 dy = (texture(uVel, vUv + vec2(0.0, px.y)).xy - texture(uVel, vUv - vec2(0.0, px.y)).xy) / (2.0 * tx);
    float shear = length(vec4(dx, dy));

    vec4 rp = texture(uRipN, ripUV(xz));
    float sh = (texture(uShore, vUv).r - 0.5) * 1.2;
    float dens = 0.35 + 1.3 * smoothstep(0.25, 0.75, fbm(xz * 1.7 + vec2(uT * 0.02, 0.0)));
    {
        vec2 q = xz * vec2(5.2, 6.4);
        q += 2.2 * vec2(vnoise(xz * 2.3 + uT * 0.05), vnoise(xz * 2.3 + 17.0));
        float rg = 1.0 - abs(2.0 * vnoise(q) - 1.0);
        float r2 = 1.0 - abs(2.0 * vnoise(q * 2.7 + 5.0) - 1.0);
        float rg2 = rg * rg;
        float rg4 = rg2 * rg2;
        float r2_2 = r2 * r2;
        float r2_5 = r2_2 * r2_2 * r2;
        dens *= 0.10 + 2.3 * rg4 + 0.7 * r2_5;
    }
    dens *= densScale;

    float st = max(shear - 3.2, 0.0) * 0.22 + max(abs(rp.w) - 0.62, 0.0) * 0.8 + max(length(rp.yz) - 1.0, 0.0) * 0.6;
    for (int i = 0; i < NSEG; i++) {
        if (i >= nSeg) break;
        float r = uSegP[i].x;
        float d = segD(xz, uSeg[i]);
        if (d > r * 3.0) continue;
        st += getSegG(i) * exp(-d * d / (r * r * 0.55));
    }

    for (int i = 0; i < 4; i++) {
        vec4 q = uRing[i];
        if (q.w <= 0.0) continue;
        vec2 e2 = xz - q.xy;
        vec2 dir = normalize(e2 + 1e-5);
        float rr = 0.06 + 0.36 * q.z;
        float w = 0.016 + 0.040 * q.z;
        float an = 0.10 + 2.0 * smoothstep(0.35, 0.8, vnoise(dir * 4.5 + q.xy * 9.0 + q.z * 1.5));
        float l2 = length(e2);
        float rk = rr * (0.72 + 0.5 * vnoise(dir * 3.0 + q.xy * 5.0));
        float d1 = (l2 - rk) / w;
        float d2 = (l2 - rr * 0.58) / w;
        st += q.w * 7.5 * an * exp(-3.4 * q.z) * (
            exp(-(d1 * d1)) +
            0.55 * smoothstep(0.15, 0.5, q.z) * exp(-(d2 * d2)));
    }

    st = min(st, 11.0);
    float f = st * dens * (0.15 + 0.85 * s.b) * step(sh, 0.03);
    s.r = s.r * exp(-uDt / flashTau) + f * uDt * 19.0;
    s.g = s.g * exp(-uDt / afterglowTau) + f * uDt * 4.4;
    s.b = clamp(s.b + (1.0 - s.b) * uDt / refillTau - f * uDt * 0.55, 0.0, 1.0);
    vec2 e = min(vUv, 1.0 - vUv);
    float ed = smoothstep(0.0, 0.05, min(e.x, e.y));
    o = vec4(min(s.r, 8.0) * ed, min(s.g, 4.0) * ed, s.b, f * ed);
}
