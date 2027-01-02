#version 450
// Adapted from Aureliengmz/Glowing-plankton, MIT, Copyright (c) 2027 Lumaris. See ../../Licenses/LICENSE.txt.
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 o;

#include "gp_common.glsl"

layout(set = 0, binding = 0) uniform sampler2D uVel;
layout(set = 0, binding = 1) uniform sampler2D uShore;
layout(set = 0, binding = 2, std140) uniform AdvUBO {
    vec4 uParams;     // x = uDt, y = uT, z = vorticityStrength, w = uNSeg
    vec4 uSeg[10];    // ax, az, bx, bz
    vec4 uSegP[10];   // radius, push, vx, vz
};

float curlAt(vec2 uv, vec2 px) {
    return texture(uVel, uv + vec2(px.x, 0.0)).y -
           texture(uVel, uv - vec2(px.x, 0.0)).y -
           texture(uVel, uv + vec2(0.0, px.y)).x +
           texture(uVel, uv - vec2(0.0, px.y)).x;
}

void main() {
    float uDt = uParams.x;
    float uT = uParams.y;
    float vort = uParams.z;
    int nSeg = int(uParams.w + 0.5);

    vec2 px = 1.0 / vec2(textureSize(uVel, 0));
    vec2 v0 = texture(uVel, vUv).xy;
    vec2 v = texture(uVel, vUv - v0 * uDt / DOM).xy * exp(-uDt * 0.85);

    float w = curlAt(vUv, px);
    vec2 g = vec2(
        abs(curlAt(vUv + vec2(px.x, 0.0), px)) - abs(curlAt(vUv - vec2(px.x, 0.0), px)),
        abs(curlAt(vUv + vec2(0.0, px.y), px)) - abs(curlAt(vUv - vec2(0.0, px.y), px)));
    g /= length(g) + 1e-4;
    v += vec2(g.y, -g.x) * w * uDt * vort;

    vec2 xz = (vUv - 0.5) * DOM + DOMC;
    for (int i = 0; i < NSEG; i++) {
        if (i >= nSeg) break;
        float r = uSegP[i].x * 1.15;
        float d = segD(xz, uSeg[i]);
        if (d > r * 3.0) continue;
        v = mix(v, uSegP[i].zw, 0.75 * exp(-d * d / (r * r)));
    }

    v += uDt * 0.012 * vec2(sin(xz.y * 0.9 + uT * 0.13), cos(xz.x * 0.8 - uT * 0.11));
    float sh = texture(uShore, vUv).r;
    v *= smoothstep(0.52, 0.44, sh);
    vec2 e = min(vUv, 1.0 - vUv);
    v *= smoothstep(0.0, 0.04, min(e.x, e.y));
    o = vec4(clamp(v, -3.0, 3.0), 0.0, 1.0);
}
