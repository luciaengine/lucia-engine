// Adapted from Aureliengmz/Glowing-plankton, MIT, Copyright (c) 2027 Lumaris. See ../../Licenses/LICENSE.txt.
// hash12 and hash32: Hash without Sine, Copyright (c) 2014 David Hoskins, MIT License.

const float PI = 3.14159265359;
const float DOM = 12.0;
const vec2 DOMC = vec2(0.0, -5.2);
const float RDOM = 7.2;
const vec2 RDC = vec2(0.0, -4.6);
const int NSEG = 10;

vec2 simUV(vec2 xz) {
    return (xz - DOMC) / DOM + 0.5;
}

vec2 ripUV(vec2 xz) {
    return (xz - RDC) / RDOM + 0.5;
}

bool inUV(vec2 u) {
    return u.x > 0.0 && u.x < 1.0 && u.y > 0.0 && u.y < 1.0;
}

float hash12(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

vec3 hash32(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * vec3(0.1031, 0.1030, 0.0973));
    p3 += dot(p3, p3.yxz + 33.33);
    return fract((p3.xxy + p3.yzz) * p3.zyx);
}

float vnoise(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    vec2 u = f * f * (3.0 - 2.0 * f);
    return mix(
        mix(hash12(i), hash12(i + vec2(1.0, 0.0)), u.x),
        mix(hash12(i + vec2(0.0, 1.0)), hash12(i + vec2(1.0, 1.0)), u.x),
        u.y);
}

float fbm(vec2 p) {
    float v = 0.0;
    float a = 0.5;
    mat2 rot = mat2(0.8, -0.6, 0.6, 0.8);
    for (int i = 0; i < 4; i++) {
        v += a * vnoise(p);
        p = rot * p * 2.03 + 17.1;
        a *= 0.5;
    }
    return v;
}

float segD(vec2 p, vec4 s) {
    vec2 a = p - s.xy;
    vec2 b = s.zw - s.xy;
    float h = clamp(dot(a, b) / max(dot(b, b), 1e-6), 0.0, 1.0);
    return length(a - b * h);
}
