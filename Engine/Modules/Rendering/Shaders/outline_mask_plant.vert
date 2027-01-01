#version 450
#extension GL_GOOGLE_include_directive : require
invariant gl_Position;

layout(location = 0) in vec3 aPosition;
layout(location = 2) in vec2 aUV0;
layout(location = 4) in vec4 aColor;
layout(location = 5) in vec2 inUV1;
layout(location = 0) out vec2 vUV;
layout(location = 1) out float vSeed;

layout(location = 2) flat out uint vFade;
layout(location = 3) flat out vec2 vCode;
layout(std430, set = 0, binding = 2) readonly buffer Levels { uint levels[]; };
layout(std430, set = 0, binding = 3) readonly buffer Owners { uint owners[]; };
layout(set = 0, binding = 4) uniform sampler2D uStripTable;

#define GE_OUTLINE_CARD
#define GE_LOD_FADE_PACKING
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

#include "Includes/impostor_silhouette.glsl"
#include "Includes/impostor_pose.glsl"

// Consult the committed draw, including hysteresis and tail availability.
// Secondary parts have no record when their owner drew the card alone.
bool GE_OutlineLevel()
{
    vFade = 0u;
    if ((pc.flags & 16u) == 0u)
        return true;
    uint state = levels[pc.instanceIndex];
    if (state == 0xffffffffu)
    {
        if ((pc.flags & 128u) != 0u)
        {
            uint owner = owners[pc.instanceIndex];
            if (owner < levels.length() && levels[owner] != 0xffffffffu && (levels[owner] & 255u) == 255u)
                return false;
        }
        return (pc.flags & 32u) != 0u;
    }
    uint level = GE_OutlineCard() ? 255u : (pc.flags >> 8u);
    uint incoming = (state & kRenderedCardPair) != 0u ? 255u : (state & 255u);
    if ((state & 256u) == 0u)
        return level == incoming;
    vFade = state & (kLodFadeCodeMask | kRenderedCardPair);
    if (level == incoming)
        return true;
    vFade |= kLodFadePhaseBit;
    return level == ((state >> kRenderedOutgoingShift) & kLodFadeLevelMask);
}

vec3 GE_OutlineStrip(InstanceData inst)
{
    vec4 bounds = pc.windParams;
    vec4 atlas = GE_OutlineAtlas();
    vec2 plane;
    vCode = GE_ImpostorPose(inst, pc.originSector, bounds, atlas,
                            GE_ImpostorViewer(pc.viewProjection), true, plane).xy;
    vec3 axis = GE_ImpostorDecode(vCode, atlas);
    vec3 right, up;
    GE_ImpostorFrameAxes(axis, right, up);
    int strip = int(aUV0.y * 0.5);
    vec2 corner = vec2(aUV0.x, aUV0.y - float(2 * strip));
    vUV = GE_ImpostorStripUv(strip, corner, right, up, vCode, atlas, GE_OutlineFrameSize(), 0u);
    vec2 xy = vec2(vUV.x * 2.0 - 1.0, 1.0 - vUV.y * 2.0);
    vec4 params = vec4(pc.opacity, 0.0, pc.motion, pc.cutoff);
    vec3 offset = right * xy.x + up * xy.y;
    offset += GE_CardWind(inst, bounds, up, xy.y, pc.windStrength, params, float(pc.flags & 1u));
    return bounds.xyz + (axis * plane.x + offset * plane.y) * bounds.w;
}

void main()
{
    if (!GE_OutlineLevel())
    {
        gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
        return;
    }
    Props = PlantProperties(pc.windStrength, pc.windParams, float(pc.flags & 1u),
                            float((pc.flags >> 1) & 1u), pc.motion);
    aUV1 = (pc.flags & 4u) != 0u ? inUV1 : vec2(0.0);
    InstanceData inst;
    inst.modelMatrix = rows[pc.instanceIndex].transform;
    inst.sector = ge_UnpackInstanceSector(rows[pc.instanceIndex].sectorPacked0, rows[pc.instanceIndex].sectorPacked1);
    ge_StampDeformationClock(inst);
    vUV = aUV0;
    vCode = vec2(0.0);
    vec3 displaced = GE_OutlineCard() ? GE_OutlineStrip(inst) : GE_ApplyPlantMotion(aPosition, inst);
    vec3 local = (inst.modelMatrix * vec4(displaced, 1.0)).xyz;
    gl_Position = pc.viewProjection * vec4(ge_SectorRelativePoint(local, inst.sector, pc.originSector), 1.0);
    vSeed = (pc.flags & 4u) != 0u ? aUV1.y : 0.5;
}
