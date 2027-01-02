#version 450
// Adapted from Aureliengmz/Glowing-plankton, MIT, Copyright (c) 2027 Lumaris. See ../../Licenses/LICENSE.txt.
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 o;

layout(set = 0, binding = 0) uniform sampler2D uSrc;
layout(set = 0, binding = 1, std140) uniform FftUBO {
    ivec4 uParams; // x = uP, y = uHoriz, z = halfN (128), w = 0
};

vec2 cmul(vec2 a, vec2 b) {
    return vec2(a.x * b.x - a.y * b.y, a.x * b.y + a.y * b.x);
}

void main() {
    ivec2 id = ivec2(gl_FragCoord.xy);
    int uP = uParams.x;
    int uHoriz = uParams.y;
    int halfN = uParams.z;
    int j = (uHoriz == 1) ? id.x : id.y;
    int k = j & (uP - 1);
    int i = ((j - (j & (2 * uP - 1))) >> 1) + k;
    bool y1 = (j & uP) != 0;
    ivec2 a = (uHoriz == 1) ? ivec2(i, id.y) : ivec2(id.x, i);
    ivec2 b = (uHoriz == 1) ? ivec2(i + halfN, id.y) : ivec2(id.x, i + halfN);
    vec4 x0 = texelFetch(uSrc, a, 0);
    vec4 x1 = texelFetch(uSrc, b, 0);
    float ang = 3.14159265359 * float(k) / float(uP);
    vec2 w = vec2(cos(ang), sin(ang));
    vec4 wx = vec4(cmul(w, x1.xy), cmul(w, x1.zw));
    o = y1 ? (x0 - wx) : (x0 + wx);
}
