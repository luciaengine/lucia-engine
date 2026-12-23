// @property vec2 foliageWindHeight "Foliage Base and Height" default=0,1 group=Wind
// @property vec2 foliageWindMotion "Foliage Sway and Leaf Flutter (m)" default=0,0 group=Wind
// @property float foliageLeafPivots "Use Authored Leaf Pivots" default=0 group=Wind
// @deformationEnvelope 1.414214 scaledBy=foliageWindMotion

#ifndef GE_IMPOSTOR_BAKE
#include "Includes/foliage_sway.glsl"
#include "Includes/foliage_rain_impact.glsl"
#include "Includes/vegetation_interaction.glsl"

#if defined(HAS_UV6) && defined(HAS_UV7) && !defined(SKINNED) && !defined(GE_USER_PARTICLE_BUFFER)
#define GE_VERTEX_MODIFIER_FRAME
#include "Includes/foliage_leaf_flutter.glsl"

vec3 ModifyVertexFrame(vec3 position, InstanceData inst, out mat3 rotation)
{
    rotation = mat3(1.0);
    if (GE_FoliageShadowIsStill(inst))
        return position;
    if (Props.foliageWindMotion.x <= 0.0 && Props.foliageWindMotion.y <= 0.0)
        return GE_ApplyVegetationPushFrame(position, inst, Props.foliageWindHeight, 0.95, rotation);

    // UV6 stores pivot XY. UV7 stores pivot Z and the farthest vertex's distance to it.
    if (Props.foliageLeafPivots <= 0.0 || aUV7.y <= 0.0)
    {
        vec3 swayed = GE_ApplyFoliageSway(position, inst, Props.foliageWindHeight, Props.foliageWindMotion.x);
        return GE_ApplyVegetationPushFrame(swayed, inst, Props.foliageWindHeight, 0.95, rotation);
    }

    GE_FoliageWind wind = GE_SampleFoliageWind(inst);
    vec3 pivot = vec3(aUV6, aUV7.x);
    float heightWeight = GE_FoliageWindHeight(pivot.y, Props.foliageWindHeight);
    if (heightWeight <= 0.0)
        return GE_ApplyVegetationPushFrame(position, inst, Props.foliageWindHeight, 0.95, rotation);
    float rain = clamp(Light.uClimate.x, 0.0, 1.0);
    if (wind.strength <= 0.0 && rain <= 0.001)
        return GE_ApplyVegetationPushFrame(position, inst, Props.foliageWindHeight, 0.95, rotation);

    float time = inst.deformationTimeSeconds;
    float windStrength = heightWeight * wind.strength;
    vec3 sway = GE_FoliageSway(wind, time, windStrength, Props.foliageWindMotion.x);
    if (Props.foliageWindMotion.y <= 0.0)
        return GE_ApplyVegetationPushFrame(position + sway, inst, Props.foliageWindHeight, 0.95, rotation);

    float localPhase = dot(pivot, vec3(0.73, 1.13, 0.91));
    float flutter = sin(6.2831853 * (time * (2.0 + wind.frequency) + localPhase + wind.phase));
    vec3 root = vec3(inst.sector) * GE_SECTOR_SIZE + inst.modelMatrix[3].xyz;
    float rainImpact = GE_FoliageRainImpact(root + pivot, localPhase, time, rain);
    float combinedFlutter = clamp(flutter * wind.strength + rainImpact * 0.75, -1.0, 1.0);

    vec3 pivotOffset = position - pivot;
    float radius = aUV7.y;
    float distanceSquared = dot(pivotOffset, pivotOffset);
    // A malformed radius must still keep the vertex within its culling envelope.
    if (distanceSquared > radius * radius)
        radius = sqrt(distanceSquared);
    float theta = GE_LeafFlutterAngle(combinedFlutter * Props.foliageWindMotion.y * heightWeight, radius);
    vec2 sinCos = vec2(sin(theta), cos(theta));
    vec2 hingeBase = wind.strength > 0.001
        ? wind.direction
        : normalize(vec2(sin(localPhase * 6.2831), cos(localPhase * 6.2831)) + vec2(0.001, 0.0));
    vec3 axis = vec3(-hingeBase.y, 0.0, hingeBase.x);
    float axisLength = length(axis);
    axis = axisLength > 0.0001 ? axis / axisLength : vec3(1.0, 0.0, 0.0);
    rotation = mat3(GE_RotateFoliageDirection(vec3(1.0, 0.0, 0.0), axis, sinCos),
                    GE_RotateFoliageDirection(vec3(0.0, 1.0, 0.0), axis, sinCos),
                    GE_RotateFoliageDirection(vec3(0.0, 0.0, 1.0), axis, sinCos));
    vec3 displaced = GE_FlutterLeafPosition(position, pivot, axis, sinCos, sway);
    return GE_ApplyVegetationPushFrame(displaced, inst, Props.foliageWindHeight, 0.95, rotation);
}
#endif
#endif

vec3 ModifyVertex(vec3 position, InstanceData inst)
{
#if defined(GE_IMPOSTOR_BAKE)
    return position;
#elif defined(GE_VERTEX_MODIFIER_FRAME)
    mat3 rotation;
    return ModifyVertexFrame(position, inst, rotation);
#else
    if (GE_FoliageShadowIsStill(inst))
        return position;
    vec3 swayed = GE_ApplyFoliageSway(position, inst, Props.foliageWindHeight, Props.foliageWindMotion.x);
    return GE_ApplyVegetationPush(swayed, inst, Props.foliageWindHeight, 0.95);
#endif
}
