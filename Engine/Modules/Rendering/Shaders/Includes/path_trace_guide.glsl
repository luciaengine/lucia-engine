#ifndef GE_PATH_TRACE_GUIDE_GLSL
#define GE_PATH_TRACE_GUIDE_GLSL

// Only bounded reflectances use RGB10. History validation and glass receiver
// markers require the original precision of the surface and hit metadata.
struct GE_PTMaterialGuide
{
    uvec2 Albedo;
    vec2 HitAndRoughness;
};

struct GE_PTGuide
{
    vec4 Surface; // world normal, camera distance (nonpositive for sky)
    GE_PTMaterialGuide Material;
};

uint PtPackAlbedo(vec3 color)
{
    uvec3 rgb = uvec3(round(clamp(color, 0.0, 1.0) * 1023.0));
    return rgb.x | (rgb.y << 10u) | (rgb.z << 20u);
}

GE_PTMaterialGuide PtPackMaterial(vec3 diffuse, vec3 specular, float hit, float roughness)
{
    return GE_PTMaterialGuide(uvec2(PtPackAlbedo(diffuse), PtPackAlbedo(specular)), vec2(hit, roughness));
}

vec4 PtMaterialLobe(GE_PTMaterialGuide material, uint lobe)
{
    uint color = material.Albedo[lobe];
    uvec3 rgb = uvec3(color, color >> 10u, color >> 20u) & 1023u;
    return vec4(vec3(rgb) / 1023.0, material.HitAndRoughness[lobe]);
}

// Moving radiance is nonnegative. Preserve all eight exponent bits and
// round to thirteen fraction bits. Blue spans the two remaining fields.
// Clamp before shifting so the largest finite value stays finite.
uvec2 PtPackMotionRgb(vec3 color)
{
    uvec3 positive = uvec3(max(floatBitsToInt(color), ivec3(0)));
    uvec3 bits = min(positive + 512u, uvec3(0x7f7fffffu)) >> 10u;
    return bits.xy | (uvec2(bits.z, bits.z >> 11u) << 21u);
}

vec3 PtMotionRgb(uvec4 record, uint lobe)
{
    uvec2 bits = lobe == 0u ? record.xy : record.zw;
    uint blue = (bits.x >> 21u) | ((bits.y >> 21u) << 11u);
    return uintBitsToFloat(uvec3(bits & 0x1fffffu, blue) << 10u);
}

// Keep the full exponent for both nonnegative quantities. Store variance
// directly so rounding the mean cannot turn a constant signal into noise.
uint PtPackStatistics(vec2 moments)
{
    float variance = max(0.0, moments.y - moments.x * moments.x);
    uint mean = min(floatBitsToUint(max(0.0, moments.x)) + 4096u, 0x7f7fffffu);
    uint spread = min(floatBitsToUint(variance) + 65536u, 0x7f7fffffu);
    return (mean >> 13u) | ((spread >> 17u) << 18u);
}

float PtMotionVariance(uint packedStats)
{
    return uintBitsToFloat((packedStats >> 18u) << 17u);
}

vec2 PtMotionMoments(uint packedStats)
{
    float mean = uintBitsToFloat((packedStats & 0x3ffffu) << 13u);
    return vec2(mean, mean * mean + PtMotionVariance(packedStats));
}

#endif
