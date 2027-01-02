#version 450
// Adapted from Aureliengmz/Glowing-plankton, MIT, Copyright (c) 2027 Lumaris. See ../../Licenses/LICENSE.txt.
layout(location = 0) in vec4 aD;
layout(location = 1) in vec3 aC;

layout(location = 0) out vec3 vC;
layout(location = 1) out vec2 vLocal;

layout(set = 0, binding = 0, std140) uniform StarUBO {
    mat4 uVP;
    vec4 uCamPxs;     // xyz = uCam, w = uPxs
    vec4 uTimeResBri; // x = uTime, y = resW, z = resH, w = starBrightness
};

const vec2 kQuad[6] = vec2[6](
    vec2(-1.0, -1.0), vec2(1.0, -1.0), vec2(1.0, 1.0),
    vec2(-1.0, -1.0), vec2(1.0, 1.0), vec2(-1.0, 1.0));

void main() {
    vec2 corner = kQuad[gl_VertexIndex];
    vec3 d = normalize(aD.xyz);
    vec4 clip = uVP * vec4(uCamPxs.xyz + d * 50.0, 1.0);
    float a = atan(d.x, -d.z);
    float uTime = uTimeResBri.x;
    float tw = 1.0 + 0.35 * (1.0 - d.y) * sin(uTime * (2.0 + 5.0 * fract(aD.w * 91.0)) + aD.x * 900.0) * sin(uTime * 1.7 + aD.z * 500.0);
    float da = a + 0.30;
    float ext = smoothstep(0.028, 0.24, d.y) * (1.0 - 0.85 * exp(-(da * da) * 3.0) * exp(-d.y * 6.0));
    float m = pow(max(aD.w, 0.0), 0.72);
    float s = uCamPxs.w * (1.5 + 1.5 * clamp(m - 0.35, 0.0, 1.6));
    float diamPx = s * 2.0;
    clip.xy += corner * (diamPx / max(uTimeResBri.yz, vec2(1.0))) * clip.w;
    gl_Position = clip;
    vLocal = corner;
    vC = mix(vec3(dot(aC, vec3(0.33))), aC, 1.5) * m * ext * tw * uTimeResBri.w;
}
