#version 450
// Adapted from Aureliengmz/Glowing-plankton, MIT, Copyright (c) 2027 Lumaris. See ../../Licenses/LICENSE.txt.
#include "gp_common.glsl"

layout(location = 0) out vec4 vC;
layout(location = 1) out float vD;
layout(location = 2) out vec2 vLocal;

layout(set = 0, binding = 0) uniform sampler2D uPart;
layout(set = 0, binding = 1) uniform sampler2D uRipN;
layout(set = 0, binding = 2) uniform sampler2D uSurf;
layout(set = 0, binding = 4, std140) uniform PartDrawUBO {
    mat4 uVP;
    vec4 uCamPx;  // xyz = uCam, w = uPx
    vec4 uLTW;    // x = uL, y = uT, z = uW, w = uGain
    vec4 uRes;    // xy = uRes, z = ripScale, w = 0
    vec4 uGlow;   // rgb = tint scale, w = glowIntensity
};

const vec2 kQuad[6] = vec2[6](
    vec2(-1.0, -1.0), vec2(1.0, -1.0), vec2(1.0, 1.0),
    vec2(-1.0, -1.0), vec2(1.0, 1.0), vec2(-1.0, 1.0));

void main() {
    int W = int(uLTW.z + 0.5);
    ivec2 id = ivec2(gl_InstanceIndex % W, gl_InstanceIndex / W);
    vec4 s = texelFetch(uPart, id, 0);
    if (s.w <= 0.0) {
        gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
        vC = vec4(0.0);
        vD = 0.0;
        vLocal = vec2(2.0);
        return;
    }
    vec2 corner = kQuad[gl_VertexIndex];
    vec3 h = hash32(vec2(id) + 0.5);
    vec2 xz = s.xy + DOMC;
    vec4 A = textureLod(uSurf, xz / uLTW.x, 1.0);
    vec4 R = textureLod(uRipN, ripUV(xz), 0.0);
    R.xyz *= uRes.z;
    vec3 toC = uCamPx.xyz - vec3(xz.x, 0.0, xz.y);
    float cs = toC.y / max(length(toC), 1e-4);
    float app = s.z * mix(0.42, 0.75, cs);
    vec2 sl = A.yz + R.yz;
    vec3 P = vec3(xz.x, A.x + R.x - app, xz.y);
    P.xz += sl * s.z * 0.33;
    vec4 clip = uVP * vec4(P, 1.0);
    float w = max(clip.w, 1e-4);
    vD = length(P - uCamPx.xyz);
    float size = (0.0022 + 0.0058 * h.z * h.z * h.z * h.z) * (1.0 + s.z * 1.5) * uCamPx.w / w;
    float ps = clamp(size, 1.3, 7.0);
    float pulse = smoothstep(1.0, 0.93, s.w) * pow(max(s.w, 0.0), 1.6) * (0.7 + 0.5 * sin(uLTW.y * (9.0 + 20.0 * h.y) + h.x * 40.0));
    float hy = max(h.y, 0.0);
    float hy2 = hy * hy;
    float hy4 = hy2 * hy2;
    float hy11 = hy4 * hy4 * hy2 * hy;
    float b = (0.30 + 9.0 * hy11) * pulse * min(size * size / (ps * ps), 1.0) * exp(-s.z * 2.6);
    float ci = clamp(cs, 0.0, 1.0);
    float om = 1.0 - ci;
    float om2 = om * om;
    float F = om2 * om2 * om;
    b *= 1.0 - F;
    float diamPx = ps * 2.0;
    clip.xy += corner * (diamPx / max(uRes.xy, vec2(1.0))) * clip.w;
    gl_Position = clip;
    vLocal = corner;
    vec3 baseA = mix(vec3(0.05, 0.62, 1.0), uGlow.rgb, 0.35);
    vec3 baseB = mix(vec3(0.35, 0.95, 1.0), uGlow.rgb, 0.15);
    vC = vec4(mix(baseA, baseB, h.x) * b * uGlow.w, 1.0);
}
