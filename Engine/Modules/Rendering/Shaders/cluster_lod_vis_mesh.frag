#version 460
#extension GL_EXT_mesh_shader : require
#extension GL_GOOGLE_include_directive : enable

#include "Includes/cluster_lod_vis_common.glsl"
#include "Includes/bindless_textures.glsl"

struct ClusterLODVisMaterialGPU
{
    vec4 baseColorAndAlpha;
    vec4 emissiveAndRoughness;
    vec4 metallicAoAndFlags;
    vec4 uvScaleOffset;
    vec4 coatAndTransmission;
    vec4 sheenColorAndRoughness;
    vec4 subsurfaceColorAndThickness;
    uvec4 textureIndices; // x = albedoTexIdx, y = normalTexIdx, z = metalRoughTexIdx, w = samplerIdx | (flags << 8)
};

layout(set = 0, binding = 10, std430) readonly buffer MaterialsBlock
{
    ClusterLODVisMaterialGPU materials[];
} uMaterials;

layout(push_constant) uniform MeshFragPC
{
    uint materialCount;
    uint useBindless;
    uint pad0;
    uint pad1;
} pc;

layout(location = 0) perprimitiveEXT flat in uint pVisId;
layout(location = 1) perprimitiveEXT flat in uint pMatIdx;
layout(location = 2) in vec2 vUv;
layout(location = 0) out uvec2 oVisSample;

void main()
{
    if (pc.materialCount > 0u)
    {
        const ClusterLODVisMaterialGPU mat = uMaterials.materials[min(pMatIdx, pc.materialCount - 1u)];
        const uint matFlags = mat.textureIndices.w >> 8u;
        if ((matFlags & GE_CLOD_MAT_FLAG_TRANSLUCENT) != 0u)
            discard;
        if ((matFlags & GE_CLOD_MAT_FLAG_ALPHA_MASK) != 0u)
        {
            float alpha = mat.baseColorAndAlpha.a;
            if (pc.useBindless != 0u && mat.textureIndices.x != 0xFFFFFFFFu)
            {
                const uint samplerIdx = mat.textureIndices.w & 0xFFu;
                const vec2 uv = vUv * mat.uvScaleOffset.xy + mat.uvScaleOffset.zw;
                alpha *= texture(GE_BTEX(mat.textureIndices.x, samplerIdx), uv).a;
            }
            if (alpha < mat.metallicAoAndFlags.z)
                discard;
        }
    }
    oVisSample = uvec2(floatBitsToUint(clamp(gl_FragCoord.z, 0.0, 1.0)), pVisId);
}
