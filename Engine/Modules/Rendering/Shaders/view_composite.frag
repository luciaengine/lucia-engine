#version 450

// One view's image into its rect of a destination (ViewCompositePass.h). The
// viewport is the rect, so vUV covers the rect: (0,0) at its first row.
#include "Includes/compat_profile.glsl"

layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 oColor;

layout(set = 0, binding = 0) uniform sampler2D uSource; // linear, clamp

layout(push_constant) uniform ViewCompositePC
{
    // The source coordinate is vUV * uvScale + uvBias: a row flip is scale -1, bias 1.
    vec2 uvScale;
    vec2 uvBias;
    // Written in place of the source when fill is not 0: the clear of a rect.
    vec4 fillColor;
    int fill;
    int pad0;
    int pad1;
    int pad2;
} pc;

void main()
{
    if (pc.fill != 0)
    {
        oColor = pc.fillColor;
        return;
    }
    oColor = textureLod(uSource, vUV * pc.uvScale + pc.uvBias, 0.0);
}
