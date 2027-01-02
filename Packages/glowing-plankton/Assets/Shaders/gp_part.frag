#version 450
// Adapted from Aureliengmz/Glowing-plankton, MIT, Copyright (c) 2027 Lumaris. See ../../Licenses/LICENSE.txt.
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 o;

#include "gp_common.glsl"

layout(set = 0, binding = 0) uniform sampler2D uSrc;
layout(set = 0, binding = 1) uniform sampler2D uVel;
layout(set = 0, binding = 2) uniform sampler2D uPlk;
layout(set = 0, binding = 3, std140) uniform PartUBO {
    vec4 uParams; // x = uDt, y = uT, z = uSeed, w = 0
};

void main() {
    float uDt = uParams.x;
    float uSeed = uParams.z;
    ivec2 id = ivec2(gl_FragCoord.xy);
    vec4 s = texelFetch(uSrc, id, 0);
    vec3 h = hash32(vec2(id) + 0.5);
    if (s.w <= 0.0) {
        s = vec4(0.0);
        for (int k = 0; k < 5; k++) {
            vec3 r = hash32(vec2(id) * 1.37 + uSeed * vec2(91.7, 57.3) + float(k) * vec2(13.1, 7.7));
            vec4 f = textureLod(uPlk, r.xy, 0.0);
            if (r.z < f.a * uDt * 16.0) {
                vec3 r2 = hash32(r.xy * 4096.0 + float(k));
                s = vec4((r.xy - 0.5) * DOM, 0.015 + 0.38 * r2.x * r2.x, 1.0);
                break;
            }
        }
    } else {
        vec2 v = texture(uVel, s.xy / DOM + 0.5).xy;
        s.xy += v * uDt * (1.0 - s.z * 0.9);
        s.w -= uDt / (0.32 + 1.3 * h.x * h.x * h.x * h.x + 0.18 * h.y);
    }
    o = s;
}
