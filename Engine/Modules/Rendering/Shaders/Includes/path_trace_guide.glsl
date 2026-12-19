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

#endif
