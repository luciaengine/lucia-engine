#version 450

// Keep the coverage average for the shoreline and use the same sample for depth on every backend.
// Reading the hardware depth resolve alongside both color resolves produced corrupt ink tiles.
layout(binding = 2, set = 0) uniform sampler2DMS paint;
layout(binding = 3, set = 0) uniform sampler2DMS info;
layout(binding = 4, set = 0) uniform sampler2DMS distanceTex;

layout(location = 0) out vec4 oPaint;
layout(location = 1) out vec4 oInfo;

void main()
{
    ivec2 at = ivec2(gl_FragCoord.xy);
    vec4 a = vec4(0), b = vec4(0);
    for (int i = 0; i < 4; ++i)
    {
        a += texelFetch(paint, at, i);
        b += texelFetch(info, at, i);
    }
    oPaint = a * 0.25;
    oInfo = b * 0.25;
    gl_FragDepth = texelFetch(distanceTex, at, 0).r;
}
