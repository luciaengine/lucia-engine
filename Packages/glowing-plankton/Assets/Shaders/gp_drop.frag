#version 450
// Adapted from Aureliengmz/Glowing-plankton, MIT, Copyright (c) 2027 Lumaris. See ../../Licenses/LICENSE.txt.
layout(location = 0) in vec4 vC;
layout(location = 1) in float vD;
layout(location = 2) in vec2 vDir;
layout(location = 3) in vec2 vLocal;
layout(location = 0) out vec4 o;

layout(set = 0, binding = 0) uniform sampler2D uRock;
layout(set = 0, binding = 1, std140) uniform DropUBO {
    mat4 uVP;
    vec4 uCamPx;
    vec4 uRes;   // xy = uRes
    vec4 uGlow;
};

void main() {
    float al = dot(vLocal, vDir);
    float pe = dot(vLocal, vec2(-vDir.y, vDir.x));
    float d2 = al * al + pe * pe * 11.0;
    if (d2 > 1.0) discard;
    ivec2 rp = clamp(ivec2(gl_FragCoord.xy / max(uRes.xy, vec2(1.0)) * vec2(textureSize(uRock, 0))),
                     ivec2(0), textureSize(uRock, 0) - 1);
    float d = texelFetch(uRock, rp, 0).a;
    if (d > 0.0 && d < vD) discard;
    o = vec4(vC.rgb * exp(-d2 * 3.0) + vec3(0.16, 0.20, 0.26) * smoothstep(0.45, 0.0, length(vLocal - vec2(-0.1, -0.3))), 0.0);
}
