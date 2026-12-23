#version 450

layout(set = 0, binding = 1) uniform sampler2D uTexture;

layout(location = 0) in vec2 vUV;
layout(location = 1) in vec4 vColor;

layout(location = 0) out vec4 outColor;

void main()
{
    const vec4 tex = texture(uTexture, vUV);
    outColor = vec4(tex.rgb * vColor.rgb, tex.a * vColor.a);
}
