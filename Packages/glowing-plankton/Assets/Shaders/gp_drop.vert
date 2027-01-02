#version 450
// Adapted from Aureliengmz/Glowing-plankton, MIT, Copyright (c) 2027 Lumaris. See ../../Licenses/LICENSE.txt.
layout(location = 0) in vec4 aP;
layout(location = 1) in vec4 aQ;

layout(location = 0) out vec4 vC;
layout(location = 1) out float vD;
layout(location = 2) out vec2 vDir;
layout(location = 3) out vec2 vLocal;

layout(set = 0, binding = 1, std140) uniform DropUBO {
    mat4 uVP;
    vec4 uCamPx; // xyz = uCam, w = uPx
    vec4 uRes;   // xy = uRes, z = glowIntensity, w = 0
    vec4 uGlow;  // rgb = tint
};

const vec2 kQuad[6] = vec2[6](
    vec2(-1.0, -1.0), vec2(1.0, -1.0), vec2(1.0, 1.0),
    vec2(-1.0, -1.0), vec2(1.0, 1.0), vec2(-1.0, 1.0));

void main() {
    vec2 corner = kQuad[gl_VertexIndex];
    vec4 clip = uVP * vec4(aP.xyz, 1.0);
    vec4 q = uVP * vec4(aP.xyz + aQ.xyz * 0.02, 1.0);
    vec2 a = clip.xy / max(clip.w, 1e-4);
    vec2 b = q.xy / max(q.w, 1e-4);
    vDir = normalize((b - a) + 1e-5);
    float diamPx = clamp(aP.w * uCamPx.w / max(clip.w, 1e-4) * 1.7, 1.6, 18.0);
    clip.xy += corner * (diamPx / max(uRes.xy, vec2(1.0))) * clip.w;
    gl_Position = clip;
    vD = length(aP.xyz - uCamPx.xyz);
    vLocal = corner;
    vec3 dropTint = mix(vec3(0.05, 0.52, 1.0), uGlow.rgb, 0.35);
    vC = vec4(dropTint * aQ.w * 1.25 * uRes.z, aQ.w);
}
