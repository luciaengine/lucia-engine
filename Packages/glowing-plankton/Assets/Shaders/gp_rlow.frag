#version 450
// Adapted from Aureliengmz/Glowing-plankton, MIT, Copyright (c) 2027 Lumaris. See ../../Licenses/LICENSE.txt.
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 o;

layout(set = 0, binding = 0) uniform sampler2D uSrc;
layout(set = 0, binding = 1, std140) uniform RlowUBO {
    vec4 uW03; // W[0], W[1], W[2], W[3]
    vec4 uW46; // W[4], W[5], W[6], 0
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

void main() {
    float sum =
        (uW03.z - uW03.y) * band(2) +
        (uW03.w - uW03.z) * band(3) +
        (uW46.x - uW03.w) * band(4) +
        (uW46.y - uW46.x) * band(5) +
        (uW46.z - uW46.y) * band(6);
    o = vec4(sum, 0.0, 0.0, 1.0);
}
