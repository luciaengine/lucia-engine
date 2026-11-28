#version 450

layout(set = 0, binding = 0) uniform sampler2D uCoverage;
layout(push_constant) uniform SilhouetteBake
{
    uint framesPerSide;
    uint packedPole;
} bake;
layout(location = 0) out vec4 oBounds;

#include "Includes/impostor_frame.glsl"

void main()
{
    const int view = int(gl_FragCoord.y);
    const int grid = int(bake.framesPerSide);
    const int firstStrip = 4 * int(gl_FragCoord.x);
    const vec2 frame = view == grid * grid ? kGE_ImpostorPoleFrame : vec2(view % grid, view / grid);
    const vec4 atlas = vec4(float(grid), bake.packedPole != 0u ? -1.0 : 0.0, 0.0, 0.0);
    const vec4 rect = GE_ImpostorFrameRect(frame, atlas);
    const ivec2 tileSize = textureSize(uCoverage, 0) / grid;
    const ivec2 origin = ivec2(rect.xy * vec2(tileSize));
    const ivec2 size = ivec2(rect.zw * vec2(tileSize));

    for (int lane = 0; lane < 4; ++lane)
    {
        const int strip = firstStrip + lane;
        int left = size.x;
        int right = 0;
        const int firstRow = strip * size.y / 8;
        const int lastRow = ((strip + 1) * size.y + 7) / 8;
        for (int y = firstRow; y < lastRow; ++y)
        {
            for (int x = 0; x < size.x; ++x)
            {
                if (texelFetch(uCoverage, origin + ivec2(x, y), 0).a > 0.0)
                {
                    left = min(left, x);
                    right = max(right, x + 1);
                }
            }
        }
        // Round both ends outward. An inverted range marks an empty strip.
        const int low = left * 15 / size.x;
        const int high = (right * 15 + size.x - 1) / size.x;
        oBounds[lane] = float(low | (high << 4)) / 255.0;
    }
}
