#ifndef GE_SURFACE_BLEND_COMMON_GLSL
#define GE_SURFACE_BLEND_COMMON_GLSL

// Shared bit-packing contract for View.SurfaceBlendId (R32_UINT).
// Mirrors Engine/Include/Engine/Rendering/SurfaceBlend.h:
//   bits [0..15]  : 16-bit non-zero SurfaceId (0 = background / no surface)
//   bits [16..18] : 3-bit SurfaceBlendPreset (0=None, 1=Small, 2=Medium, 3=Large, 4=ExtraLarge)
//   bits [19..26] : 8-bit effective BlendGroupMask
//   bits [27..31] : 5-bit quantized custom radius override (0 = use preset radius, 1..31 = [0.02..4.0] m)

const uint kGE_SurfaceBlendIdMask = 0xFFFFu;
const uint kGE_SurfaceBlendPresetShift = 16u;
const uint kGE_SurfaceBlendPresetMask = 0x7u;
const uint kGE_SurfaceBlendGroupShift = 19u;
const uint kGE_SurfaceBlendGroupMask = 0xFFu;
const uint kGE_SurfaceBlendCustomRadiusShift = 27u;
const uint kGE_SurfaceBlendCustomRadiusMask = 0x1Fu;

const float kGE_SurfaceBlendCustomRadiusMinMeters = 0.02;
const float kGE_SurfaceBlendCustomRadiusMaxMeters = 4.0;

uint GE_SurfaceBlendUnpackId(uint packed)
{
    return packed & kGE_SurfaceBlendIdMask;
}

uint GE_SurfaceBlendUnpackPreset(uint packed)
{
    return min((packed >> kGE_SurfaceBlendPresetShift) & kGE_SurfaceBlendPresetMask, 4u);
}

uint GE_SurfaceBlendUnpackGroupMask(uint packed)
{
    return (packed >> kGE_SurfaceBlendGroupShift) & kGE_SurfaceBlendGroupMask;
}

float GE_SurfaceBlendUnpackCustomRadius(uint packed)
{
    uint q = (packed >> kGE_SurfaceBlendCustomRadiusShift) & kGE_SurfaceBlendCustomRadiusMask;
    if (q == 0u)
        return 0.0;
    float t = float(q - 1u) / 30.0;
    float ratio = kGE_SurfaceBlendCustomRadiusMaxMeters / kGE_SurfaceBlendCustomRadiusMinMeters;
    return kGE_SurfaceBlendCustomRadiusMinMeters * pow(ratio, t);
}

bool GE_SurfaceBlendCanInteract(uint packedA, uint packedB)
{
    uint idA = GE_SurfaceBlendUnpackId(packedA);
    uint idB = GE_SurfaceBlendUnpackId(packedB);
    if (idA == 0u || idB == 0u || idA == idB)
        return false;
    if (GE_SurfaceBlendUnpackPreset(packedA) == 0u || GE_SurfaceBlendUnpackPreset(packedB) == 0u)
        return false;
    return (GE_SurfaceBlendUnpackGroupMask(packedA) & GE_SurfaceBlendUnpackGroupMask(packedB)) != 0u;
}

// presetRadii = vec4(Small, Medium, Large, ExtraLarge) in meters.
float GE_SurfaceBlendResolveRadius(uint packed, vec4 presetRadii)
{
    uint preset = GE_SurfaceBlendUnpackPreset(packed);
    if (preset == 0u)
        return 0.0;
    float customRadius = GE_SurfaceBlendUnpackCustomRadius(packed);
    if (customRadius > 0.0)
        return customRadius;
    if (preset == 1u)
        return presetRadii.x;
    if (preset == 2u)
        return presetRadii.y;
    if (preset == 3u)
        return presetRadii.z;
    return presetRadii.w;
}

// presetSoftness = vec4(Small, Medium, Large, ExtraLarge) in [0, 1].
float GE_SurfaceBlendResolveSoftness(uint packed, vec4 presetSoftness)
{
    uint preset = GE_SurfaceBlendUnpackPreset(packed);
    if (preset == 0u)
        return 0.0;
    if (preset == 1u)
        return presetSoftness.x;
    if (preset == 2u)
        return presetSoftness.y;
    if (preset == 3u)
        return presetSoftness.z;
    return presetSoftness.w;
}

// Symmetric smaller-preset overlap precedence: min(radiusA, radiusB) on both sides of the seam.
float GE_SurfaceBlendPairRadius(uint packedA, uint packedB, vec4 presetRadii)
{
    if (!GE_SurfaceBlendCanInteract(packedA, packedB))
        return 0.0;
    return min(GE_SurfaceBlendResolveRadius(packedA, presetRadii),
               GE_SurfaceBlendResolveRadius(packedB, presetRadii));
}

// Debug preset palette: None=black, Small=green, Medium=cyan, Large=blue, ExtraLarge=red.
vec3 GE_SurfaceBlendPresetDebugColor(uint preset)
{
    if (preset == 1u)
        return vec3(0.10, 0.85, 0.25);
    if (preset == 2u)
        return vec3(0.08, 0.82, 0.90);
    if (preset == 3u)
        return vec3(0.15, 0.35, 0.95);
    if (preset == 4u)
        return vec3(0.95, 0.16, 0.14);
    return vec3(0.0, 0.0, 0.0);
}

#endif // GE_SURFACE_BLEND_COMMON_GLSL
