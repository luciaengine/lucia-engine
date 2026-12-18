#version 450

layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec2 aDecalUV;
layout(location = 6) in uvec4 aJoints;
layout(location = 7) in vec4 aWeights;
layout(location = 8) in uvec4 aJoints1;
layout(location = 9) in vec4 aWeights1;

layout(std140, set = 0, binding = 1) uniform MeshDecalProjection
{
    mat4 viewProjection;
    mat4 model;
    vec4 tint;
    vec4 uvTransform;
    vec4 edgeFeatherAngle;
    vec4 maskOptions;
    uvec4 palette;
    vec4 decalAxis;
} projector;

layout(set = 0, binding = 3) readonly buffer BonePaletteAtlasSSBO
{
    vec4 rows[];
} BonePaletteAtlas;

#define GE_BONE_PALETTE_READABLE
#include "Includes/bone_palette.glsl"

layout(location = 0) out vec3 vWorldNormal;
layout(location = 1) out vec2 vDecalUV;

void main()
{
    uint paletteOffset = projector.palette.x;
    vec3 skinnedPosition = ge_ApplyBonePalettePosition8(
        aPosition, aJoints, aWeights, aJoints1, aWeights1, paletteOffset);

    vec4 row0, row1, row2;
    ge_BlendBonePaletteRows8(paletteOffset, aJoints, aWeights, aJoints1, aWeights1, row0, row1, row2);
    vec3 skinnedNormal = vec3(
        dot(row0.xyz, aNormal),
        dot(row1.xyz, aNormal),
        dot(row2.xyz, aNormal));

    vec4 worldPosition = projector.model * vec4(skinnedPosition, 1.0);
    gl_Position = projector.viewProjection * worldPosition;
    vWorldNormal = mat3(projector.model) * skinnedNormal;
    vDecalUV = aDecalUV;
}
