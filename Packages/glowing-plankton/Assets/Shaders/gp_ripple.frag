#version 450
// Adapted from Aureliengmz/Glowing-plankton, MIT, Copyright (c) 2027 Lumaris. See ../../Licenses/LICENSE.txt.
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 o;

#include "gp_common.glsl"

layout(set = 0, binding = 0) uniform sampler2D uSrc;
layout(set = 0, binding = 1) uniform sampler2D uShore;
layout(set = 0, binding = 2) uniform sampler2D uSurf;
layout(set = 0, binding = 3) uniform sampler2D uVel;
layout(set = 0, binding = 4) uniform sampler2D uLow;

layout(set = 0, binding = 5, std140) uniform RippleUBO {
    vec4 uParams;   // x = uDt, y = uL, z = hollowDepth, w = damping
    vec4 uW03;      // W[0..3]
    vec4 uW46;      // W[4..6], 0
    vec4 uFing[4];  // prev xz, next xz
    vec4 uFingP[4]; // od, d, R, 0
    vec4 uImp[8];   // x, z, radius, depth
};

float band(int l) {
    vec2 ts = vec2(textureSize(uSrc, l));
    vec2 p = vUv * ts - 0.5;
    vec2 f = fract(p);
    p = floor(p);
    vec2 f2 = f * f;
    vec2 f3 = f2 * f;
    float L = float(l);
    vec2 w0 = (1.0 - 3.0 * f + 3.0 * f2 - f3) / 6.0;
    vec2 w1 = (4.0 - 6.0 * f2 + 3.0 * f3) / 6.0;
    vec2 w3 = f3 / 6.0;
    vec2 w2 = 1.0 - w0 - w1 - w3;
    vec2 g0 = w0 + w1;
    vec2 g1 = w2 + w3;
    vec2 a = (p - 0.5 + w1 / g0) / ts;
    vec2 b = (p + 1.5 + w3 / g1) / ts;
    return (textureLod(uSrc, a, L).r * g0.x + textureLod(uSrc, vec2(b.x, a.y), L).r * g1.x) * g0.y +
           (textureLod(uSrc, vec2(a.x, b.y), L).r * g0.x + textureLod(uSrc, b, L).r * g1.x) * g1.y;
}

float low() {
    vec2 ts = vec2(textureSize(uLow, 0));
    vec2 p = vUv * ts - 0.5;
    vec2 f = fract(p);
    p = floor(p);
    vec2 f2 = f * f;
    vec2 f3 = f2 * f;
    vec2 w0 = (1.0 - 3.0 * f + 3.0 * f2 - f3) / 6.0;
    vec2 w1 = (4.0 - 6.0 * f2 + 3.0 * f3) / 6.0;
    vec2 w3 = f3 / 6.0;
    vec2 w2 = 1.0 - w0 - w1 - w3;
    vec2 g0 = w0 + w1;
    vec2 g1 = w2 + w3;
    vec2 a = (p - 0.5 + w1 / g0) / ts;
    vec2 b = (p + 1.5 + w3 / g1) / ts;
    return (texture(uLow, a).r * g0.x + texture(uLow, vec2(b.x, a.y)).r * g1.x) * g0.y +
           (texture(uLow, vec2(a.x, b.y)).r * g0.x + texture(uLow, b).r * g1.x) * g1.y;
}

float dent(vec2 d, float R) {
    float q = dot(d, d) / (R * R);
    return q > 9.0 ? 0.0 : (1.0 - q) * exp(-q);
}

void main() {
    float uDt = uParams.x;
    float uL = uParams.y;
    float hollowScale = uParams.z;
    float damping = uParams.w;

    ivec2 id = ivec2(gl_FragCoord.xy);
    vec4 c = texelFetch(uSrc, id, 0);
    vec2 px = 1.0 / vec2(textureSize(uSrc, 0));
    vec2 xz = (vUv - 0.5) * RDOM + RDC;
    float sh = (texture(uShore, simUV(xz)).r - 0.5) * 1.2;
    float a = uW03.x * c.r + (uW03.y - uW03.x) * band(1) + low();
    float vm = 0.25 * (
        textureLod(uSrc, vUv + vec2(px.x, 0.0), 0.0).g +
        textureLod(uSrc, vUv - vec2(px.x, 0.0), 0.0).g +
        textureLod(uSrc, vUv + vec2(0.0, px.y), 0.0).g +
        textureLod(uSrc, vUv - vec2(0.0, px.y), 0.0).g);
    float v = mix(c.g, vm, 0.045) - 9.81 * a * uDt;

    vec2 vp = 1.0 / vec2(textureSize(uVel, 0));
    vec2 su = simUV(xz);
    float cu = (
        texture(uVel, su + vec2(vp.x, 0.0)).y -
        texture(uVel, su - vec2(vp.x, 0.0)).y -
        texture(uVel, su + vec2(0.0, vp.y)).x +
        texture(uVel, su - vec2(0.0, vp.y)).x) / (2.0 * DOM * vp.x);
    v -= uDt * min(cu * cu * 0.012, 2.0);
    v *= exp(-uDt * damping);
    float h = c.r + v * uDt;

    for (int i = 0; i < 4; i++) {
        vec4 q = uFingP[i];
        if (q.z <= 0.0) continue;
        vec2 mv = uFing[i].zw - uFing[i].xy;
        float sp = length(mv);
        vec2 dir = mv / max(sp, 1e-5);
        vec2 perp = vec2(-dir.y, dir.x);
        vec2 e0 = xz - uFing[i].xy;
        vec2 e1 = xz - uFing[i].zw;
        float al = 1.0 + min(sp * 14.0, 0.9);
        if (sp < 1e-4) {
            h += q.z * 0.52 * hollowScale * (q.x - q.y) * dent(e1, q.z);
        } else {
            vec2 el0 = vec2(dot(e0, dir) / al, dot(e0, perp));
            vec2 el1 = vec2(dot(e1, dir) / al, dot(e1, perp));
            h += q.z * 0.52 * hollowScale * (q.x * dent(el0, q.z) - q.y * dent(el1, q.z));
            vec2 b = e1 - dir * q.z * 1.1;
            h += min(sp, 0.05) * 0.16 * q.y * hollowScale * exp(-dot(b, b) / (q.z * q.z * 0.8));
            h += sp * 0.10 * q.y * hollowScale * (vnoise(xz * 34.0 + uFing[i].zw * 60.0) - 0.5) * exp(-dot(e1, e1) / (q.z * q.z * 1.4));
        }
    }

    for (int i = 0; i < 8; i++) {
        vec4 q = uImp[i];
        if (q.z <= 0.0) continue;
        vec2 d = xz - q.xy;
        vec2 n = normalize(d + 1e-5);
        h -= q.w * hollowScale * dent(d * (1.0 + 0.42 * (vnoise(n * 2.6 + q.xy * 17.0) - 0.5)), q.z);
    }

    v += smoothstep(-0.16, -0.03, sh) * smoothstep(0.02, -0.02, sh) * texture(uSurf, xz / uL).r * uDt * 0.8;
    vec2 e = min(vUv, 1.0 - vUv);
    float ed = smoothstep(0.0, 0.06, min(e.x, e.y));
    h *= mix(0.9, 1.0, ed);
    v *= mix(0.9, 1.0, ed);
    if (sh > 0.02) {
        h *= 0.8;
        v *= 0.8;
    }
    o = vec4(clamp(h, -0.16, 0.16), clamp(v, -3.0, 3.0), 0.0, 1.0);
}
