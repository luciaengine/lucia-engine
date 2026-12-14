#version 450

// Outline mask draw: one mesh of the outlined set.
//
// The pipeline's color write mask picks the channel: red is the coverage
// through every surface, green the coverage in front of the scene depth.
// OutlineRenderer's composite pass reads both.

layout(location = 0) out vec2 oMask;

void main()
{
    oMask = vec2(1.0);
}
