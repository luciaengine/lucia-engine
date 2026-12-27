#version 450

// Depth-equal object-space anchor and render-layer-mask pass for ComicOutlineEffect (static meshes).
// Outputs bind/local position so hatching and stroke variation stick rigidly to moving geometry,
// plus the entity's 32-bit RenderLayerMask for per-pixel outline and hatch layer filtering.

layout(location = 0) in vec3 aPos;

layout(push_constant) uniform ComicAnchorPC
{
    mat4 uVPM;
    uvec4 uMeta; // x = renderLayerMask, y = skinPaletteOffset, z = objectId, w = 0
} pc;

layout(location = 0) out vec3 vObjectPos;
layout(location = 1) flat out uint vLayerMask;
layout(location = 2) flat out uint vObjectId;

void main()
{
    vObjectPos = aPos;
    vLayerMask = pc.uMeta.x;
    vObjectId = pc.uMeta.z;
    gl_Position = pc.uVPM * vec4(aPos, 1.0);
}
