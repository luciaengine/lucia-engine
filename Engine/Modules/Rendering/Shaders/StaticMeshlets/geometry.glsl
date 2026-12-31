#extension GL_EXT_mesh_shader : require
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_shader_explicit_arithmetic_types_int64 : require
#extension GL_GOOGLE_include_directive : require
#define GE_INSTANCED
#define GE_STATIC_MESHLET_FORWARD
#include "Includes/instance_io.glsl"

layout(buffer_reference, std430, buffer_reference_align=4) readonly buffer Words { uint words[]; };
layout(buffer_reference, std430, buffer_reference_align=4) readonly buffer Scalars { float values[]; };
const uint GE_MESHLET_RANGE_WORDS = 12u;
const uint GE_MESHLET_TASK_PAYLOAD_CAPACITY = 256u;
struct MeshletDraw
{
    uint header;
    uint vertexOffset;
    uint firstInstance;
    uint mode; // 0 = direct grid (x=meshlet, y=instance), 1 = compacted pairs[]
    uint pairs[GE_MESHLET_TASK_PAYLOAD_CAPACITY];
};
taskPayloadSharedEXT MeshletDraw draw;
