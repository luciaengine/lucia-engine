#version 450
// Adapted from Aureliengmz/Glowing-plankton, MIT, Copyright (c) 2027 Lumaris. See ../../Licenses/LICENSE.txt.
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 o;

layout(set = 0, binding = 0) uniform sampler2D uSrc;
layout(set = 0, binding = 1, std140) uniform UpUBO {
    vec4 uParams; // x = uK, yzw = 0
};

void main() {
    vec2 p = 1.0 / vec2(textureSize(uSrc, 0));
    vec3 c = texture(uSrc, vUv).rgb * 4.0;
    c += (texture(uSrc, vUv + vec2(p.x, 0.0)).rgb +
          texture(uSrc, vUv - vec2(p.x, 0.0)).rgb +
          texture(uSrc, vUv + vec2(0.0, p.y)).rgb +
          texture(uSrc, vUv - vec2(0.0, p.y)).rgb) * 2.0;
    c += texture(uSrc, vUv + p).rgb +
         texture(uSrc, vUv - p).rgb +
         texture(uSrc, vUv + vec2(p.x, -p.y)).rgb +
         texture(uSrc, vUv + vec2(-p.x, p.y)).rgb;
    o = vec4(c / 16.0 * uParams.x, 1.0);
}
