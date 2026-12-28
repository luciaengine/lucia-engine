#ifndef GE_OWEN_SOBOL_GLSL
#define GE_OWEN_SOBOL_GLSL

// Clean-room Owen-scrambled 2D Sobol sampler using the Laine-Karras hash
// permutation and dimension-1 Sobol direction recurrence (v_k = v_{k-1} ^ (v_{k-1} >> 1)).
uint GE_LaineKarrasPermutation(uint value, uint seed)
{
    value += seed;
    value ^= value * 0x6c50b47cu;
    value ^= value * 0xb82f1e52u;
    value ^= value * 0xc7afe638u;
    value ^= value * 0x8d22f6e6u;
    return value;
}

uint GE_NestedUniformScramble(uint value, uint seed)
{
    value = bitfieldReverse(value);
    value = GE_LaineKarrasPermutation(value, seed);
    return bitfieldReverse(value);
}

uint GE_SobolDimension1(uint index)
{
    uint result = 0u;
    uint direction = 0x80000000u;
    for (uint bits = index; bits != 0u; bits >>= 1u)
    {
        if ((bits & 1u) != 0u)
            result ^= direction;
        direction ^= direction >> 1u;
    }
    return result;
}

uint GE_OwenSobolSeed(uvec2 pixel, uint frameIndex, uint dimension)
{
    uint hash = (pixel.x * 0x27d4eb2du) ^ (pixel.y * 0x165667b1u);
    hash ^= frameIndex * 0x85ebca6bu;
    hash ^= dimension * 0x9e3779b9u;
    return GE_LaineKarrasPermutation(hash, 0x2c1b3c6du);
}

// Returns an Owen-scrambled 2D Sobol point in [0, 1)^2.
// Across any prefix of 2^m samples sharing a seed, the pair forms a (0, m, 2)-net.
vec2 GE_SampleOwenSobol2D(uint index, uint seed)
{
    uint dim0 = bitfieldReverse(index);
    uint dim1 = GE_SobolDimension1(index);
    uint x = GE_NestedUniformScramble(dim0, seed ^ 0x632be59bu);
    uint y = GE_NestedUniformScramble(dim1, seed ^ 0x85ebca6bu);
    return vec2(x >> 8u, y >> 8u) * (1.0 / 16777216.0);
}

#endif // GE_OWEN_SOBOL_GLSL
