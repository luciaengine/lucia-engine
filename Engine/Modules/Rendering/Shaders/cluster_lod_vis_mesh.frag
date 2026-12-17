#version 460
#extension GL_EXT_mesh_shader : require

layout(location = 0) perprimitiveEXT flat in uint pVisId;
layout(location = 0) out uvec2 oVisSample;

void main()
{
    oVisSample = uvec2(floatBitsToUint(clamp(gl_FragCoord.z, 0.0, 1.0)), pVisId);
}
