#extension GL_EXT_mesh_shader : require
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_shader_explicit_arithmetic_types_int64 : require
#extension GL_GOOGLE_include_directive : require
#define GE_INSTANCED
#define GE_STATIC_MESHLET_FORWARD
#include "Includes/instance_io.glsl"

layout(buffer_reference, std430, buffer_reference_align=4) readonly buffer Words { uint words[]; };
layout(buffer_reference, std430, buffer_reference_align=4) readonly buffer Scalars { float values[]; };
struct MeshletDraw
{
    uint header;
    uint vertexOffset;
    uint firstInstance;
};
taskPayloadSharedEXT MeshletDraw draw;
