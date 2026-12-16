#ifndef GE_AVBOIT_COMMON_GLSL
#define GE_AVBOIT_COMMON_GLSL

const float kAvboitRadianceScale = 4096.0;
const float kAvboitTauScale = 65536.0;
const float kAvboitAlphaScale = 65536.0;

struct AvboitFragment
{
    uint pixelX;
    uint pixelY;
    float linearDepth;
    float alpha;
    float colorR;
    float colorG;
    float colorB;
    float pad0;
};

struct AvboitPixelBounds
{
    uint invMinDepthBits;
    uint maxDepthBits;
    uint fragmentCount;
    uint pad0;
};

struct AvboitVoxel
{
    uint premulR;
    uint premulG;
    uint premulB;
    uint opticalDepth;
    uint sumAlpha;
};

float GE_AvboitLinearizeReverseZ(float rawDepth, float nearP, float farP)
{
    if (rawDepth <= 1e-6)
        return 1e6;
    if (farP > nearP)
        return (nearP * farP) / max(nearP + rawDepth * (farP - nearP), 1e-6);
    return nearP / max(rawDepth, 1e-6);
}

uint GE_AvboitMapSlab(float z, float minZ, float maxZ, uint slabCount)
{
    if (slabCount <= 1u || (maxZ - minZ) <= 1e-5)
        return 0u;
    const float t = clamp((z - minZ) / (maxZ - minZ), 0.0, 1.0);
    return min(uint(floor(t * float(slabCount - 1u) + 0.5)), slabCount - 1u);
}

#endif // GE_AVBOIT_COMMON_GLSL
