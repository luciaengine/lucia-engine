#ifndef GE_GLTF_PHYSICAL_MAP_SLOTS_GLSL
#define GE_GLTF_PHYSICAL_MAP_SLOTS_GLSL

// The two packed words of the imported surface's userVec0 parameter.
uint GE_GltfMapSlot(uint word, uint offset)
{
    return (word >> (offset * 4u)) & 15u;
}

#endif
