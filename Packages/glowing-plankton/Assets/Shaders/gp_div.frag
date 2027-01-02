#version 450
// Adapted from Aureliengmz/Glowing-plankton, MIT, Copyright (c) 2027 Lumaris. See ../../Licenses/LICENSE.txt.
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 o;

layout(set = 0, binding = 0) uniform sampler2D uVel;

void main() {
    vec2 px = 1.0 / vec2(textureSize(uVel, 0));
    float d = 0.5 * (
        texture(uVel, vUv + vec2(px.x, 0.0)).x -
        texture(uVel, vUv - vec2(px.x, 0.0)).x +
        texture(uVel, vUv + vec2(0.0, px.y)).y -
        texture(uVel, vUv - vec2(0.0, px.y)).y);
    o = vec4(d, 0.0, 0.0, 1.0);
}
