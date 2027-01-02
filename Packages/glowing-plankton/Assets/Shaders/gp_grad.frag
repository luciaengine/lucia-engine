#version 450
// Adapted from Aureliengmz/Glowing-plankton, MIT, Copyright (c) 2027 Lumaris. See ../../Licenses/LICENSE.txt.
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 o;

layout(set = 0, binding = 0) uniform sampler2D uPr;
layout(set = 0, binding = 1) uniform sampler2D uVel;

void main() {
    vec2 px = 1.0 / vec2(textureSize(uPr, 0));
    vec2 grad = 0.5 * vec2(
        texture(uPr, vUv + vec2(px.x, 0.0)).x - texture(uPr, vUv - vec2(px.x, 0.0)).x,
        texture(uPr, vUv + vec2(0.0, px.y)).x - texture(uPr, vUv - vec2(0.0, px.y)).x);
    o = vec4(texture(uVel, vUv).xy - grad, 0.0, 1.0);
}
