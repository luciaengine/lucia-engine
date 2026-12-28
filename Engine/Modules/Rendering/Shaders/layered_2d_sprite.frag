#version 450

layout(set = 0, binding = 2) uniform sampler2D uSpriteTex;

layout(location = 0) in vec2 vUv;
layout(location = 1) in vec4 vTint;

layout(location = 0) out vec4 oColor;

void main()
{
    oColor = vTint * texture(uSpriteTex, vUv);
}
