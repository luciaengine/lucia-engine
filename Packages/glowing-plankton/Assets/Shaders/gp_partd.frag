#version 450
// Adapted from Aureliengmz/Glowing-plankton, MIT, Copyright (c) 2027 Lumaris. See ../../Licenses/LICENSE.txt.
layout(location = 0) in vec4 vC;
layout(location = 1) in float vD;
layout(location = 2) in vec2 vLocal;
layout(location = 0) out vec4 o;

layout(set = 0, binding = 3) uniform sampler2D uRock;
layout(set = 0, binding = 4, std140) uniform PartDrawUBO {
    mat4 uVP;
    vec4 uCamPx;
    vec4 uLTW;   // w = uGain
    vec4 uRes;   // xy = uRes
    vec4 uGlow;
};

void main() {
    float r = length(vLocal);
    if (r > 1.0) discard;
    ivec2 rp = clamp(ivec2(gl_FragCoord.xy / max(uRes.xy, vec2(1.0)) * vec2(textureSize(uRock, 0))),
                     ivec2(0), textureSize(uRock, 0) - 1);
    float d = texelFetch(uRock, rp, 0).a;
    if (d > 0.0 && d < vD - 0.04) discard;
    float g = exp(-r * r * 7.0) + 0.10 * (1.0 - r) * (1.0 - r);
    o = vec4(vC.rgb * g * uLTW.w, 0.0);
}
