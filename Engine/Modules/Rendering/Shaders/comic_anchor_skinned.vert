#version 450

// Depth-equal object-space anchor and render-layer-mask pass for ComicOutlineEffect (skinned meshes).
// Transforms clip position with the live bone palette while emitting rest-pose aPos as the anchor
// so hand-drawn hatching and grain move rigidly with animated limbs instead of sliding.

layout(location = 0) in vec3 aPos;
layout(location = 6) in uvec4 aJoints;
layout(location = 7) in vec4 aWeights;

layout(set = 0, binding = 12) readonly buffer BonePaletteAtlasSSBO
{
    vec4 rows[];
} BonePaletteAtlas;

#define GE_BONE_PALETTE_READABLE
#include "Includes/bone_palette.glsl"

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
    vec3 skinnedPos = ge_ApplyBonePalettePosition(aPos, aJoints, aWeights, pc.uMeta.y);
    vObjectPos = aPos;
    vLayerMask = pc.uMeta.x;
    vObjectId = pc.uMeta.z;
    gl_Position = pc.uVPM * vec4(skinnedPos, 1.0);
}
