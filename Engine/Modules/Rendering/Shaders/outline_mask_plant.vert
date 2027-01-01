#version 450
#extension GL_GOOGLE_include_directive : require
invariant gl_Position;

layout(location = 0) in vec3 aPosition;
layout(location = 2) in vec2 aUV0;
layout(location = 4) in vec4 aColor;
layout(location = 5) in vec2 inUV1;
layout(location = 0) out vec2 vUV;
layout(location = 1) out float vSeed;

#define GE_VERTEX_DEFORMATION
#define HAS_COLOR
#define HAS_UV1
#include "Includes/vertex_light.glsl"
#include "Includes/instance_io.glsl"
#include "Includes/outline_plant_push.glsl"

struct PlantInstance
{
#include "Includes/gpu_instance_fields.glsl"
};
layout(std430, set = 0, binding = 1) readonly buffer Scene
{
    PlantInstance rows[];
};
struct PlantProperties
{
    vec4 windStrength;
    vec4 windParams;
    float useSceneWindVolumes;
    float allowRootPin;
    float plantMotion;
};
PlantProperties Props;
vec2 aUV1;
#include "Includes/plant_motion.glsl"

void main()
{
    Props = PlantProperties(pc.windStrength, pc.windParams, float(pc.flags & 1u),
                            float((pc.flags >> 1) & 1u), pc.motion);
    aUV1 = (pc.flags & 4u) != 0u ? inUV1 : vec2(0.0);
    InstanceData inst;
    inst.modelMatrix = rows[pc.instanceIndex].transform;
    inst.sector = ge_UnpackInstanceSector(rows[pc.instanceIndex].sectorPacked0, rows[pc.instanceIndex].sectorPacked1);
    ge_StampDeformationClock(inst);
    vec3 displaced = GE_ApplyPlantMotion(aPosition, inst);
    vec3 local = (inst.modelMatrix * vec4(displaced, 1.0)).xyz;
    gl_Position = pc.viewProjection * vec4(ge_SectorRelativePoint(local, inst.sector, pc.originSector), 1.0);
    vUV = aUV0;
    vSeed = (pc.flags & 4u) != 0u ? aUV1.y : 0.5;
}
