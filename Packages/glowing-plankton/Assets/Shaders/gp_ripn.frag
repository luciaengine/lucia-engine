#version 450
// Adapted from Aureliengmz/Glowing-plankton, MIT, Copyright (c) 2027 Lumaris. See ../../Licenses/LICENSE.txt.
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 o;

#include "gp_common.glsl"

layout(set = 0, binding = 0) uniform sampler2D uSrc;

void main() {
    vec2 px = 1.0 / vec2(textureSize(uSrc, 0));
    float tx = RDOM * px.x;
    vec4 c = textureLod(uSrc, vUv, 0.0);
    float a = textureLod(uSrc, vUv + vec2(px.x, 0.0), 0.0).r;
    float b = textureLod(uSrc, vUv - vec2(px.x, 0.0), 0.0).r;
    float u = textureLod(uSrc, vUv + vec2(0.0, px.y), 0.0).r;
    float d = textureLod(uSrc, vUv - vec2(0.0, px.y), 0.0).r;
    o = vec4(c.r, (a - b) / (2.0 * tx), (u - d) / (2.0 * tx), c.g);
}
