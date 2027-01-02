#version 450
// Adapted from Aureliengmz/Glowing-plankton, MIT, Copyright (c) 2027 Lumaris. See ../../Licenses/LICENSE.txt.
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 o;

layout(set = 0, binding = 0) uniform sampler2D uSrc;
layout(set = 0, binding = 1, std140) uniform DownUBO {
    vec4 uParams; // x = uFirst, yzw = 0
};

void main() {
    vec2 p = 1.0 / vec2(textureSize(uSrc, 0));
    vec3 c = vec3(0.0);
    float w = 0.0;
    for (int j = 0; j < 2; j++) {
        for (int i = 0; i < 2; i++) {
            vec3 s = texture(uSrc, vUv + (vec2(i, j) * 2.0 - 1.0) * p).rgb;
            float k = (uParams.x > 0.5) ? (1.0 / (1.0 + max(s.r, max(s.g, s.b)) * 0.5)) : 1.0;
            c += s * k;
            w += k;
        }
    }
    o = vec4(min(c / max(w, 1e-4), vec3(40.0)), 1.0);
}
