// @category Sampling
// @version 1

bool GE_MeshFieldContains(vec3 p)
{
    return all(greaterThanEqual(p, vec3(0))) && all(lessThanEqual(p, vec3(1)));
}

#define GE_FIELD_TEXTURE sampler2D
#include "MeshDistanceFieldQuery.glsl"
#undef GE_FIELD_TEXTURE
#ifdef GE_MATERIAL_TEXTURE_DEFINED
#define GE_FIELD_TEXTURE GE_MaterialTexture
#include "MeshDistanceFieldQuery.glsl"
#undef GE_FIELD_TEXTURE
#endif

// @sgnode MeshDistanceField
// @display "Mesh Distance Field"
// @param field "Mesh Field" hint=texture2d default=metallicRoughnessMap
// @param coordinate "Field Coordinates" default=vec3(-1.0)
// @param extent "Field Width (m)" default=1
// @out distanceValue Distance
// @out gradient Gradient
// @out valid Valid
// @stage fragment
void SG_MeshDistanceField(sampler2D field, vec3 coordinate, float extent,
    out float distanceValue, out vec3 gradient, out float valid)
{
    GE_ReadMeshField(field, coordinate, extent, distanceValue, gradient, valid);
}

#ifdef GE_MATERIAL_TEXTURE_DEFINED
void SG_MeshDistanceField(GE_MaterialTexture field, vec3 coordinate, float extent,
    out float distanceValue, out vec3 gradient, out float valid)
{
    GE_ReadMeshField(field, coordinate, extent, distanceValue, gradient, valid);
}
#endif

// @sgnode MeshDistanceFieldOcclusion
// @display "Mesh Distance Field Occlusion"
// @param field "Mesh Field" hint=texture2d default=metallicRoughnessMap
// @param coordinate "Field Coordinates" default=vec3(-1.0)
// @param extent "Field Width (m)" default=1
// @param normal "Field Normal" hint=normal
// @param radius "Trace Distance (m)" default=0.25
// @out visibility Visibility
// @stage fragment
void SG_MeshDistanceFieldOcclusion(sampler2D field, vec3 coordinate, float extent,
    vec3 normal, float radius, out float visibility)
{
    visibility = GE_MeshFieldTrace(field, coordinate, normal, extent, radius, false);
}

#ifdef GE_MATERIAL_TEXTURE_DEFINED
void SG_MeshDistanceFieldOcclusion(GE_MaterialTexture field, vec3 coordinate, float extent,
    vec3 normal, float radius, out float visibility)
{
    visibility = GE_MeshFieldTrace(field, coordinate, normal, extent, radius, false);
}
#endif

// @sgnode MeshDistanceFieldThickness
// @display "Mesh Distance Field Thickness"
// @param field "Mesh Field" hint=texture2d default=metallicRoughnessMap
// @param coordinate "Field Coordinates" default=vec3(-1.0)
// @param extent "Field Width (m)" default=1
// @param normal "Field Normal" hint=normal
// @param radius "Trace Distance (m)" default=0.25
// @out thickness Thickness
// @stage fragment
void SG_MeshDistanceFieldThickness(sampler2D field, vec3 coordinate, float extent,
    vec3 normal, float radius, out float thickness)
{
    thickness = GE_MeshFieldTrace(field, coordinate, normal, extent, radius, true);
}

#ifdef GE_MATERIAL_TEXTURE_DEFINED
void SG_MeshDistanceFieldThickness(GE_MaterialTexture field, vec3 coordinate, float extent,
    vec3 normal, float radius, out float thickness)
{
    thickness = GE_MeshFieldTrace(field, coordinate, normal, extent, radius, true);
}
#endif


// @sgnode MeshFieldCoordinates
// @display "Mesh Field Coordinates"
// @param meshPosition "Mesh Position" default=sIn.meshFieldPosition
// @param meshNormal "Mesh Normal" default=sIn.meshFieldNormal
// @param origin "Field Origin" default=vec3(0)
// @param extent "Field Width (m)" default=1
// @out coordinate Coordinates
// @out fieldNormal Normal
// @stage fragment
void SG_MeshFieldCoordinates(vec3 meshPosition, vec3 meshNormal, vec3 origin, float extent,
                             out vec3 coordinate, out vec3 fieldNormal)
{
    coordinate = extent > 0.0 ? (meshPosition - origin) / extent : vec3(-1);
    fieldNormal = meshNormal;
}
