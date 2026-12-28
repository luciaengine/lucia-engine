#ifndef GE_CLUSTER_LOD_MESHLET_DECODE_GLSL
#define GE_CLUSTER_LOD_MESHLET_DECODE_GLSL

#include "octahedral_normal.glsl"

// Bit-exact GLSL mirror of Engine/Include/Assets/ClusterLOD/MeshletCompression.h
// (CompressedMeshletDescriptor, 64 bytes per cluster).

struct GE_CompressedMeshletDescriptor
{
    vec4 minPosAndVertexWordOffset;      // xyz = MinPosition, w = uintBits(VertexWordOffset)
    vec4 posScaleAndTriangleWordOffset;  // xyz = PositionScale, w = uintBits(TriangleWordOffset)
    vec4 minUvAndScale;                  // xy = MinTexCoord, zw = TexCoordScale
    uvec4 countsAndWidths;               // x = VertexCount, y = TriangleCount, z = PackedBitWidths, w = VertexStrideBits
};

uint GE_MeshletMaxQuantized(uint bitWidth)
{
    return (bitWidth == 0u) ? 0u : ((1u << bitWidth) - 1u);
}

uint GE_MeshletReadBits(uint words_baseWord, uint bitOffset, uint bitWidth, uint w0, uint w1)
{
    uint shift = bitOffset & 31u;
    uint value = w0 >> shift;
    if (shift + bitWidth > 32u)
        value |= w1 << (32u - shift);
    return value & GE_MeshletMaxQuantized(bitWidth);
}

#define GE_CLOD_READ_BITS(wordBuf, baseWord, bitOffset, bitWidth, outVal) \
    { \
        if ((bitWidth) == 0u) { \
            (outVal) = 0u; \
        } else { \
            uint _wi = (baseWord) + ((bitOffset) >> 5u); \
            uint _sh = (bitOffset) & 31u; \
            uint _val = (wordBuf)[_wi] >> _sh; \
            if (_sh + (bitWidth) > 32u) \
                _val |= (wordBuf)[_wi + 1u] << (32u - _sh); \
            (outVal) = _val & GE_MeshletMaxQuantized(bitWidth); \
        } \
    }

#define GE_CLOD_READ_BYTE(wordBuf, baseWord, byteIndex, outVal) \
    { \
        uint _wi = (baseWord) + ((byteIndex) >> 2u); \
        uint _sh = ((byteIndex) & 3u) * 8u; \
        (outVal) = ((wordBuf)[_wi] >> _sh) & 0xFFu; \
    }

#define GE_CLOD_DECODE_TRIANGLE(wordBuf, desc, triIdx, outI0, outI1, outI2) \
    { \
        uint _triBaseWord = floatBitsToUint((desc).posScaleAndTriangleWordOffset.w); \
        uint _byteBase = (triIdx) * 3u; \
        uint _b0, _b1, _b2; \
        GE_CLOD_READ_BYTE(wordBuf, _triBaseWord, _byteBase + 0u, _b0); \
        GE_CLOD_READ_BYTE(wordBuf, _triBaseWord, _byteBase + 1u, _b1); \
        GE_CLOD_READ_BYTE(wordBuf, _triBaseWord, _byteBase + 2u, _b2); \
        (outI0) = _b0; \
        (outI1) = (_b0 + _b1) & 0xFFu; \
        (outI2) = (_b0 + _b2) & 0xFFu; \
    }

#define GE_CLOD_DECODE_VERTEX(wordBuf, desc, localVertexIndex, outPos, outNormal, outUv) \
    { \
        uint _packed = (desc).countsAndWidths.z; \
        uint _px = _packed & 0x1Fu; \
        uint _py = (_packed >> 5u) & 0x1Fu; \
        uint _pz = (_packed >> 10u) & 0x1Fu; \
        uint _nb = (_packed >> 15u) & 0x1Fu; \
        uint _uu = (_packed >> 20u) & 0x1Fu; \
        uint _uv = (_packed >> 25u) & 0x1Fu; \
        uint _vBaseWord = floatBitsToUint((desc).minPosAndVertexWordOffset.w); \
        uint _cursor = (localVertexIndex) * (desc).countsAndWidths.w; \
        uint _qx, _qy, _qz, _qnx, _qny, _qu, _qv; \
        GE_CLOD_READ_BITS(wordBuf, _vBaseWord, _cursor, _px, _qx); _cursor += _px; \
        GE_CLOD_READ_BITS(wordBuf, _vBaseWord, _cursor, _py, _qy); _cursor += _py; \
        GE_CLOD_READ_BITS(wordBuf, _vBaseWord, _cursor, _pz, _qz); _cursor += _pz; \
        GE_CLOD_READ_BITS(wordBuf, _vBaseWord, _cursor, _nb, _qnx); _cursor += _nb; \
        GE_CLOD_READ_BITS(wordBuf, _vBaseWord, _cursor, _nb, _qny); _cursor += _nb; \
        GE_CLOD_READ_BITS(wordBuf, _vBaseWord, _cursor, _uu, _qu); _cursor += _uu; \
        GE_CLOD_READ_BITS(wordBuf, _vBaseWord, _cursor, _uv, _qv); \
        (outPos) = (desc).minPosAndVertexWordOffset.xyz + \
                   vec3(float(_qx), float(_qy), float(_qz)) * (desc).posScaleAndTriangleWordOffset.xyz; \
        if (_nb > 0u) { \
            float _invMax = 1.0 / float(GE_MeshletMaxQuantized(_nb)); \
            (outNormal) = GE_OctDecode(vec2(float(_qnx) * _invMax, float(_qny) * _invMax)); \
        } else { \
            (outNormal) = vec3(0.0, 0.0, 1.0); \
        } \
        (outUv) = (desc).minUvAndScale.xy + vec2(float(_qu), float(_qv)) * (desc).minUvAndScale.zw; \
    }

#endif // GE_CLUSTER_LOD_MESHLET_DECODE_GLSL
