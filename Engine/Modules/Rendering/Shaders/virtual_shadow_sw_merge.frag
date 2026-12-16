#version 450

// Composites a compute-rasterized VSM scratch depth buffer into a hardware D32_SFLOAT
// physical atlas layer using Reverse-Z depth testing (GreaterOrEqual), preserving hardware
// depth written by large/alpha-tested/deformed shadow casters.

layout(set = 0, binding = 0, std430) readonly buffer DepthScratchBlock
{
    uint depthBits[];
};

layout(push_constant) uniform VsmSwMergePC
{
    uint pageSlot;
    uint pageTexels;
    uint pad0;
    uint pad1;
} pc;

void main()
{
    ivec2 coord = ivec2(gl_FragCoord.xy);
    uint pageTexels = max(pc.pageTexels, 1u);
    if (coord.x < 0 || coord.y < 0 || coord.x >= int(pageTexels) || coord.y >= int(pageTexels))
        discard;

    uint px = pc.pageSlot * (pageTexels * pageTexels) + uint(coord.y) * pageTexels + uint(coord.x);
    uint bits = depthBits[px];
    if (bits == 0u)
        discard;

    gl_FragDepth = uintBitsToFloat(bits);
}
