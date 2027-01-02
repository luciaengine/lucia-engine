#version 450
// Adapted from Aureliengmz/Glowing-plankton, MIT, Copyright (c) 2027 Lumaris. See ../../Licenses/LICENSE.txt.
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 o;

layout(set = 0, binding = 0) uniform sampler2D uSrc;

void main() {
    vec4 s = texelFetch(uSrc, ivec2(gl_FragCoord.xy), 0);
    o = vec4(s.xyz, dot(s.yz, s.yz));
}
