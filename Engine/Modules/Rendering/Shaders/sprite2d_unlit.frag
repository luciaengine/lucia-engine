#version 450

layout(set = 0, binding = 1) uniform sampler2D uAtlas;

layout(location = 0) in vec2 vUV;
layout(location = 1) in vec4 vTint;
layout(location = 2) flat in vec4 vClampedBounds;

layout(location = 0) out vec4 outColor;

void main()
{
    const vec2 uv = clamp(vUV, vClampedBounds.xy, vClampedBounds.zw);
    outColor = texture(uAtlas, uv) * vTint;
}
