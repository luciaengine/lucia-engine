#version 450
// Adapted from Aureliengmz/Glowing-plankton, MIT, Copyright (c) 2027 Lumaris. See ../../Licenses/LICENSE.txt.
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 o;

layout(set = 0, binding = 0) uniform sampler2D uH0;
layout(set = 0, binding = 1, std140) uniform SpecUBO {
    vec4 uParams; // x = uT, y = uL, z = N (256.0), w = swellScale
};

vec2 cmul(vec2 a, vec2 b) {
    return vec2(a.x * b.x - a.y * b.y, a.x * b.y + a.y * b.x);
}

void main() {
    ivec2 id = ivec2(gl_FragCoord.xy);
    vec4 s = texelFetch(uH0, id, 0);
    float N = uParams.z;
    vec2 n = vec2(id);
    n -= step(N * 0.5, n) * N;
    vec2 k = 6.28318530718 * n / uParams.y;
    float kl = length(k);
    float w = sqrt(9.81 * kl + 7.4e-5 * kl * kl * kl);
    float w0 = 6.28318530718 / 60.0;
    w = floor(w / w0) * w0;
    float c = cos(w * uParams.x);
    float sn = sin(w * uParams.x);
    vec2 H = (cmul(s.xy, vec2(c, sn)) + cmul(s.zw, vec2(c, -sn))) * uParams.w;
    o = vec4(H - k.x * H, vec2(-k.y * H.y, k.y * H.x));
}
