#version 450
// Adapted from Aureliengmz/Glowing-plankton, MIT, Copyright (c) 2027 Lumaris. See ../../Licenses/LICENSE.txt.
layout(location = 0) in vec3 vP;
layout(location = 1) in vec3 vN;
layout(location = 2) in vec2 vT;
layout(location = 3) in float vA;
layout(location = 0) out vec4 o;

#include "gp_common.glsl"

layout(set = 0, binding = 0) uniform sampler2D uD;
layout(set = 0, binding = 1) uniform sampler2D uN;
layout(set = 0, binding = 2) uniform sampler2D uPlk;
layout(set = 0, binding = 3, std140) uniform RockUBO {
    mat4 uVP;
    vec4 uCamMir; // xyz = camPos, w = uMir
    vec4 uGlow;   // rgb = glowColor, w = glowIntensity
};

float plkI(vec2 xz, float lod) {
    vec4 s = textureLod(uPlk, simUV(xz), lod);
    return s.r + 0.55 * s.g;
}

vec3 glowE(vec2 xz, float H, out vec2 g) {
    float l = log2(max(H, 0.03) / (DOM / float(textureSize(uPlk, 0).x))) + 0.9;
    float e = 0.05 * exp2(l) * 0.5;
    float a = plkI(xz, l);
    float b = plkI(xz, l + 1.6);
    g = vec2(plkI(xz + vec2(e, 0.0), l) - plkI(xz - vec2(e, 0.0), l),
             plkI(xz + vec2(0.0, e), l) - plkI(xz - vec2(0.0, e), l)) / max(a, 1e-3);
    return uGlow.rgb * uGlow.w * (a * 0.62 + b * 0.38) * 1.9;
}

void main() {
    if (uCamMir.w < 0.0 && vP.y < -0.01) discard;
    vec3 N = normalize(vN);
    vec3 V = normalize(uCamMir.xyz - vP);
    vec3 a = texture(uD, vT).rgb;
    a *= a;
    vec3 m = texture(uN, vT).xyz * 2.0 - 1.0;
    vec3 dp1 = dFdx(vP);
    vec3 dp2 = dFdy(vP);
    vec2 du1 = dFdx(vT);
    vec2 du2 = dFdy(vT);
    vec3 p2 = cross(dp2, N);
    vec3 p1 = cross(N, dp1);
    vec3 T = p2 * du1.x + p1 * du2.x;
    vec3 B = p2 * du1.y + p1 * du2.y;
    float iv = inversesqrt(max(dot(T, T), dot(B, B)) + 1e-20);
    vec3 n = normalize(T * iv * m.x + B * iv * m.y + N * m.z);
    a = mix(vec3(dot(a, vec3(0.3, 0.5, 0.2))), a, 0.75);
    float wet = smoothstep(0.13, 0.02, vP.y + 0.07 * (vnoise(vP.xz * 9.0) - 0.5));
    a *= mix(1.0, 0.26, wet);
    float ao = vA * vA * 0.9 + 0.1;

    vec3 sky = mix(vec3(0.030, 0.052, 0.090), vec3(0.014, 0.030, 0.075), clamp(n.y * 0.5 + 0.5, 0.0, 1.0)) *
               (0.35 + 0.65 * clamp(n.y * 0.5 + 0.5, 0.0, 1.0));
    float kSky = clamp(dot(n, normalize(vec3(-0.30, 0.10, -0.95))) * 0.5 + 0.5, 0.0, 1.0);
    float kSky2 = kSky * kSky;
    sky += vec3(0.16, 0.075, 0.026) * (kSky2 * kSky2);
    vec3 c = a * sky * ao * 1.9;

    float hy = abs(vP.y);
    vec2 g;
    vec3 E = glowE(vP.xz + N.xz * 0.10, 0.12 + hy * 0.8, g);
    vec3 L = normalize(vec3(g.x * 1.2 + N.x * 0.7, -sign(vP.y + 0.02) * (hy + 0.08) * 3.0, g.y * 1.2 + N.z * 0.7));
    float up = 0.35 + 0.65 * clamp(dot(n, L) * 0.6 + 0.4, 0.0, 1.0);
    c += a * E * up * (0.4 + 0.6 * ao) * exp(-hy * 3.4) * 1.7 * smoothstep(-0.15, 0.75, dot(n, L));

    float om = 1.0 - clamp(dot(n, V), 0.0, 1.0);
    float om2 = om * om;
    float f = 0.02 + 0.98 * (om2 * om2 * om);
    vec3 r = reflect(-V, n);
    c += (0.12 + 1.5 * wet) * f * (
        mix(vec3(0.05, 0.08, 0.12), vec3(0.012, 0.028, 0.07), clamp(r.y, 0.0, 1.0)) * 0.8 * step(-0.2, r.y) +
        E * 0.35 * clamp(-r.y + 0.5, 0.0, 1.0)) * ao;
    o = vec4(max(c, 0.0), length(vP - uCamMir.xyz));
}
